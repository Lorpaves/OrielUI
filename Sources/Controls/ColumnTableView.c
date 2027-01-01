#include "ColumnTableView.h"
#include "ControlDraw.h"
#include "Label.h"
#include <stdlib.h>

// 以下从 macOS 27 的 NSTableView 的 frameOfCellAtColumn:row: 和 headerRectOfColumn: 中读取。
typedef struct Metrics {
	float inset;        // 选中的底色到左右边缘的距离
	float top;          // 第一行上面的空白
	float cell_inset;   // 第一列到 inset 的距离
	float spacing;      // 两列之间的距离
	float radius;
} Metrics;

static const Metrics all_metrics[] = {
	[COLUMN_TABLE_STYLE_INSET] = {10, 5, 6, 17, 8}, [COLUMN_TABLE_STYLE_FULL_WIDTH] = {0, 0, 6, 17, 0}, [COLUMN_TABLE_STYLE_SOURCE_LIST] = {10, 10, 6, 17, 8}
};

#define ROW_HEIGHT 24.0f
#define HEADER_HEIGHT 28.0f
#define HEADER_TEXT_INSET 2.0f // 标题比内容再往右一些
#define HEADER_FONT_SIZE 11.0f
#define DIVIDER_TOP 6.0f
#define DIVIDER_HEIGHT 16.0f
#define SORT_WIDTH 7.0f
#define SORT_RIGHT 8.0f        // 箭头到分隔线的距离
#define DIVIDER_REACH 4.0f     // 分隔线左右多少以内可以拖动
#define DRAG_DISTANCE 5.0f
#define MOVE_ANIMATION ANIMATION_EASE_IN_OUT(0.25f)

static ColumnTableView *from_rows(const TableView *rows) {
	return (ColumnTableView *)((char *)rows - offsetof(ColumnTableView, rows));
}

static ColumnTableView *from_header(const View *header) {
	return (ColumnTableView *)((char *)header - offsetof(ColumnTableView, header));
}

static const Metrics *get_metrics(const ColumnTableView *table) {
	return &all_metrics[table->style];
}

// MARK: ---列---
TableColumn *column_table_view_get_column(const ColumnTableView *table, int column) {
	return column >= 0 && column < table->column_count ? &table->columns[column] : NULL;
}

int column_table_view_get_position(const ColumnTableView *table, int column) {
	for (int i = 0; i < table->column_count; i++) {
		if (table->order[i] == column) return i;
	}
	return -1;
}

static float clamp_width(const TableColumn *column, float width) {
	if (column->max_width > 0) width = SDL_min(width, column->max_width);
	return SDL_max(width, SDL_max(column->min_width, 1));
}

// 从左到右排列，最后一列填满剩余的空间。返回是否有改变，这时标题和全部行都需要重新布局。
static bool place_columns(ColumnTableView *table) {
	const Metrics *m = get_metrics(table);
	View *rows = &table->rows.base;
	const float available = rows->width - view_get_content_insets(rows).right, start = m->inset + m->cell_inset;
	float total = start * 2 - m->spacing;
	int last = -1;
	for (int i = 0; i < table->column_count; i++) {
		if (table->columns[table->order[i]].hidden) continue;
		total += table->columns[table->order[i]].width + m->spacing;
		last = i;
	}
	bool changed = false;
	float x = start;
	for (int i = 0; i <= last; i++) {
		TableColumn *column = &table->columns[table->order[i]];
		if (column->hidden) continue;
		const float width = column->width + (i == last ? SDL_max(0, available - total) : 0);
		changed |= column->x != x || column->shown_width != width;
		column->x = x;
		column->shown_width = width;
		x += column->width + m->spacing;
	}
	table->rows.content_width = last >= 0 && total > available ? total : 0;
	if (!changed) return false;
	rows->internal.layout.valid = table->header.internal.layout.valid = false;
	for (View *row = rows->first_child; row; row = row->next_sibling) row->internal.layout.valid = false;
	return true;
}

