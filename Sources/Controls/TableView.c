#include "TableView.h"
#include "View/SubviewInternal.h"
#include "Menu.h"
#include "Reorder.h"
#include "Foundation/utils.h"
#include <float.h>

#ifdef SDL_PLATFORM_APPLE
#define COMMAND_MOD SDL_KMOD_GUI
#else
#define COMMAND_MOD SDL_KMOD_CTRL
#endif

typedef struct TableCell {
	View *view;
	const char *identifier; // 指向 identifiers 中的一项，为 NULL 时不能重复使用
	int row;      // -1 表示等待重复使用
	int last_row; // 上次显示的是哪一行
	bool moving;  // 刚刚增删过行，移动的动画还没有开始
} TableCell;

#define DRAG_DISTANCE 5.0f // 按住移动多远才算拖动，与拖动手势相同
#define DROP_LINE_WIDTH 2.0f // 以下与 NSTableView 相同
#define MOVE_ANIMATION ANIMATION_EASE_IN_OUT(0.25f)

typedef struct TableDrag {
	int pressed_row; // 按下的行，还不知道是点击还是拖动，没有时为 -1
	SDL_FPoint pressed_point;
	SDL_Keymod pressed_modifiers;
	Uint64 pressed_time;
	bool refused; // 这一行不能拖动，松开时仍然选择

	Reorder *reorder;  // 正在拖动自己的行。只要不为 NULL，这些行就隐藏着
	bool sorts;        // 可以拖动排序
	int *rows;         // 拖动的行在数据中的位置，用于 ended
	int row_count;
	int grabbed;       // 按住的是其中第几行
	int landing_first, landing_count; // 刚刚放下的行，预览图滑到之后才显示

	bool drop_shown; // 正在接收，显示放在哪里
	int drop_row;
	TableDropOperation drop;
} TableDrag;

// MARK: ---拖动时的位置---
// 拖动排序时，行号都是显示的位置，只有询问应用时换算为数据的位置。
static ReorderPath to_path(int row) {
	return (ReorderPath){0, row};
}

static int get_source_row(const TableView *table, int row) {
	return table->drag && table->drag->reorder ? reorder_get_source(table->drag->reorder, to_path(row)).item : row;
}

static int get_shown_row(const TableView *table, int row) {
	return row >= 0 && table->drag && table->drag->reorder ? reorder_get_shown(table->drag->reorder, to_path(row)).item : row;
}

// 正在拖动，由预览图代替。
static bool is_dragged(const TableView *table, int row) {
	const TableDrag *drag = table->drag;
	if (!drag || row < 0) return false;
	return (drag->reorder && reorder_is_gap(drag->reorder, to_path(row))) || (row >= drag->landing_first && row < drag->landing_first + drag->landing_count);
}

// MARK: ---Row---
static float get_row_height(const TableView *table, int row) {
	return table->heights ? table->heights[row] : SDL_max(1, table->row_height);
}

// 第 row 行的起点，相对于第一行。
static double get_row_offset(const TableView *table, int row) {
	double spacing = (double)table->base.spacing;
	if (!table->heights) return (double)row * ((double)SDL_max(1, table->row_height) + spacing);
	double sum = (double)row * spacing;
	for (int i = row; i > 0; i -= i & -i) sum += table->sums[i];
	return sum;
}

static double get_total_height(const TableView *table) {
	return table->count ? get_row_offset(table, table->count) - (double)table->base.spacing : 0;
}

// 起点不超过 offset 的最后一行，超出范围时返回第一行或最后一行。
static int find_row(const TableView *table, double offset) {
	int row = 0, step = 1;
	double start = 0, spacing = (double)table->base.spacing;
	while (step * 2 < table->count) step *= 2;
	for (; step; step /= 2) {
		int next = row + step;
		if (next >= table->count) continue;
		double end = table->heights ? start + table->sums[next] + (double)step * spacing : get_row_offset(table, next);
		if (end > offset) continue;
		row = next;
		start = end;
	}
	return row;
}

static void set_row_height(TableView *table, int row, float height) {
	double change = (double)height - (double)table->heights[row];
	table->heights[row] = height;
	for (int i = row + 1; change != 0 && i <= table->count; i += i & -i) table->sums[i] += change;
}

static void build_sums(TableView *table) {
	for (int i = 1; i <= table->count; i++) table->sums[i] = (double)table->heights[i - 1];
	for (int i = 1; i <= table->count; i++) {
		int parent = i + (i & -i);
		if (parent <= table->count) table->sums[parent] += table->sums[i];
	}
}

static void read_row_height(TableView *table, int row) {
	float height = table->height_for_row ? table->height_for_row(table, row) : table->row_height;
	table->automatic[row] = height < 0;
	table->heights[row] = height < 0 ? SDL_max(1, table->estimated_row_height) : height;
}

static void free_heights(TableView *table) {
	SDL_free(table->heights);
	SDL_free(table->automatic);
	SDL_free(table->sums);
	table->heights = NULL;
	table->automatic = NULL;
	table->sums = NULL;
}

// 把三个数组改为 count 行的大小，保留原有内容。
static bool resize_heights(TableView *table, int count) {
	size_t size = (size_t)count + 1;
	float *heights = SDL_realloc(table->heights, size * sizeof *heights);
	if (heights) table->heights = heights;
	Uint8 *automatic = SDL_realloc(table->automatic, size * sizeof *automatic);
	if (automatic) table->automatic = automatic;
	double *sums = SDL_realloc(table->sums, size * sizeof *sums);
	if (sums) table->sums = sums;
	return heights && automatic && sums;
}

// MARK: ---Header---
// row 或它之前的最后一个标题在 headers 中的位置，没有时为 -1。
static int find_header_index(const TableView *table, int row) {
	int low = -1, high = table->header_count - 1;
	while (low < high) {
		int middle = low + (high - low + 1) / 2;
		if (table->headers[middle] <= row) low = middle;
		else high = middle - 1;
	}
	return low;
}

static bool is_header(const TableView *table, int row) {
	int index = find_header_index(table, row);
	return index >= 0 && table->headers[index] == row;
}

// row 滚动到顶部时，停在上面的标题的高度。
static float get_covered_height(const TableView *table, int row) {
	int index = find_header_index(table, row);
	return index >= 0 && table->headers[index] != row ? get_row_height(table, table->headers[index]) : 0;
}

// 把 row 开始的 removed 行换成 inserted 行，更新全部标题。
static void change_headers(TableView *table, int row, int removed, int inserted) {
	int count = 0;
	int *headers = table->is_header ? SDL_malloc(((size_t)(table->header_count + inserted) + 1) * sizeof *headers) : NULL;
	int next = 0;
	for (; headers && next < table->header_count && table->headers[next] < row; next++) headers[count++] = table->headers[next];
	for (int i = row; headers && i < row + inserted; i++) {
		if (table->is_header(table, i)) headers[count++] = i;
	}
	for (; headers && next < table->header_count; next++) {
		if (table->headers[next] >= row + removed) headers[count++] = table->headers[next] + inserted - removed;
	}
	SDL_free(table->headers);
	table->headers = headers;
	table->header_count = count;
}

// MARK: ---Selection---
static bool is_selected(const TableView *table, int row) {
	if (row < 0 || row >= table->count) return false;
	return table->selected ? table->selected[row] : row == table->selected_row;
}

static void clear_drag(TableView *table);

static void clear_selection(TableView *table) {
	if (table->selected) SDL_memset(table->selected, 0, (size_t)table->count);
	table->selected_count = 0;
}

// 选择多行时才需要记录每一行。
static bool prepare_flags(TableView *table) {
	if (table->selected || !table->allows_multiple_selection) return table->selected != NULL;
	table->selected = SDL_calloc((size_t)table->count + 1, 1);
	if (!table->selected) return false;
	table->selected_count = table->selected_row >= 0;
	if (table->selected_row >= 0) table->selected[table->selected_row] = 1;
	return true;
}

static void set_flag(TableView *table, int row, bool selected) {
	table->selected_count += selected - table->selected[row];
	table->selected[row] = selected;
}

// selected_row 取消选择后，换成其他选中的行。
static void update_selected_row(TableView *table) {
	if (table->selected && !is_selected(table, table->selected_row)) table->selected_row = table_view_next_selected(table, -1);
}