static void columns_changed(ColumnTableView *table) {
	view_set_needs_layout(&table->base);
	view_set_needs_layout(&table->header);
	view_set_needs_layout(&table->rows.base);
	for (View *row = table->rows.base.first_child; row; row = row->next_sibling) view_set_needs_layout(row);
}

// 标题占据的范围，到两边的分隔线为止。
static void get_header_range(const ColumnTableView *table, int column, float *start, float *end) {
	const TableColumn *c = &table->columns[column];
	const float half = get_metrics(table)->spacing / 2, inset = get_metrics(table)->cell_inset;
	const int position = column_table_view_get_position(table, column);
	bool first = true;
	for (int i = 0; i < position; i++) first &= table->columns[table->order[i]].hidden;
	*start = c->x - (first ? inset : half);
	*end = c->x + c->shown_width + half;
}

// MARK: ---行---
typedef struct TableRow {
	View base;
	ColumnTableView *table; // 移除后正在淡出的行没有父视图
	int cell_count;
	struct { View *view; float fit; } *cells; // 按列的编号，fit 为适合内容的宽度
} TableRow;

static const ViewClass row_class;

static TableRow *to_row(const View *view) {
	return view && view->view_class == &row_class ? TO_VIEW(view, TableRow) : NULL;
}

static bool SDLCALL layout_row(View *view, LayoutStep step) {
	TableRow *row = to_row(view);
	const ColumnTableView *table = row->table;
	for (int i = 0; i < row->cell_count && i < table->column_count; i++) {
		View *cell = row->cells[i].view;
		const TableColumn *column = &table->columns[i];
		if (!cell) continue;
		if (step == LAYOUT_WIDTH) { // 这时为适合内容的宽度
			row->cells[i].fit = cell->width;
			cell->width = cell->sizing_rule_horizontal == SIZING_RULE_GROW ? column->shown_width : SDL_min(cell->width, column->shown_width);
		}
		if (step == LAYOUT_HEIGHT) cell->height = cell->sizing_rule_vertical == SIZING_RULE_GROW ? view->height : SDL_min(cell->height, view->height);
		if (step != LAYOUT_POSITION) continue;
		cell->x = view->x + column->x + (column->shown_width - cell->width) * column->alignment;
		cell->y = view->y + (view->height - cell->height) / 2;
	}
	return true;
}

static bool SDLCALL draw_row(const View *view, ViewDrawContext *ctx) {
	const ColumnTableView *table = to_row(view)->table;
	const TableView *rows = &table->rows;
	const Metrics *m = get_metrics(table);
	const int index = view->parent ? table_view_get_row(rows, view) : -1;
	const bool selected = table_view_is_selected(rows, index);
	if (index < 0 || (!selected && !(table->alternates_rows && index % 2))) return true;
	View shape = {.x = view->x + m->inset, .y = view->y, .width = view->width - m->inset * 2, .height = view->height, .opacity = 1, .corner_radius = {m->radius, m->radius, m->radius, m->radius}};
	if (!selected) {
		shape.background = background_color(color_create_dynamic((SDL_Color){244, 245, 245, 255}, (SDL_Color){255, 255, 255, 12}));
		return view_draw_background(&shape, ctx);
	}
	const bool active = view_window_is_active(ctx) && rows->base.is_first_responder;
	const bool above = table_view_is_selected(rows, index - 1), below = table_view_is_selected(rows, index + 1);
	if (above) shape.corner_radius.top_left = shape.corner_radius.top_right = 0;
	if (below) shape.corner_radius.bottom_left = shape.corner_radius.bottom_right = 0;
	shape.background = background_color(active ? COLOR_SELECTED_CONTENT : COLOR_UNEMPHASIZED_SELECTION);
	if (!view_draw_background(&shape, ctx)) return false;
	if (below) { // 连续选中的行之间有一条淡淡的线
		const float inset = m->inset + m->cell_inset;
		const SDL_Color line = active ? (SDL_Color){255, 255, 255, 51} : COLOR_SEPARATOR;
		if (!control_draw_shape((SDL_FRect){view->x + inset, view->y + view->height - 1, view->width - inset * 2, 1}, 0, line, ctx)) return false;
	}
	if (active) ctx->label_color = (SDL_Color){255, 255, 255, 255};
	return true;
}

static void SDLCALL deinit_row(View *view) {
	TableRow *row = to_row(view);
	SDL_free(row->cells);
	row->cells = NULL;
	row->cell_count = 0;
}

static const ViewClass row_class = {.layout_subviews = layout_row, .draw_content = draw_row, .get_drawn_bounds = view_draws_nearby, .deinit = deinit_row};

// 滚动条出现之后占用一列，只有 rows 会重新布局，所以在这里再排列一次。
static const ViewClass *super_class;

static bool SDLCALL layout_rows(View *view, LayoutStep step) {
	ColumnTableView *table = from_rows(TO_VIEW(view, TableView));
	View *header = &table->header;
	if (step == LAYOUT_WIDTH && place_columns(table)) view_layout_in(header, (SDL_FRect){header->x, header->y, header->width, header->height});
	return super_class->layout_subviews(view, step);
}

static const ViewClass *get_rows_class(const ViewClass *original) {
	static ViewClass rows_class;
	if (!super_class) {
		super_class = original;
		rows_class = *original;
		rows_class.layout_subviews = layout_rows;
	}
	return &rows_class;
}

static int SDLCALL get_row_count(TableView *rows) {
	ColumnTableView *table = from_rows(rows);
	return table->row_count ? table->row_count(table) : 0;
}

static bool reserve_cells(TableRow *row, int count) {
	if (count <= row->cell_count) return true;
	void *cells = SDL_realloc(row->cells, (size_t)count * sizeof *row->cells);
	if (!cells) return false;
	row->cells = cells;
	SDL_memset(row->cells + row->cell_count, 0, (size_t)(count - row->cell_count) * sizeof *row->cells);
	row->cell_count = count;
	return true;
}

static View *SDLCALL get_row(TableView *rows, int index) {
	ColumnTableView *table = from_rows(rows);
	View *view = table_view_dequeue(rows, "row");
	TableRow *row = view ? to_row(view) : calloc(1, sizeof *row);
	if (!row) return NULL;
	if (!view) {
		view = &row->base;
		view_init(view);
		view_manage_allocation(view);
		view->view_class = &row_class;
		row->table = table;
	}
	if (!reserve_cells(row, table->column_count)) return view;
	for (int i = 0; i < table->column_count; i++) {
		View *old = row->cells[i].view;
		if (old) old->hidden = table->columns[i].hidden;
		if (table->columns[i].hidden || !table->view_for_cell) continue;
		View *cell = table->view_for_cell(table, index, i, old);
		if (cell == old) continue;
		if (old) view_destroy(old);
		row->cells[i].view = cell;
		if (!cell) continue;
		view_add_subview(view, cell);
		view_release(cell); // 由行持有
	}
	return view;
}

static void SDLCALL select_row(TableView *rows, int row) {
	ColumnTableView *table = from_rows(rows);
	if (table->on_select) table->on_select(table, row);
}

View *column_table_view_get_cell(const ColumnTableView *table, int row, int column) {
	const TableRow *found = to_row(table_view_get_cell(&table->rows, row));
	return found && column >= 0 && column < found->cell_count ? found->cells[column].view : NULL;
}

View *column_table_view_text_cell(View *reused, const char *text) {
	Label *label = reused ? TO_VIEW(reused, Label) : label_create(NULL);
	if (!label) return NULL;
	if (!reused) {
		label_set_font(label, 13, FONT_WEIGHT_REGULAR);
		label->text_color = COLOR_LABEL;
		label->max_lines = 1;
	}
	label_set_text(label, text);
	return &label->base;
}