// 把 row 开始的 removed 行换成 inserted 行，更新选中的行。next 为新的行数。
static void change_selection(TableView *table, int row, int removed, int inserted, int next) {
	int *rows[] = {&table->selected_row, &table->anchor_row, &table->lead_row, &table->floating};
	for (size_t i = 0; i < SDL_arraysize(rows); i++) {
		if (*rows[i] >= row + removed) *rows[i] += inserted - removed;
		else if (*rows[i] >= row) *rows[i] = -1;
	}
	if (!table->selected) return;
	for (int i = row; i < row + removed; i++) set_flag(table, i, false);
	Uint8 *grown = next > table->count ? SDL_realloc(table->selected, (size_t)next + 1) : table->selected;
	if (!grown) { // 内存不足时只保留一行
		SDL_free(table->selected);
		table->selected = NULL;
		return;
	}
	table->selected = grown;
	SDL_memmove(grown + row + inserted, grown + row + removed, (size_t)(table->count - row - removed));
	SDL_memset(grown + row, 0, (size_t)inserted);
}

static void load(TableView *table) {
	if (table->loaded) return;
	table->loaded = true;
	int count = table->row_count ? SDL_max(0, table->row_count(table)) : 0;
	// 超出的行不再选中。
	if (count < table->count) change_selection(table, count, table->count - count, 0, count);
	else change_selection(table, table->count, 0, count - table->count, count);
	table->count = count;
	table->header_count = 0;
	change_headers(table, 0, 0, count);
	free_heights(table);
	if (table->count && (table->height_for_row || table->row_height < 0)) {
		if (!resize_heights(table, table->count)) {
			free_heights(table);
			table->count = 0; // 内存不足
			return;
		}
		for (int row = 0; row < table->count; row++) read_row_height(table, row);
		build_sums(table);
	}
	if (table->selected_row >= table->count) table->selected_row = -1;
	update_selected_row(table);
}

// MARK: ---Position---
// 看得见的部分的起点，相对于第一行。
static double get_top(const TableView *table) {
	return (double)(scroll_view_get_offset(&table->scroll).y - table->base.padding.top);
}

// 包括左右的 padding，不包括滚动条占用的一列。
static float get_content_width(const TableView *table) {
	const View *view = &table->base;
	const EdgeInset insets = view_get_content_insets(view);
	const float bars = insets.left + insets.right - view->padding.left - view->padding.right;
	return SDL_max(view->width - bars, table->content_width);
}

static SDL_FRect get_row_rect(const TableView *table, int row) {
	const View *view = &table->base;
	const EdgeInset insets = view_get_content_insets(view);
	return (SDL_FRect){
		view->x + insets.left, (float)((double)(view->y + insets.top) + get_row_offset(table, row)),
		SDL_max(0, get_content_width(table) - view->padding.left - view->padding.right), get_row_height(table, row)
	};
}

// 滚动的位置改变了 dy，动画的起点一起移动，这样只有行在屏幕上的位置改变时才会动。
static void shift_starts(TableView *table, double dy) {
	if (dy == 0) return;
	table->change.moved += dy;
	for (int i = 0; i < table->cell_count; i++) animation_shift_start(table->cells[i].view, (float)dy);
}

static void shift_scroll(TableView *table, double dy) {
	scroll_view_shift(&table->scroll, dy);
	shift_starts(table, dy);
}

static void update_content(TableView *table) {
	const EdgeInset *padding = &table->base.padding;
	double before = get_top(table);
	scroll_view_set_content(&table->scroll, get_content_width(table), (float)(get_total_height(table) + (double)(padding->top + padding->bottom)));
	shift_starts(table, get_top(table) - before); // 内容变短后停在了新的末尾
}

// 让 row 显示在最上面时滚动的位置。
static float get_scroll_position(const TableView *table, int row) {
	return (float)(get_row_offset(table, row) - (double)get_covered_height(table, row));
}

static void reveal_row(TableView *table, int row) {
	SDL_FRect rect = get_row_rect(table, row);
	float covered = get_covered_height(table, row);
	rect.x += scroll_view_get_offset(&table->scroll).x; // 只纵向滚动
	rect.w = SDL_min(rect.w, 1);
	scroll_view_reveal(&table->scroll, (SDL_FRect){rect.x, rect.y - covered, rect.w, rect.h + covered});
}

static void resize_content(TableView *table) {
	update_content(table);
	if (table->base.sizing_rule_vertical == SIZING_RULE_FIT) view_set_needs_layout(&table->base);
}

// MARK: ---Cell---
static bool has_focus(const View *view) {
	if (view->is_first_responder) return true;
	for (const View *child = view->first_child; child; child = child->next_sibling) {
		if (has_focus(child)) return true;
	}
	return false;
}

static void remove_cell(TableView *table, int index) {
	table->cells[index] = table->cells[--table->cell_count];
}

// 滚出去之后隐藏，等待重复使用。
static void recycle(TableView *table, int index) {
	TableCell *cell = &table->cells[index];
	View *view = cell->view;
	view_end_editing(view);
	if (cell->identifier) {
		cell->row = -1;
		view->omitted = true;
		return;
	}
	remove_cell(table, index);
	view_detach_subview(view);
	view_destroy(view);
}

View *table_view_dequeue(TableView *table, const char *identifier) {
	table->requested = identifier = string_pool_add(&table->identifiers, identifier); // 相同的内容得到同一个指针
	View *found = NULL;
	for (int i = 0; identifier && i < table->cell_count; i++) {
		const TableCell *cell = &table->cells[i];
		if (cell->row >= 0 || !cell->identifier || cell->identifier != identifier) continue;
		if (cell->last_row == table->showing_row) return cell->view; // 重新读取同一行时，仍然使用原来的视图
		if (!found) found = cell->view;
	}
	return found;
}

static TableCell *find_cell(const TableView *table, int row) {
	for (int i = 0; i < table->cell_count; i++) {
		if (table->cells[i].row == row) return &table->cells[i];
	}
	return NULL;
}

static TableCell *add_cell(TableView *table, View *view) {
	if (table->cell_count == table->cell_capacity) {
		int capacity = SDL_max(16, table->cell_capacity * 2);
		TableCell *cells = SDL_realloc(table->cells, (size_t)capacity * sizeof *cells);
		if (!cells) return NULL;
		table->cells = cells;
		table->cell_capacity = capacity;
	}
	view_attach_subview(&table->base, view);
	TableCell *cell = &table->cells[table->cell_count++];
	*cell = (TableCell){.view = view, .identifier = table->requested, .last_row = -1};
	return cell;
}

// 增删之前这一行所在的位置。
static float get_old_y(const TableView *table, int row, float y) {
	int first = table->change.row, end = first + table->change.inserted;
	double inserted = get_row_offset(table, end) - get_row_offset(table, first);
	if (row >= end) y += (float)(table->change.removed_height - inserted);
	if (row >= table->change.shifted_first && row < table->change.shifted_last) y += (float)table->change.shifted;
	return y + (float)table->change.moved;
}

// 显示 row，返回自动行高是否与之前不同。keeps 表示仍然是原来的一行，内容的变化可以带动画。
static bool show_row(TableView *table, int row, bool keeps) {
	table->requested = NULL;
	table->showing_row = row;
	View *view = table->cell_for_row ? table->cell_for_row(table, get_source_row(table, row)) : NULL;
	table->showing_row = -1;
	if (!view) return false;
	TableCell *cell = NULL;
	for (int i = 0; i < table->cell_count && !cell; i++) {
		if (table->cells[i].view == view) cell = &table->cells[i];
	}
	if (!cell) cell = add_cell(table, view);
	if (!cell) {
		view_destroy(view);
		return false;
	}
	bool inserted = table->change.active && row >= table->change.row && row < table->change.row + table->change.inserted;
	if (!keeps || cell->last_row != row) animation_reset(view); // 换成了另一行，不从原来的位置移动过来
	view->transition = inserted ? table->row_transition : TRANSITION_NONE; // 滚动时直接出现
	view->omitted = is_dragged(table, row);
	view->shift = (SDL_FPoint){0};
	cell->row = cell->last_row = row;
	cell->moving = table->change.active;

	SDL_FRect rect = get_row_rect(table, row);
	bool resized = false;
	if (table->automatic && table->automatic[row]) {
		view_layout_in(view, (SDL_FRect){rect.x, rect.y, rect.w, -1});
		float change = view->height - rect.h;
		resized = change != 0;
		if (resized) {
			bool above = get_row_offset(table, row) < get_top(table) - 0.01;
			set_row_height(table, row, view->height);
			if (above) shift_scroll(table, (double)change); // 看到的内容不动
		}
		rect.h = view->height;
	}
	if (table->change.active && !inserted && !keeps) {
		// 增删之前在屏幕以外的行，从原来的位置移动进来。
		SDL_FRect start = rect;
		start.y = get_old_y(table, row, rect.y);
		view_layout_in(view, start);
		animation_start_from(view);
	}
	view_layout_in(view, rect);
	return resized;
}

static int SDLCALL compare_cells(const void *a, const void *b) {
	const TableCell *left = a, *right = b;
	// 等待重复使用的放在最后。
	if ((left->row < 0) != (right->row < 0)) return left->row < 0 ? 1 : -1;
	return (left->row > right->row) - (left->row < right->row);
}

// 子视图的顺序与行相同，Tab 键才会按顺序切换。停在顶部的标题放在最后，盖住其他行。
static void sort_cells(TableView *table) {
	SDL_qsort(table->cells, (size_t)table->cell_count, sizeof *table->cells, compare_cells);
	View *view = &table->base, *previous = NULL, *others = NULL;
	// 列表是最外层的视图时，打开的菜单也是它的子视图，仍然放在最上面。
	for (View *child = view->last_child, *before; child; child = before) {
		bool found = false;
		for (int i = 0; i < table->cell_count && !found; i++) found = table->cells[i].view == child;
		before = child->prev_sibling;
		if (found) continue;
		child->next_sibling = others;
		others = child;
	}
	const TableCell *floating = table->floating >= 0 ? find_cell(table, table->floating) : NULL;
	int skipped = floating ? (int)(floating - table->cells) : table->cell_count;
	view->first_child = NULL;
	for (int i = 0; i <= table->cell_count; i++) {
		if (i == skipped || (i == table->cell_count && !floating)) continue;
		View *child = i == table->cell_count ? floating->view : table->cells[i].view;
		child->prev_sibling = previous;
		child->next_sibling = NULL;
		if (previous) previous->next_sibling = child;
		else view->first_child = child;
		previous = child;
	}
	for (View *child = others; child; child = child->next_sibling) {
		child->prev_sibling = previous;
		if (previous) previous->next_sibling = child;
		else view->first_child = child;
		previous = child;
	}
	view->last_child = previous;
}

// 收回看不见的行。
static bool recycle_hidden(TableView *table, int first, int last, bool drawing) {
	bool changed = false;
	for (int i = table->cell_count - 1; i >= 0; i--) {
		TableCell *cell = &table->cells[i];
		if (cell->row < 0) continue;
		bool moving = cell->moving;
		if (drawing) cell->moving = false;
		if ((cell->row >= first && cell->row <= last) || cell->row == table->floating) continue;
		if (cell->row < table->count && has_focus(cell->view)) continue; // 正在输入的行滚出去后也要保留
		if (moving || animation_is_active(cell->view)) continue; // 正在移出屏幕
		recycle(table, i);
		changed = true;
	}
	return changed;
}

// 高度改变后，其他行的位置也要改变。
static void place_cells(TableView *table) {
	for (int i = 0; i < table->cell_count; i++) {
		const TableCell *cell = &table->cells[i];
		if (cell->row < 0 || cell->row >= table->count) continue;
		SDL_FRect rect = get_row_rect(table, cell->row);
		const View *view = cell->view;
		if (view->x != rect.x || view->y != rect.y || view->width != rect.w || view->height != rect.h) view_layout_in(cell->view, rect);
	}
}

// 标题总是由下一个标题推走，推的途中顶部仍然是标题。
static void update_header_distance(TableView *table) {
	int next = table->count ? find_header_index(table, find_row(table, get_top(table))) + 1 : 0;
	double distance = table->floating < 0 && next < table->header_count ? get_row_offset(table, table->headers[next]) - get_top(table) : (double)FLT_MAX;
	table->scroll.header_distance = table->floating >= 0 ? 0 : (float)distance;
}

// 补齐看得见的行，前后各多准备一行，方便用 Tab 键切换到下一行。
static void fill(TableView *table, bool drawing) {
	const View *view = &table->base;
	bool changed = false;
	// 自动行高与估计的不同时，看得见的范围也会改变，一般两次就能确定。
	for (int pass = 0; pass < 10; pass++) {
		if (table->pending.row >= 0 && table->pending.top)
			scroll_view_scroll_to(&table->scroll, scroll_view_get_offset(&table->scroll).x, get_scroll_position(table, table->pending.row));
		int first = 0, last = -1;
		if (table->count && view->width > 0 && view->height > 0) {
			first = SDL_max(0, find_row(table, get_top(table)) - 1);
			last = SDL_min(table->count - 1, find_row(table, get_top(table) + (double)view->height) + 1);
		}
		int header = last >= first ? find_header_index(table, find_row(table, get_top(table))) : -1;
		int floating = header >= 0 && get_row_offset(table, table->headers[header]) <= get_top(table) ? table->headers[header] : -1;
		changed |= floating != table->floating;
		table->floating = floating;
		changed |= recycle_hidden(table, first, last, drawing && !pass);
		bool resized = false;
		if (floating >= 0 && !find_cell(table, floating)) resized = changed = true, show_row(table, floating, false);
		for (int row = first; row <= last; row++) {
			if (find_cell(table, row) || (get_row_height(table, row) <= 0 && !(table->automatic && table->automatic[row]))) continue;
			changed = true;
			if (!show_row(table, row, false)) continue;
			resized = true;
			last = SDL_min(table->count - 1, find_row(table, get_top(table) + (double)view->height) + 1);
		}
		if (!resized) break;
		resize_content(table);
	}
	if (table->pending.top) table->pending.row = -1;
	if (table->pending.row >= 0) {
		if (table->scroll.y.animating) reveal_row(table, table->pending.row);
		else table->pending.row = -1;
	}
	place_cells(table);
	if (changed) sort_cells(table);
	update_header_distance(table);
}

static void SDLCALL prepare_draw(View *view) {
	TableView *table = TO_VIEW(view, TableView);
	if (!table->loaded) {
		load(table);
		update_content(table);
	}
	fill(table, view_is_drawing_to_screen());
	if (scroll_view_tile(&table->scroll)) fill(table, false); // 自动行高确定之后，滚动条可能出现或消失
}

// MARK: ---Layout---
// 自动行高跟随内容，内容或宽度改变后重新读取。看得见的第一行保持不动。
static void update_heights(TableView *table) {
	if (!table->automatic || !table->count) return;
	int anchor = find_row(table, get_top(table));
	double before = get_row_offset(table, anchor);
	for (int i = 0; i < table->cell_count; i++) {
		const TableCell *cell = &table->cells[i];
		if (cell->row >= 0 && cell->row < table->count && table->automatic[cell->row]) set_row_height(table, cell->row, cell->view->height);
	}
	double change = get_row_offset(table, anchor) - before;
	if (change != 0) shift_scroll(table, change);
}

static bool SDLCALL layout_subviews(View *view, LayoutStep step) {
	TableView *table = TO_VIEW(view, TableView);
	load(table);
	if (step == LAYOUT_HEIGHT) update_heights(table);
	if (step == LAYOUT_POSITION) update_content(table);
	for (int i = 0; i < table->cell_count; i++) {
		const TableCell *cell = &table->cells[i];
		if (cell->row < 0 || cell->row >= table->count) continue;
		SDL_FRect rect = get_row_rect(table, cell->row);
		if (step == LAYOUT_WIDTH) cell->view->width = rect.w;
		if (step == LAYOUT_HEIGHT) cell->view->height = rect.h;
		if (step == LAYOUT_POSITION) {
			cell->view->x = rect.x;
			cell->view->y = rect.y;
		}
	}
	if (step == LAYOUT_POSITION) scroll_view_tile(&table->scroll);
	return true;
}

// 大小不受正在显示的行影响。
static Size SDLCALL fitting_size(View *view, float width, float height) {
	(void)width, (void)height;
	return (Size){.height = (float)get_total_height(TO_VIEW(view, TableView))};
}

// MARK: ---Change---
// 在高度数组中，把 row 开始的 removed 行换成 inserted 行。
static bool change_heights(TableView *table, int row, int removed, int inserted) {
	int count = table->count, next = count - removed + inserted;
	if (table->heights) {
		if (next > count && !resize_heights(table, next)) return false;
		size_t rest = (size_t)(count - row - removed);
		SDL_memmove(table->heights + row + inserted, table->heights + row + removed, rest * sizeof *table->heights);
		SDL_memmove(table->automatic + row + inserted, table->automatic + row + removed, rest * sizeof *table->automatic);
		for (int i = row; i < row + inserted; i++) read_row_height(table, i);
	}
	change_selection(table, row, removed, inserted, next);
	table->count = next;
	change_headers(table, row, removed, inserted);
	if (table->heights) build_sums(table);
	return true;
}