// 松开时已经选择，再告诉应用双击。之后不能再使用 rows。
static void SDLCALL rows_touch_ended(View *view, Touch *touch) {
	ColumnTableView *table = from_rows(TO_VIEW(view, TableView));
	const int clicks = touch->tap_count;
	const SDL_FPoint location = touch_get_location(touch, view);
	View *held = view_retain(&table->base);
	table->super_responder->touch_ended(view, touch);
	const bool alive = !held || held->internal.references > 1;
	int row = -1;
	for (const View *child = alive && clicks == 2 ? view->first_child : NULL; child; child = child->next_sibling) {
		const float y = child->y - scroll_view_get_offset(&table->rows.scroll).y;
		if (!child->omitted && location.y >= y && location.y < y + child->height && view_contains(view, location)) row = table_view_get_row(&table->rows, child);
	}
	if (row >= 0 && table->on_double_click) table->on_double_click(table, row);
	view_release(held);
}

// MARK: ---标题---
typedef struct HeaderCell {
	View base;
	Label label;
	int column;
	struct PathCache *arrow_cache;
} HeaderCell;

static const ViewClass header_cell_class;

static HeaderCell *find_header(const ColumnTableView *table, int column) {
	for (View *view = table->header.first_child; view; view = view->next_sibling) {
		if (TO_VIEW(view, HeaderCell)->column == column) return TO_VIEW(view, HeaderCell);
	}
	return NULL;
}

static bool SDLCALL layout_header_cell(View *view, LayoutStep step) {
	HeaderCell *cell = TO_VIEW(view, HeaderCell);
	const ColumnTableView *table = from_header(view->parent);
	const TableColumn *column = &table->columns[cell->column];
	View *label = &cell->label.base;
	float start, end;
	get_header_range(table, cell->column, &start, &end);
	const float left = column->x - start + HEADER_TEXT_INSET, arrow = table->sorted_column == cell->column ? SORT_WIDTH + SORT_RIGHT + 4 : 0;
	const float space = SDL_max(0, end - column->x - HEADER_TEXT_INSET * 2 - arrow);
	if (step == LAYOUT_WIDTH) label->width = SDL_min(label->width, space);
	if (step != LAYOUT_POSITION) return true;
	label->x = view->x + left + SDL_max(0, SDL_min(space, column->shown_width - HEADER_TEXT_INSET) - label->width) * column->alignment;
	label->y = view->y + (view->height - label->height) / 2;
	return true;
}

static bool SDLCALL draw_header_cell(const View *view, ViewDrawContext *ctx) {
	static ControlSymbol arrows[2] = {
		{.data = "M.7 .7L3.5 3.5L6.3 .7", .size = {7, 4.2f}, .stroke = 1.3f}, {.data = "M.7 3.5L3.5 .7L6.3 3.5", .size = {7, 4.2f}, .stroke = 1.3f}
	};
	HeaderCell *cell = TO_VIEW(view, HeaderCell);
	const ColumnTableView *table = from_header(view->parent);
	const bool sorted = table->sorted_column == cell->column, pressed = table->drag.column == cell->column;
	if (pressed && !control_draw_shape((SDL_FRect){view->x, view->y, view->width, view->height - 1}, 0, COLOR_FILL, ctx)) return false;
	const float right = view->x + view->width;
	if (!control_draw_shape((SDL_FRect){right - 0.5f, view->y + DIVIDER_TOP, 1, DIVIDER_HEIGHT}, 0, COLOR_SEPARATOR, ctx)) return false;
	if (!sorted) return true;
	const SDL_FRect rect = {right - SORT_RIGHT - SORT_WIDTH, view->y + view->height / 2 - 1.6f, SORT_WIDTH, 4.2f};
	return control_draw_symbol(&arrows[table->sort_ascending], rect, COLOR_SECONDARY_LABEL, &cell->arrow_cache, ctx);
}

static void SDLCALL deinit_header_cell(View *view) {
	HeaderCell *cell = TO_VIEW(view, HeaderCell);
	label_deinit(&cell->label);
	control_clear_symbol(&cell->arrow_cache);
}