static void change_rows(TableView *table, int row, int removed, int inserted) {
	if (!table->loaded) return; // 显示时会读取新的内容
	bool dragging = table->drag && table->drag->reorder; // 显示的顺序与数据不同，重新读取全部内容
	bool valid = !dragging && row >= 0 && removed >= 0 && inserted >= 0 && row + removed <= table->count;
	if (!valid || !table->row_count || table->row_count(table) != table->count - removed + inserted || (!table->heights && table->count == 0)) {
		table_view_reload(table);
		return;
	}
	if (!removed && !inserted) return;
	double top = get_top(table), start = get_row_offset(table, row);
	double removed_height = get_row_offset(table, row + removed) - start;
	if (!change_heights(table, row, removed, inserted)) {
		table_view_reload(table);
		return;
	}
	table->change.active = true;
	table->change.row = row;
	table->change.inserted = inserted;
	table->change.removed_height = removed_height;
	table->change.moved = table->change.shifted = 0;
	table->change.shifted_first = table->change.shifted_last = 0;
	for (int i = 0; i < table->cell_count; i++) {
		TableCell *cell = &table->cells[i];
		if (cell->row < row) {
			if (cell->row < 0) cell->last_row = -1;
		} else if (cell->row >= row + removed) {
			cell->row = cell->last_row = cell->row + inserted - removed;
		} else {
			cell->row = -2; // 等待移除
		}
		cell->moving = cell->row >= 0;
	}
	update_selected_row(table);
	if (table->pending.row >= row) table->pending.row = -1;

	// 看得见的部分以上改变时，看到的内容不动。
	double above = -SDL_clamp(top - start, 0.0, removed_height);
	if (start < top - 0.01) above += get_row_offset(table, row + inserted) - start;
	if (above != 0) shift_scroll(table, above);
	resize_content(table);

	for (int i = table->cell_count - 1; i >= 0; i--) {
		TableCell *cell = &table->cells[i];
		if (cell->row != -2) continue;
		View *view = cell->view;
		view_layout_in(view, (SDL_FRect){view->x, view->y + (float)table->change.moved, view->width, view->height});
		view->transition = table->row_transition;
		if (view_dismiss_subview(view)) remove_cell(table, i);
		else recycle(table, i);
	}
	fill(table, false);
	sort_cells(table);
	table->change.active = false;
}

void table_view_insert_rows(TableView *table, int row, int count) {
	change_rows(table, row, 0, count);
}

void table_view_remove_rows(TableView *table, int row, int count) {
	change_rows(table, row, count, 0);
}

// MARK: ---Move---
// 把 from 开始的 count 行移到 to（先取出再放入）之后，row 在哪里。
static int get_moved_row(int row, int from, int count, int to) {
	if (row < 0) return row;
	if (row >= from && row < from + count) return to + row - from;
	int rest = row < from ? row : row - count;
	return rest >= to ? rest + count : rest;
}

static int SDLCALL compare_rows(const void *a, const void *b) {
	return *(const int *)a - *(const int *)b;
}

// 只改变记录的顺序，之后调用 end_move。内存不足时返回 false。
static bool move_rows(TableView *table, int from, int count, int to) {
	int first = SDL_min(from, to), length = SDL_max(from, to) + count - first;
	if (from == to || !count) return true;
	double start = get_row_offset(table, from), moved = get_row_offset(table, from + count) - start;
	struct { float height; Uint8 automatic, selected; } *old = SDL_malloc((size_t)length * sizeof *old);
	if (!old) return false;
	for (int i = 0; i < length; i++) {
		old[i].height = table->heights ? table->heights[first + i] : 0;
		old[i].automatic = table->automatic ? table->automatic[first + i] : 0;
		old[i].selected = table->selected ? table->selected[first + i] : 0;
	}
	for (int i = 0; i < length; i++) {
		int row = get_moved_row(first + i, from, count, to);
		if (table->heights) table->heights[row] = old[i].height;
		if (table->automatic) table->automatic[row] = old[i].automatic;
		if (table->selected) table->selected[row] = old[i].selected;
	}
	SDL_free(old);
	if (table->heights) build_sums(table);
	int *rows[] = {&table->selected_row, &table->anchor_row, &table->lead_row, &table->floating, &table->clicked_row, &table->acted_row};
	for (size_t i = 0; i < SDL_arraysize(rows); i++) *rows[i] = get_moved_row(*rows[i], from, count, to);
	for (int i = 0; i < table->header_count; i++) table->headers[i] = get_moved_row(table->headers[i], from, count, to);
	SDL_qsort(table->headers, (size_t)table->header_count, sizeof *table->headers, compare_rows);
	for (int i = 0; i < table->cell_count; i++) {
		TableCell *cell = &table->cells[i];
		cell->last_row = cell->row < 0 ? -1 : get_moved_row(cell->row, from, count, to);
		cell->row = get_moved_row(cell->row, from, count, to);
	}
	table->pending.row = -1;
	// 让开的行之前在哪里，用于从屏幕以外移进来的行。
	table->change.shifted_first = from < to ? from : to + count;
	table->change.shifted_last = from < to ? to : from + count;
	table->change.shifted = from < to ? moved : -moved;
	return true;
}

static void update_dragged_cells(TableView *table) {
	for (int i = 0; i < table->cell_count; i++) {
		const TableCell *cell = &table->cells[i];
		if (cell->row >= 0) cell->view->omitted = is_dragged(table, cell->row);
	}
}

// 移动到新的位置，补上新露出来的行。
static void end_move(TableView *table) {
	table->change.active = true;
	table->change.row = table->change.inserted = 0;
	table->change.removed_height = table->change.moved = 0;
	for (int i = 0; i < table->cell_count; i++) table->cells[i].moving = table->cells[i].row >= 0;
	update_dragged_cells(table);
	fill(table, false);
	sort_cells(table);
	table->change.active = false;
	table->change.shifted_first = table->change.shifted_last = 0;
	view_set_needs_display(&table->base);
}

void table_view_move_row(TableView *table, int from, int to) {
	if (!table->loaded) return;
	bool valid = !(table->drag && table->drag->reorder) && from >= 0 && to >= 0 && from < table->count && to < table->count;
	if (!valid || !table->row_count || table->row_count(table) != table->count || !move_rows(table, from, 1, to)) table_view_reload(table);
	else end_move(table);
}

// MARK: ---Select---
// 里面可能重新读取或销毁列表，之后不能再使用 table。
static void send_selection(TableView *table, int row) {
	view_set_needs_display(&table->base);
	table->acted_row = row;
	if (table->on_select && row >= 0 && row < table->count) table->on_select(table, row);
}

// 从 anchor 选择到 lead，不包括标题。
static bool select_range(TableView *table, int anchor, int lead) {
	if (!prepare_flags(table)) return table_view_select(table, lead);
	clear_selection(table);
	for (int row = SDL_min(anchor, lead); row <= SDL_max(anchor, lead); row++) {
		if (!is_header(table, row)) set_flag(table, row, true);
	}
	table->anchor_row = anchor;
	table->lead_row = table->selected_row = lead;
	update_selected_row(table);
	return true;
}

// row 或 direction 方向上最近的能够选择的行。这个方向没有时反过来找，都没有时返回 -1。
static int find_selectable(const TableView *table, int row, int direction) {
	for (int k = 0; k < 2; k++, direction = -direction) {
		for (int i = row; i >= 0 && i < table->count; i += direction) {
			if (!is_header(table, i)) return i;
		}
	}
	return -1;
}

// 停在顶部的标题挡住了 y 时返回 true，y 使用列表的坐标。
static bool is_under_header(const TableView *table, float y) {
	const TableCell *cell = table->floating >= 0 ? find_cell(table, table->floating) : NULL;
	if (!cell) return false;
	const View *header = cell->view;
	float top = header->y + header->shift.y - scroll_view_get_offset(&table->scroll).y;
	return y >= top && y < top + header->height;
}

// y 处可以选择的行，在行之间、标题或空白处时返回 -1。
static int find_row_at(const TableView *table, float y) {
	if (!table->loaded || !table->count) return -1;
	double offset = (double)(y - table->base.y - table->base.padding.top) + (double)scroll_view_get_offset(&table->scroll).y;
	int row = find_row(table, offset);
	double distance = offset - get_row_offset(table, row);
	if (distance < 0 || distance >= (double)get_row_height(table, row)) return -1;
	return is_header(table, row) || is_under_header(table, y) ? -1 : row;
}

static Menu *SDLCALL menu_for_location(View *view, SDL_FPoint location) {
	TableView *table = TO_VIEW(view, TableView);
	table->clicked_row = find_row_at(table, location.y);
	return view->menu;
}

static bool SDLCALL selection_anchor_rect(View *view, SDL_FRect *rect) {
	const TableView *table = TO_VIEW(view, TableView);
	if (!table->loaded || table->selected_row < 0) return false;
	SDL_FPoint offset = scroll_view_get_offset(&table->scroll);
	*rect = get_row_rect(table, table->selected_row);
	rect->x -= offset.x;
	rect->y -= offset.y;
	return true;
}

static void select_pressed(TableView *table, int row, SDL_Keymod modifiers) {
	bool multiple = table->allows_multiple_selection;
	if (multiple && modifiers & SDL_KMOD_SHIFT) select_range(table, table->anchor_row >= 0 ? table->anchor_row : row, row);
	else if (multiple && modifiers & COMMAND_MOD) table_view_set_selected(table, row, !is_selected(table, row));
	else table_view_select(table, row);
	send_selection(table, row);
}

// MARK: ---拖动自己的行---
static TableDrag *get_drag(TableView *table) {
	if (!table->drag) table->drag = SDL_calloc(1, sizeof *table->drag);
	if (table->drag) table->drag->pressed_row = -1;
	return table->drag;
}

static bool can_sort(TableView *table, int row) {
	const TableDragging *dragging = table->dragging;
	return dragging && dragging->move_row && !is_header(table, row) && (!dragging->can_move_row || dragging->can_move_row(table, row));
}

static bool can_drag(TableView *table, int row) {
	return row >= 0 && table->dragging && (can_sort(table, row) || (table->dragging->item_for_row && !is_header(table, row)));
}

static void clear_drag(TableView *table) {
	TableDrag *drag = table->drag;
	if (!drag) return;
	SDL_free(drag->reorder);
	SDL_free(drag->rows);
	*drag = (TableDrag){.pressed_row = -1};
	update_dragged_cells(table);
}

// 按现在的缺口，把拖动的几行连在一起，或者放回各自原来的位置。
static void set_gathered(TableView *table, bool gathered) {
	Reorder *reorder = table->drag->reorder;
	if (reorder->gathered == gathered) return;
	reorder->gathered = gathered;
	for (int k = 0; k < reorder->count; k++) {
		ReorderPath from, to;
		reorder_get_move(reorder, gathered ? k : reorder->count - 1 - k, &from, &to);
		move_rows(table, gathered ? from.item : to.item, 1, gathered ? to.item : from.item);
	}
	table->change.shifted_first = table->change.shifted_last = 0; // 移动了几次，不再从原来的位置移进来
	animation_begin(&table->base, MOVE_ANIMATION);
	end_move(table);
	animation_end();
}

static void move_gap(TableView *table, int row) {
	Reorder *reorder = table->drag->reorder;
	int from = reorder->gap.item;
	if (row == from || !move_rows(table, from, reorder->count, row)) return;
	reorder->gap.item = row;
	animation_begin(&table->base, MOVE_ANIMATION);
	end_move(table);
	animation_end();
}

// 按应用的限制调整后，移动或打开缺口。
static void place_gap(TableView *table, int row) {
	Reorder *reorder = table->drag->reorder;
	const TableDragging *dragging = table->dragging;
	if (dragging->target_row) row = dragging->target_row(table, reorder->dragged[0].item, row);
	int last = table->count - reorder->count;
	row = SDL_clamp(row, last > 0 && is_header(table, 0) ? 1 : 0, last); // 第一个标题的前面没有分组
	if (reorder->gathered) {
		move_gap(table, row);
	} else {
		reorder->gap = to_path(row);
		set_gathered(table, true);
	}
}

// 指针移到 y 处，让其他行让开。
static void sort_at(TableView *table, float y) {
	Reorder *reorder = table->drag->reorder;
	double offset = (double)(y - table->base.y - table->base.padding.top) + (double)scroll_view_get_offset(&table->scroll).y;
	if (!reorder->gathered) place_gap(table, reorder_get_place(reorder, to_path(find_row(table, offset))).item);
	ReorderPath gap;
	if (offset < 0 || offset >= get_total_height(table)) { // 在空白处，放到开头或末尾
		reorder_leave(reorder);
		place_gap(table, offset < 0 ? 0 : table->count - reorder->count);
	} else if (reorder_cross(reorder, to_path(find_row(table, offset)), &gap)) {
		place_gap(table, gap.item);
		if (reorder_is_gap(reorder, to_path(find_row(table, offset)))) reorder_leave(reorder); // 指针已经不在越过的行上
	}
	// 几行一起拖动时，按住的一行与缺口中对应的一行对齐。高度不同时可能来回跳动，所以不对齐。
	int row = find_row(table, offset);
	if (!table->heights && reorder_is_gap(reorder, to_path(row))) place_gap(table, row - table->drag->grabbed);
}

static SDL_FRect get_window_frame(const TableView *table, int row) {
	SDL_FRect rect = get_row_rect(table, row);
	// 所有的行使用同一坐标，包括没有显示的。
	const View probe = {.parent = (View *)&table->base, .x = rect.x, .y = rect.y, .width = rect.w, .height = rect.h, .transform = TRANSFORM_IDENTITY};
	SDL_FPoint origin = view_convert_to_root(&probe, (SDL_FPoint){rect.x, rect.y});
	return (SDL_FRect){origin.x, origin.y, rect.w, rect.h};
}

// 放下：依次修改应用的数据。显示的顺序已经是这样，不需要再改变。
static bool finish_sorting(TableView *table) {
	TableDrag *drag = table->drag;
	Reorder *reorder = drag->reorder;
	int count = reorder->count;
	const TableDragging *dragging = table->dragging;
	SDL_FRect *frames = SDL_malloc((size_t)count * sizeof *frames);
	for (int i = 0; frames && i < count; i++) frames[i] = get_window_frame(table, reorder->gap.item + i);
	if (frames) dragging_animate_to(frames, count);
	SDL_free(frames);
	drag->reorder = NULL; // 从现在起两种位置相同
	drag->landing_first = reorder->gap.item;
	drag->landing_count = count;
	for (int i = 0; i < count; i++) {
		ReorderPath from, to;
		reorder_get_move(reorder, i, &from, &to);
		if (from.item != to.item) dragging->move_row(table, from.item, to.item);
	}
	SDL_free(reorder);
	return true;
}

static void SDLCALL source_ended(View *view, SDL_FPoint location, DragOperation operation) {
	(void)location;
	TableView *table = TO_VIEW(view, TableView);
	TableDrag *drag = table->drag;
	if (!drag || !drag->reorder) return; // 已经在自己里面放下，或者重新读取过
	set_gathered(table, false);
	int *rows = drag->rows, count = drag->row_count;
	drag->rows = NULL;
	clear_drag(table);
	if (table->dragging && table->dragging->ended) table->dragging->ended(table, rows, count, operation); // 可能销毁列表
	SDL_free(rows);
}

static const char *copy_text(const char *text) {
	return text ? SDL_strdup(text) : NULL;
}

// 几行的预览图与缺口一样连在一起，按下的一行保持不动，与 NSDraggingFormationList 相同。
static void stack_previews(const TableView *table, DraggingItem *items, int count, int first) {
	float spacing = table->base.spacing, x = items[first].frame.x, top = items[first].frame.y, bottom = top + items[first].frame.h + spacing;
	for (int i = first - 1; i >= 0; i--) {
		if (items[i].frame.w < 0) continue;
		top -= items[i].frame.h + spacing;
		items[i].frame.x = x;
		items[i].frame.y = top;
	}
	for (int i = first + 1; i < count; i++) {
		if (items[i].frame.w < 0) continue;
		items[i].frame.x = x;
		items[i].frame.y = bottom;
		bottom += items[i].frame.h + spacing;
	}
}