static const ViewClass header_cell_class = {
	.layout_subviews = layout_header_cell, .draw_content = draw_header_cell, .get_drawn_bounds = view_draws_nearby, .deinit = deinit_header_cell
};

static bool SDLCALL layout_header(View *view, LayoutStep step) {
	const ColumnTableView *table = from_header(view);
	for (View *child = view->first_child; child; child = child->next_sibling) {
		const int column = TO_VIEW(child, HeaderCell)->column;
		float start, end;
		if (child->hidden) continue;
		get_header_range(table, column, &start, &end);
		if (step == LAYOUT_WIDTH) child->width = end - start;
		if (step == LAYOUT_HEIGHT) child->height = view->height;
		if (step == LAYOUT_POSITION) child->x = view->x + start, child->y = view->y;
	}
	return true;
}

static bool SDLCALL draw_header(const View *view, ViewDrawContext *ctx) {
	return control_draw_shape((SDL_FRect){view->x, view->y + view->height - 1, view->width, 1}, 0, COLOR_SEPARATOR, ctx);
}

static const ViewClass header_class = {.layout_subviews = layout_header, .draw_content = draw_header, .get_drawn_bounds = view_draws_nearby};

static void update_header_font(ColumnTableView *table) {
	for (View *view = table->header.first_child; view; view = view->next_sibling) {
		HeaderCell *cell = TO_VIEW(view, HeaderCell);
		label_set_font(&cell->label, HEADER_FONT_SIZE, cell->column == table->sorted_column ? FONT_WEIGHT_BOLD : FONT_WEIGHT_REGULAR);
	}
	columns_changed(table);
}

// MARK: ---拖动标题---
// location 换算到列的坐标。
static float get_column_x(const ColumnTableView *table, SDL_FPoint location) {
	return location.x - table->header.x + table->header.bounds_origin.x;
}

// 分隔线属于它左边的一列，附近没有时为 -1。
static int find_divider(const ColumnTableView *table, float x) {
	for (int i = table->column_count - 1; i >= 0 && table->allows_column_resizing; i--) { // 很窄的列叠在一起时，右边的优先
		const int column = table->order[i];
		float start, end;
		if (table->columns[column].hidden) continue;
		get_header_range(table, column, &start, &end);
		if (SDL_fabsf(x - end) <= DIVIDER_REACH) return column;
	}
	return -1;
}

static int find_column(const ColumnTableView *table, float x) {
	for (int i = 0; i < table->column_count; i++) {
		float start, end;
		if (table->columns[i].hidden) continue;
		get_header_range(table, i, &start, &end);
		if (x >= start && x < end) return i;
	}
	return -1;
}

static bool SDLCALL header_touch_began(View *view, Touch *touch) {
	ColumnTableView *table = from_header(view);
	const float x = get_column_x(table, touch_get_location(touch, view));
	const int divider = find_divider(table, x), column = divider >= 0 ? -1 : find_column(table, x);
	if (divider >= 0 && touch->tap_count == 2) {
		column_table_view_size_to_fit(table, divider);
		if (table->on_columns_change) table->on_columns_change(table);
		return true;
	}
	table->drag.divider = divider;
	table->drag.column = column;
	table->drag.start_x = x;
	table->drag.moved = false;
	table->drag.shift = 0;
	if (divider >= 0) table->drag.start_width = table->columns[divider].shown_width;
	if (column >= 0) table->drag.grab = x - table->columns[column].x;
	view_set_needs_display(view);
	return true;
}