static bool begin_dragging(TableView *table, int pressed) {
	TableDrag *drag = table->drag;
	const TableDragging *dragging = table->dragging;
	bool several = is_selected(table, pressed) && table_view_get_selected_count(table) > 1;
	int capacity = several ? table_view_get_selected_count(table) : 1, count = 0;
	bool sorts = can_sort(table, pressed);
	DraggingItem *items = SDL_calloc((size_t)capacity, sizeof *items);
	ReorderPath *paths = SDL_malloc((size_t)capacity * sizeof *paths);
	for (int row = several ? table_view_next_selected(table, -1) : pressed; items && paths && row >= 0 && count < capacity; row = several ? table_view_next_selected(table, row) : -1) {
		DraggingItem item = {0};
		bool provides = dragging->item_for_row && dragging->item_for_row(table, row, &item);
		if (!provides && !can_sort(table, row)) continue;
		sorts &= can_sort(table, row);
		item.text = copy_text(item.text); // 应用可能每次使用同一个缓冲区
		item.url = copy_text(item.url);
		item.file = copy_text(item.file);
		const TableCell *cell = find_cell(table, row);
		if (cell) {
			SDL_FRect frame = get_window_frame(table, row);
			SDL_FPoint origin = view_convert_from_root(&table->base, (SDL_FPoint){frame.x, frame.y});
			item.frame = (SDL_FRect){origin.x, origin.y, frame.w, frame.h};
			if (item.image) item.image->refcount++;
			else item.image = view_create_dragging_image(cell->view);
		} else {
			item.image = NULL;
			item.frame.w = -1; // 不在屏幕上，没有预览图
		}
		paths[count] = to_path(row);
		items[count++] = item;
	}
	int grabbed = 0;
	while (grabbed < count - 1 && paths[grabbed].item != pressed) grabbed++;
	if (count > 1) stack_previews(table, items, count, grabbed);
	const DraggingSource source = {
		.within_application = dragging->within_application | (sorts ? DRAG_OPERATION_MOVE : 0), .outside_application = dragging->outside_application,
		.ignores_modifier_keys = !dragging->item_for_row, .ended = source_ended
	};
	bool begun = false;
	Reorder *reorder = count ? reorder_create(paths, count) : NULL;
	int *rows = reorder ? SDL_malloc((size_t)count * sizeof *rows) : NULL;
	if (rows) {
		for (int i = 0; i < count; i++) rows[i] = reorder->dragged[i].item;
		*drag = (TableDrag){.pressed_row = -1, .reorder = reorder, .rows = rows, .row_count = count, .grabbed = grabbed, .sorts = sorts};
		update_dragged_cells(table);
		begun = view_begin_dragging_session(&table->base, items, count, &source);
		if (!begun) clear_drag(table);
	} else {
		SDL_free(reorder);
	}
	for (int i = 0; i < count; i++) {
		SDL_free((char *)items[i].text);
		SDL_free((char *)items[i].url);
		SDL_free((char *)items[i].file);
		SDL_DestroySurface(items[i].image);
	}
	SDL_free(items);
	SDL_free(paths);
	return begun;
}

// MARK: ---接收拖放---
static bool sorts_own(const TableView *table, const DraggingInfo *info) {
	return info->source == &table->base && table->drag && table->drag->reorder && table->drag->sorts;
}

static bool SDLCALL accepts_drag(const View *view, const DraggingInfo *info) {
	const TableView *table = TO_VIEW(view, TableView);
	const TableDragging *dragging = table->dragging;
	return sorts_own(table, info) || (dragging && dragging->validate_drop && dragging->types & info->types);
}

// 建议放在哪里，与 NSTableView 相同：离两行之间不到行高的四分之一时插入，否则放到这一行上。
static int propose_drop(const TableView *table, float y, TableDropOperation *drop) {
	double offset = (double)(y - table->base.y - table->base.padding.top) + (double)scroll_view_get_offset(&table->scroll).y;
	*drop = TABLE_DROP_ABOVE;
	if (!table->count || offset < 0) return 0;
	if (offset >= get_total_height(table)) return table->count;
	int row = find_row(table, offset);
	double before = offset - get_row_offset(table, row), height = (double)get_row_height(table, row);
	if (before < height / 4) return row;
	if (height - before < height / 4) return row + 1;
	*drop = TABLE_DROP_ON;
	return row;
}

static void hide_drop(TableView *table) {
	if (table->drag && table->drag->drop_shown) view_set_needs_display(&table->base);
	if (table->drag) table->drag->drop_shown = false;
}

static DragOperation SDLCALL drag_updated(View *view, const DraggingInfo *info) {
	TableView *table = TO_VIEW(view, TableView);
	const TableDragging *dragging = table->dragging;
	if (!dragging || !table->loaded) return DRAG_OPERATION_NONE;
	float y = dragging_info_get_location(info, view).y;
	if (sorts_own(table, info)) {
		sort_at(table, y);
		return DRAG_OPERATION_MOVE;
	}
	TableDrag *drag = table->drag ? table->drag : get_drag(table);
	if (!drag || !dragging->validate_drop) return DRAG_OPERATION_NONE;
	TableDropOperation drop;
	int row = propose_drop(table, y, &drop);
	DragOperation operation = dragging->validate_drop(table, info, &row, &drop) & info->source_operations;
	bool shown = operation != DRAG_OPERATION_NONE && row >= 0 && row <= table->count - (drop == TABLE_DROP_ON);
	if (shown != drag->drop_shown || row != drag->drop_row || drop != drag->drop) view_set_needs_display(view);
	drag->drop_shown = shown;
	drag->drop_row = row;
	drag->drop = drop;
	return shown ? operation : DRAG_OPERATION_NONE;
}

static void SDLCALL drag_exited(View *view, const DraggingInfo *info) {
	TableView *table = TO_VIEW(view, TableView);
	hide_drop(table);
	if (sorts_own(table, info)) set_gathered(table, false); // 拖到外面时恢复原来的顺序
}

static bool SDLCALL perform_drag(View *view, const DraggingInfo *info) {
	TableView *table = TO_VIEW(view, TableView);
	if (sorts_own(table, info)) return finish_sorting(table);
	if (!table->drag || !table->drag->drop_shown || !table->dragging || !table->dragging->accept_drop) return false;
	hide_drop(table);
	return table->dragging->accept_drop(table, info, table->drag->drop_row, table->drag->drop);
}

static void SDLCALL drag_ended(View *view, const DraggingInfo *info) {
	TableView *table = TO_VIEW(view, TableView);
	(void)info;
	hide_drop(table);
	if (table->drag && table->drag->landing_count) clear_drag(table);
}

static const DraggingDestination drag_destination = {
	.accepts = accepts_drag, .entered = drag_updated, .updated = drag_updated, .exited = drag_exited, .perform = perform_drag, .ended = drag_ended
};

// MARK: ---按下---
static bool SDLCALL touch_began(View *view, Touch *touch) {
	TableView *table = TO_VIEW(view, TableView);
	if (scroll_view_responder.touch_began(view, touch)) return true;
	if (!table->loaded || !table->count) return false;
	SDL_FPoint point = touch_get_location(touch, view);
	int row = find_row_at(table, point.y);
	bool drags = can_drag(table, row) && get_drag(table), direct = touch->type == TOUCH_DIRECT;
	if (!table->allows_selection && !drags) return false;
	if (table->allows_selection && !direct) view_become_first_responder(view);
	if (drags || (direct && row >= 0 && get_drag(table))) { // 移动之后才知道是不是拖动或滚动，所以松开时才选择
		table->drag->pressed_row = row;
		table->drag->pressed_point = touch->location;
		table->drag->pressed_modifiers = touch->modifiers;
		table->drag->pressed_time = touch->timestamp;
		table->drag->refused = !drags;
	} else if (row >= 0) {
		select_pressed(table, row, touch->modifiers);
	}
	return true;
}

static void SDLCALL touch_moved(View *view, Touch *touch) {
	TableView *table = TO_VIEW(view, TableView);
	int row = table->drag ? table->drag->pressed_row : -1;
	if (row < 0) {
		scroll_view_responder.touch_moved(view, touch);
		return;
	}
	if (table->drag->refused) return;
	SDL_FPoint start = table->drag->pressed_point;
	if (SDL_fabsf(touch->location.x - start.x) < DRAG_DISTANCE && SDL_fabsf(touch->location.y - start.y) < DRAG_DISTANCE) return;
	bool early = touch->type == TOUCH_DIRECT && touch->timestamp < table->drag->pressed_time + TOUCH_DRAG_TIME;
	table->drag->refused = early || row >= table->count || !begin_dragging(table, row); // 按住时行数可能改变
}