// 正在拖动的标题跟着指针，越过旁边一列的一半时交换位置。
static void drag_column(ColumnTableView *table, float x) {
	const int column = table->drag.column;
	HeaderCell *cell = find_header(table, column);
	float left = x - table->drag.grab;
	const TableColumn *dragged = &table->columns[column];
	for (int step = -1; step <= 1; step += 2) {
		int position = column_table_view_get_position(table, column) + step;
		while (position >= 0 && position < table->column_count && table->columns[table->order[position]].hidden) position += step;
		if (position < 0 || position >= table->column_count) continue;
		const TableColumn *other = &table->columns[table->order[position]];
		const float middle = other->x + other->width / 2;
		if (step < 0 ? left >= middle : left + dragged->width <= middle) continue;
		animation_begin(&table->base, MOVE_ANIMATION);
		column_table_view_move_column(table, column, position);
		place_columns(table);
		animation_end();
		break;
	}
	table->drag.shift = left - dragged->x;
	if (cell) cell->base.transform.translation.x = table->drag.shift;
	view_set_needs_display(&table->header);
}

static void SDLCALL header_touch_moved(View *view, Touch *touch) {
	ColumnTableView *table = from_header(view);
	const float x = get_column_x(table, touch_get_location(touch, view));
	if (table->drag.divider >= 0) {
		column_table_view_set_width(table, table->drag.divider, table->drag.start_width + x - table->drag.start_x);
		table->drag.moved = true;
		return;
	}
	if (table->drag.column < 0 || !table->allows_column_reordering) return;
	if (!table->drag.moved && SDL_fabsf(x - table->drag.start_x) < DRAG_DISTANCE) return;
	table->drag.moved = true;
	drag_column(table, x);
}

static void SDLCALL header_touch_cancelled(View *view, Touch *touch) {
	(void)touch;
	ColumnTableView *table = from_header(view);
	HeaderCell *cell = find_header(table, table->drag.column);
	if (cell && table->drag.moved) { // 滑到最后的位置
		animation_begin(view, MOVE_ANIMATION);
		cell->base.transform.translation.x = 0;
		animation_end();
	}
	table->drag.column = table->drag.divider = -1;
	view_set_needs_display(view);
}

static void SDLCALL header_touch_ended(View *view, Touch *touch) {
	ColumnTableView *table = from_header(view);
	const int column = table->drag.column;
	const bool moved = table->drag.moved;
	const float x = get_column_x(table, touch_get_location(touch, view));
	header_touch_cancelled(view, touch);
	if (moved) {
		if (table->on_columns_change) table->on_columns_change(table);
		return;
	}
	if (column < 0 || find_column(table, x) != column || !table->columns[column].sortable || !table->on_sort) return;
	const bool ascending = table->sorted_column == column ? !table->sort_ascending : true;
	column_table_view_set_sort(table, column, ascending);
	table->on_sort(table, column, ascending);
}

static bool SDLCALL header_can_cancel(View *view, const Touch *touch, bool vertical) {
	(void)view, (void)touch;
	return vertical;
}

static SDL_SystemCursor SDLCALL header_cursor(View *view, SDL_FPoint location) {
	const ColumnTableView *table = from_header(view);
	return table->drag.divider >= 0 || find_divider(table, get_column_x(table, location)) >= 0 ? SDL_SYSTEM_CURSOR_EW_RESIZE : SDL_SYSTEM_CURSOR_DEFAULT;
}

static View *SDLCALL header_hit_test(View *view, SDL_FPoint point) {
	return view_contains(view, point) ? view : NULL; // 全部由标题栏响应
}

static const ViewResponder header_responder = {
	.touch_began = header_touch_began, .touch_moved = header_touch_moved, .touch_ended = header_touch_ended, .touch_cancelled = header_touch_cancelled,
	.can_cancel_tracking = header_can_cancel, .accepts_first_mouse = view_always_accepts_first_mouse, .cursor_for_location = header_cursor, .hit_test = header_hit_test
};

// MARK: ---布局---
static bool SDLCALL layout_subviews(View *view, LayoutStep step) {
	view_default_layout_subviews(view, step, false, false);
	if (step == LAYOUT_WIDTH) place_columns(TO_VIEW(view, ColumnTableView));
	return true;
}