static void SDLCALL touch_ended(View *view, Touch *touch) {
	TableView *table = TO_VIEW(view, TableView);
	int row = table->drag ? table->drag->pressed_row : -1;
	if (row < 0) {
		scroll_view_responder.touch_ended(view, touch);
		return;
	}
	table->drag->pressed_row = -1;
	if (!table->allows_selection || row >= table->count || !touch->tap_count) return;
	if (touch->type == TOUCH_DIRECT) view_become_first_responder(view);
	select_pressed(table, row, table->drag->pressed_modifiers);
}

static bool SDLCALL can_cancel_tracking(View *view, const Touch *touch, bool vertical) {
	const TableDrag *drag = TO_VIEW(view, TableView)->drag;
	bool drags = drag && drag->pressed_row >= 0 && !drag->refused && touch->timestamp >= drag->pressed_time + TOUCH_DRAG_TIME;
	return !drags && scroll_view_responder.can_cancel_tracking(view, touch, vertical);
}

static void SDLCALL touch_cancelled(View *view, Touch *touch) {
	TableView *table = TO_VIEW(view, TableView);
	if (table->drag && table->drag->reorder) return; // 改为拖动
	if (table->drag && table->drag->pressed_row >= 0) table->drag->pressed_row = -1;
	else scroll_view_responder.touch_cancelled(view, touch);
}

// 拷贝等由外层的视图响应，它才知道内容是什么。
static CommandState SDLCALL validate_command(View *view, Command command, MenuItem *item) {
	(void)item;
	const TableView *table = TO_VIEW(view, TableView);
	if (command != COMMAND_SELECT_ALL || !table->allows_selection) return COMMAND_UNHANDLED;
	return table->allows_multiple_selection && table->loaded && table->count > 0 ? COMMAND_ENABLED : COMMAND_DISABLED;
}

static void SDLCALL perform_command(View *view, Command command) {
	(void)command; // 只有全选
	TableView *table = TO_VIEW(view, TableView);
	table_view_select_all(table);
	send_selection(table, table->selected_row);
}

static bool SDLCALL press_began(View *view, const KeyPress *press) {
	TableView *table = TO_VIEW(view, TableView);
	if (!table->allows_selection || !table->loaded || !table->count) return false;
	SDL_Keymod mod = press->modifiers & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI | SDL_KMOD_SHIFT);
	if (press->key == SDLK_A && mod & COMMAND_MOD && !(mod & ~COMMAND_MOD) && table->allows_multiple_selection) {
		perform_command(view, COMMAND_SELECT_ALL);
		return true;
	}
	bool extends = mod & SDL_KMOD_SHIFT && table->allows_multiple_selection;
	if (mod & ~SDL_KMOD_SHIFT || (mod && !extends)) return false;
	int row = extends && table->lead_row >= 0 ? table->lead_row : table->selected_row, last = table->count - 1;
	int page = SDL_max(1, (int)(view->height / (get_row_height(table, SDL_max(0, row)) + view->spacing)) - 1);
	int direction = -1;
	switch (press->key) {
		case SDLK_UP: row = row < 0 ? last : row - 1; break;
		case SDLK_DOWN: row++; direction = 1; break;
		case SDLK_PAGEUP: row -= page; break;
		case SDLK_PAGEDOWN: row += page; direction = 1; break;
		case SDLK_HOME: row = 0; direction = 1; break;
		case SDLK_END: row = last; break;
		default: return false;
	}
	row = find_selectable(table, SDL_clamp(row, 0, last), direction);
	if (row < 0) return true;
	bool changed = extends ? select_range(table, table->anchor_row >= 0 ? table->anchor_row : row, row) : table_view_select(table, row);
	view_set_needs_display(view);
	table_view_reveal_row(table, row);
	if (changed) send_selection(table, row);
	return true;
}

// MARK: ---Draw---
// 标题停在顶部，下一个标题靠近时被推走。按动画途中看到的位置计算。top 为列表顶部，与行使用同一坐标。
static void float_header(const TableView *table, float top) {
	for (int i = 0; i < table->cell_count; i++) table->cells[i].view->shift = (SDL_FPoint){0};
	const TableCell *cell = table->floating >= 0 ? find_cell(table, table->floating) : NULL;
	if (!cell) return;
	int next = find_header_index(table, table->floating) + 1;
	const TableCell *pushing = next < table->header_count ? find_cell(table, table->headers[next]) : NULL;
	View *header = cell->view;
	float y = pushing ? SDL_min(top, pushing->view->y - header->height) : top;
	header->shift.y = SDL_max(0, y - header->y);
}

// 选中的颜色画在行的下面，动画途中跟随这一行。没有间隔的几行连在一起。
static bool draw_selection(const TableView *table, const TableCell *cell, ViewDrawContext *ctx) {
	bool joins = table->base.spacing <= 0;
	float radius = table->selected_corner_radius;
	float top = joins && is_selected(table, cell->row - 1) ? 0 : radius;
	float bottom = joins && is_selected(table, cell->row + 1) ? 0 : radius;
	const View *view = cell->view;
	View row = {
		.x = view->x, .y = view->y, .width = view->width, .height = view->height, .opacity = 1,
		.background = background_color(table->selected_color), .corner_radius = {top, top, bottom, bottom}
	};
	return view_draw_background(&row, ctx);
}

// 接收拖放时，松开后放到的一行。
static bool draw_drop_row(const TableView *table, const TableCell *cell, ViewDrawContext *ctx) {
	const View *view = cell->view;
	float radius = table->selected_corner_radius;
	const View row = {
		.x = view->x + 1, .y = view->y + 1, .width = view->width - 2, .height = view->height - 2, .opacity = 1, .corner_radius = {radius, radius, radius, radius},
		.background = background_color(table->selected_color), .border = {.width = 2, .color = COLOR_SELECTED_CONTENT}
	};
	return view_draw_background(&row, ctx);
}

// 插到两行之间时的线，画在行的上面。
static bool SDLCALL draw_above(const View *view, ViewDrawContext *ctx) {
	const TableView *table = TO_VIEW(view, TableView);
	const TableDrag *drag = table->drag;
	if (drag && drag->drop_shown && drag->drop == TABLE_DROP_ABOVE) {
		double offset = get_row_offset(table, drag->drop_row) - (drag->drop_row ? (double)view->spacing / 2 : 0) - (double)scroll_view_get_offset(&table->scroll).y;
		const View line = {
			.x = view->x + view->padding.left, .y = (float)((double)(view->y + view->padding.top) + offset) - DROP_LINE_WIDTH / 2,
			.width = view->width - view->padding.left - view_get_content_insets(view).right, .height = DROP_LINE_WIDTH, .opacity = 1, .background = background_color(COLOR_SELECTED_CONTENT)
		};
		if (!view_draw_background(&line, ctx)) return false;
	}
	return scroll_view_class.draw_above(view, ctx);
}

static bool SDLCALL draw_content(const View *view, ViewDrawContext *ctx) {
	const TableView *table = TO_VIEW(view, TableView);
	// 子视图的滚动距离对齐到像素，这里使用相同的方式。
	SDL_FPoint shift = animation_get_shift(view);
	float offset = SDL_roundf(scroll_view_get_offset(&table->scroll).y * ctx->scale) / ctx->scale;
	float_header(table, view->y - shift.y + offset);
	bool outlined = view->menu && view->menu->is_open && view->menu->view == view && table->clicked_row >= 0;
	const TableDrag *drag = table->drag;
	int drop_row = drag && drag->drop_shown && drag->drop == TABLE_DROP_ON ? drag->drop_row : -1;
	if (!table->selected_color.a && !outlined && drop_row < 0) return true;
	ViewDrawContext inner = *ctx;
	inner.offset_x += shift.x;
	inner.offset_y += shift.y - offset;
	for (int i = 0; i < table->cell_count; i++) {
		const TableCell *cell = &table->cells[i];
		if (cell->row >= 0 && table->selected_color.a && is_selected(table, cell->row) && !is_dragged(table, cell->row) && !draw_selection(table, cell, &inner)) return false;
		if (drop_row >= 0 && cell->row == drop_row && !draw_drop_row(table, cell, &inner)) return false;
		if (!outlined || cell->row != table->clicked_row) continue;
		float radius = table->selected_corner_radius;
		const View outline = {
			.x = cell->view->x + 1, .y = cell->view->y + 1, .width = cell->view->width - 2, .height = cell->view->height - 2, .opacity = 1,
			.corner_radius = {radius, radius, radius, radius}, .border = {.width = 2, .color = COLOR_ACCENT}
		};
		if (!view_draw_background(&outline, &inner)) return false;
	}
	return true;
}