// 标题跟着内容横向滚动。
static void SDLCALL prepare_draw(View *view) {
	ColumnTableView *table = TO_VIEW(view, ColumnTableView);
	table->header.bounds_origin.x = scroll_view_get_offset(&table->rows.scroll).x;
}

static void SDLCALL get_accessibility(const View *view, AccessibilityElement *element) {
	const ColumnTableView *table = TO_VIEW(view, ColumnTableView);
	element->role = ACCESSIBILITY_ROLE_TABLE;
	element->value = table->rows.selected_row;
	element->max_value = table->rows.count;
	element->enabled = true;
}

static void SDLCALL deinit_view(View *view) {
	ColumnTableView *table = TO_VIEW(view, ColumnTableView);
	for (int i = 0; i < table->column_count; i++) SDL_free(table->columns[i].title);
	SDL_free(table->columns);
	SDL_free(table->order);
	table->columns = NULL;
	table->order = NULL;
	table->column_count = 0;
}

static const ViewClass table_class = {.layout_subviews = layout_subviews, .prepare_draw = prepare_draw, .get_accessibility = get_accessibility, .deinit = deinit_view};

// MARK: ---属性---
int column_table_view_add_column(ColumnTableView *table, const char *title, float width) {
	const int index = table->column_count;
	TableColumn *columns = SDL_realloc(table->columns, (size_t)(index + 1) * sizeof *columns);
	if (columns) table->columns = columns;
	int *order = SDL_realloc(table->order, (size_t)(index + 1) * sizeof *order);
	if (order) table->order = order;
	HeaderCell *cell = columns && order ? calloc(1, sizeof *cell) : NULL;
	char *copy = cell ? SDL_strdup(title ? title : "") : NULL;
	if (!copy) {
		free(cell);
		return -1;
	}
	columns[index] = (TableColumn){.title = copy, .width = SDL_max(width, 1), .min_width = 10, .sortable = true};
	order[index] = index;
	table->column_count++;
	View *base = &cell->base;
	view_init(base);
	view_manage_allocation(base);
	base->view_class = &header_cell_class;
	cell->column = index;
	label_init(&cell->label, title);
	label_set_font(&cell->label, HEADER_FONT_SIZE, FONT_WEIGHT_REGULAR);
	cell->label.text_color = COLOR_LABEL;
	cell->label.max_lines = 1;
	view_add_subview(base, &cell->label.base);
	view_add_subview(&table->header, base);
	view_release(base);
	table_view_reload(&table->rows);
	columns_changed(table);
	return index;
}

bool column_table_view_set_title(ColumnTableView *table, int column, const char *title) {
	TableColumn *found = column_table_view_get_column(table, column);
	HeaderCell *cell = find_header(table, column);
	char *copy = found && cell ? SDL_strdup(title ? title : "") : NULL;
	if (!copy) return false;
	SDL_free(found->title);
	found->title = copy;
	return label_set_text(&cell->label, title);
}

void column_table_view_set_width(ColumnTableView *table, int column, float width) {
	TableColumn *found = column_table_view_get_column(table, column);
	if (!found) return;
	found->width = clamp_width(found, width);
	columns_changed(table);
}

void column_table_view_set_hidden(ColumnTableView *table, int column, bool hidden) {
	TableColumn *found = column_table_view_get_column(table, column);
	HeaderCell *cell = find_header(table, column);
	if (!found || !cell || found->hidden == hidden) return;
	found->hidden = cell->base.hidden = hidden;
	table_view_reload(&table->rows);
	columns_changed(table);
}

void column_table_view_move_column(ColumnTableView *table, int column, int position) {
	const int from = column_table_view_get_position(table, column);
	if (from < 0) return;
	position = SDL_clamp(position, 0, table->column_count - 1);
	for (int i = from; i != position; i += position > from ? 1 : -1) table->order[i] = table->order[i + (position > from ? 1 : -1)];
	table->order[position] = column;
	columns_changed(table);
}