// MARK: ---Public---
void table_view_set_dragging(TableView *table, const TableDragging *dragging) {
	table->dragging = view_copy_associated_value(&table->base, &table->dragging, dragging, sizeof *dragging);
}

void table_view_set_selected_style(TableView *table, SDL_Color color, float corner_radius) {
	table->selected_color = color;
	table->selected_corner_radius = corner_radius;
	view_set_needs_display(&table->base);
}

void table_view_reload(TableView *table) {
	table->loaded = false;
	clear_drag(table);
	table->pending.row = -1;
	for (int i = table->cell_count - 1; i >= 0; i--) {
		if (table->cells[i].row != -1) recycle(table, i);
	}
	view_set_needs_layout(&table->base);
}

void table_view_reload_row(TableView *table, int row) {
	row = get_shown_row(table, row);
	TableCell *cell = row >= 0 && table->loaded && row < table->count ? find_cell(table, row) : NULL;
	if (!cell) return;
	const View *view = cell->view;
	cell->row = -1; // table_view_dequeue 会优先返回它
	if (show_row(table, row, true)) resize_content(table);
	for (int i = table->cell_count - 1; i >= 0; i--) {
		if (table->cells[i].view == view && table->cells[i].row < 0) recycle(table, i); // 换成了另一种样式
	}
	for (int i = 0; i < table->cell_count; i++) table->cells[i].moving = table->cells[i].row >= 0;
	fill(table, false);
	sort_cells(table);
}

bool table_view_select(TableView *table, int row) {
	load(table);
	if (row < 0 || row >= table->count) row = -1;
	if (row >= 0 && is_header(table, row)) return false;
	bool changed = table->selected_row != row || table_view_get_selected_count(table) != (row >= 0);
	clear_selection(table);
	if (row >= 0 && table->selected) set_flag(table, row, true);
	table->selected_row = table->anchor_row = table->lead_row = row;
	return changed;
}

bool table_view_set_selected(TableView *table, int row, bool selected) {
	load(table);
	if (row < 0 || row >= table->count || is_header(table, row)) return false;
	bool changed = is_selected(table, row) != selected;
	if (!prepare_flags(table)) return changed && table_view_select(table, selected ? row : -1);
	set_flag(table, row, selected);
	table->anchor_row = table->lead_row = row;
	if (selected) table->selected_row = row;
	update_selected_row(table);
	return changed;
}

bool table_view_select_all(TableView *table) {
	load(table);
	int before = table_view_get_selected_count(table), row = table->selected_row;
	if (!table->count || !prepare_flags(table)) return false;
	select_range(table, 0, table->count - 1);
	if (row >= 0) table->selected_row = row;
	return table->selected_count != before;
}

bool table_view_is_selected(const TableView *table, int row) {
	return is_selected(table, get_shown_row(table, row));
}

int table_view_get_selected_count(const TableView *table) {
	return table->selected ? table->selected_count : table->selected_row >= 0;
}

int table_view_next_selected(const TableView *table, int row) {
	if (!table->selected) return table->selected_row > row ? table->selected_row : -1;
	for (int i = row + 1; table->selected_count && i < table->count; i++) {
		if (table->selected[i]) return i;
	}
	return -1;
}

void table_view_reveal_row(TableView *table, int row) {
	load(table);
	if (row < 0 || row >= table->count) return;
	reveal_row(table, row);
	table->pending.row = row;
	table->pending.top = false;
}

bool table_view_scroll_to_row(TableView *table, int row) {
	load(table);
	update_content(table);
	if (row < 0 || row >= table->count) return false;
	table->pending.row = table->automatic ? row : -1; // 附近的行显示之后，位置可能改变
	table->pending.top = true;
	return scroll_view_scroll_to(&table->scroll, scroll_view_get_offset(&table->scroll).x, get_scroll_position(table, row));
}

View *table_view_get_cell(const TableView *table, int row) {
	const TableCell *cell = row >= 0 ? find_cell(table, get_shown_row(table, row)) : NULL;
	return cell ? cell->view : NULL;
}

int table_view_get_row(const TableView *table, const View *view) {
	while (view && view->parent != &table->base) view = view->parent;
	for (int i = 0; view && i < table->cell_count; i++) {
		if (table->cells[i].view == view) return get_source_row(table, table->cells[i].row);
	}
	return -1;
}

// MARK: ---LifeCycle---
static void SDLCALL deinit_view(View *view) {
	TableView *table = TO_VIEW(view, TableView);
	if (table->drag) {
		SDL_free(table->drag->reorder);
		SDL_free(table->drag->rows);
		SDL_free(table->drag);
		table->drag = NULL;
	}
	free_heights(table);
	SDL_free(table->headers);
	SDL_free(table->selected);
	SDL_free(table->cells);
	string_pool_clear(&table->identifiers);
	table->headers = NULL;
	table->selected = NULL;
	table->header_count = table->selected_count = 0;
	table->cells = NULL;
	table->cell_count = table->cell_capacity = table->count = 0;
	table->loaded = false;
}

static void SDLCALL get_accessibility(const View *view, AccessibilityElement *element) {
	const TableView *table = TO_VIEW(view, TableView);
	element->role = ACCESSIBILITY_ROLE_TABLE;
	element->value = table->selected_row;
	element->max_value = table->count;
}

static bool SDLCALL get_accessibility_row(const View *view, const View *row_view, AccessibilityElement *element) {
	const TableView *table = TO_VIEW(view, TableView);
	const int row = table_view_get_row(table, row_view);
	if (row < 0) return false;
	element->role = ACCESSIBILITY_ROLE_ROW;
	element->value = row;
	element->selected = table_view_is_selected(table, row);
	return true;
}

static const ViewClass *get_class(void) {
	static ViewClass view_class;
	if (view_class.superclass) return &view_class;
	view_class = view_class_inherit(&scroll_view_class);
	view_class.get_content_magnification = NULL; // 按可见的范围创建内容，不能放大
	view_class.fitting_size = fitting_size;
	view_class.layout_subviews = layout_subviews;
	view_class.prepare_draw = prepare_draw;
	view_class.draw_content = draw_content;
	view_class.draw_above = draw_above;
	view_class.get_accessibility = get_accessibility;
	view_class.get_accessibility_row = get_accessibility_row;
	view_class.deinit = deinit_view;
	return &view_class;
}

static bool SDLCALL autoscroll(View *view, SDL_FPoint location, double *held, double steps) {
	TableView *table = TO_VIEW(view, TableView);
	table->scroll.line_scroll = table->row_height > 0 ? table->row_height : table->estimated_row_height;
	return scroll_view_responder.autoscroll(view, location, held, steps);
}

static const ViewResponder *get_responder(void) {
	static ViewResponder responder;
	responder = scroll_view_responder;
	responder.touch_began = touch_began;
	responder.touch_moved = touch_moved;
	responder.touch_ended = touch_ended;
	responder.touch_cancelled = touch_cancelled;
	responder.can_cancel_tracking = can_cancel_tracking;
	responder.accepts_first_mouse = view_always_accepts_first_mouse;
	responder.dragging_destination = &drag_destination;
	responder.press_began = press_began;
	responder.validate_command = validate_command;
	responder.perform_command = perform_command;
	responder.menu_for_location = menu_for_location;
	responder.selection_anchor_rect = selection_anchor_rect;
	responder.autoscroll = autoscroll;
	return &responder;
}

void table_view_init(TableView *table) {
	*table = (TableView){
		.row_height = 44, .estimated_row_height = 44, .allows_selection = true, .selected_row = -1,
		.row_transition = TRANSITION_OPACITY, .showing_row = -1, .pending = {.row = -1},
		.floating = -1, .anchor_row = -1, .lead_row = -1, .acted_row = -1,
		.selected_color = color_create_dynamic((SDL_Color){0, 122, 255, 46}, (SDL_Color){0, 145, 255, 90}), .selected_corner_radius = 6, .clicked_row = -1
	};
	scroll_view_init(&table->scroll);
	View *base = &table->base;
	base->view_class = get_class();
	base->responder = get_responder();
	base->focus_rule = FOCUS_ALWAYS;
	base->shows_focus_ring = false; // 选中的行已经表示了焦点
	base->leaves_below = true; // 不会盖住停在顶部的标题
}

TableView *table_view_create(void) {
	TableView *table = calloc(1, sizeof(TableView));
	if (!table) return NULL;
	table_view_init(table);
	view_manage_allocation(&table->base);
	return table;
}