void column_table_view_size_to_fit(ColumnTableView *table, int column) {
	const HeaderCell *cell = find_header(table, column);
	if (!cell) return;
	Label title;
	label_init(&title, table->columns[column].title);
	label_set_font(&title, HEADER_FONT_SIZE, FONT_WEIGHT_BOLD);
	view_layout(&title.base);
	float width = title.base.width + HEADER_TEXT_INSET + (table->columns[column].sortable && table->on_sort ? SORT_WIDTH + 4 : 0);
	view_destroy(&title.base);
	for (const View *view = table->rows.base.first_child; view; view = view->next_sibling) {
		const TableRow *row = view->omitted ? NULL : to_row(view);
		if (row && column < row->cell_count && row->cells[column].view) width = SDL_max(width, row->cells[column].fit);
	}
	column_table_view_set_width(table, column, SDL_ceilf(width));
}

void column_table_view_set_sort(ColumnTableView *table, int column, bool ascending) {
	table->sorted_column = column_table_view_get_column(table, column) ? column : -1;
	table->sort_ascending = ascending;
	update_header_font(table);
}

static void update_style(ColumnTableView *table) {
	const Metrics *m = get_metrics(table);
	View *rows = &table->rows.base;
	rows->padding = (EdgeInset){.top = m->top, .bottom = m->top};
	table->rows.selected_corner_radius = m->radius;
	table->base.background = background_color(table->style == COLUMN_TABLE_STYLE_SOURCE_LIST ? (SDL_Color){0} : color_create_dynamic((SDL_Color){255, 255, 255, 255}, (SDL_Color){30, 30, 30, 255}));
	table->header.hidden = !table->shows_header;
	columns_changed(table);
}

void column_table_view_set_style(ColumnTableView *table, ColumnTableStyle style) {
	table->style = style;
	update_style(table);
}

void column_table_view_set_shows_header(ColumnTableView *table, bool shows_header) {
	table->shows_header = shows_header;
	update_style(table);
}

void column_table_view_set_alternates_rows(ColumnTableView *table, bool alternates_rows) {
	table->alternates_rows = alternates_rows;
	view_set_needs_display(&table->base);
}

// MARK: ---LifeCycle---
void column_table_view_init(ColumnTableView *table) {
	*table = (ColumnTableView){
		.shows_header = true, .allows_column_reordering = true, .allows_column_resizing = true, .sorted_column = -1, .sort_ascending = true, .drag = {.column = -1, .divider = -1}
	};
	View *base = &table->base, *header = &table->header;
	TableView *rows = &table->rows;
	view_init(base);
	base->view_class = &table_class;
	base->sizing_rule_horizontal = base->sizing_rule_vertical = SIZING_RULE_GROW;
	view_init(header);
	header->view_class = &header_class;
	header->responder = &header_responder;
	header->sizing_rule_horizontal = SIZING_RULE_GROW;
	header->sizing_rule_vertical = SIZING_RULE_FIXED;
	header->height = HEADER_HEIGHT;
	header->clip_to_bounds = true;
	table_view_init(rows);
	rows->row_count = get_row_count;
	rows->cell_for_row = get_row;
	rows->on_select = select_row;
	rows->row_height = ROW_HEIGHT;
	rows->selected_color = (SDL_Color){0}; // 由每一行自己画
	rows->scroll.horizontal = true;
	rows->base.sizing_rule_horizontal = rows->base.sizing_rule_vertical = SIZING_RULE_GROW;
	rows->base.view_class = get_rows_class(rows->base.view_class);
	table->super_responder = rows->base.responder;
	table->row_responder = *rows->base.responder;
	table->row_responder.touch_ended = rows_touch_ended;
	rows->base.responder = &table->row_responder;
	view_add_subview(base, header);
	view_add_subview(base, &rows->base);
	update_style(table);
}

ColumnTableView *column_table_view_create(void) {
	ColumnTableView *table = calloc(1, sizeof *table);
	if (!table) return NULL;
	column_table_view_init(table);
	view_manage_allocation(&table->base);
	return table;
}
