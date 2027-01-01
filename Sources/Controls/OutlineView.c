#include "OutlineView.h"
#include "ControlDraw.h"
#include <stdlib.h>

// 以下从 macOS 27 的 NSOutlineView 的 frameOfOutlineCellAtRow: 和 frameOfCellAtColumn:row: 中读取。
#define INDENTATION 13.0f
#define TRIANGLE_LEFT -4.0f // 三角相对于这一列的内容
#define TRIANGLE_WIDTH 13.0f
#define TOGGLE_ANIMATION ANIMATION_EASE_IN_OUT(0.25f)

typedef struct OutlineRow {
	void *item;
	int level;
	bool expandable;
} OutlineRow;

static OutlineView *from_table(const ColumnTableView *table) {
	return (OutlineView *)table; // 第一个成员
}

// MARK: ---展开的项---
// 开放寻址的散列表，空位为 NULL。
static size_t get_slot(const OutlineView *outline, const void *item) {
	const size_t mask = (size_t)outline->expanded_capacity - 1;
	size_t slot = (size_t)(((Uint64)(uintptr_t)item * 0x9E3779B97F4A7C15ull) >> 32) & mask;
	while (outline->expanded[slot] && outline->expanded[slot] != item) slot = (slot + 1) & mask;
	return slot;
}

bool outline_view_is_expanded(const OutlineView *outline, const void *item) {
	return item && outline->expanded_capacity && outline->expanded[get_slot(outline, item)] == item;
}

static bool grow_expanded(OutlineView *outline) {
	if ((outline->expanded_count + 1) * 2 <= outline->expanded_capacity) return true;
	OutlineView larger = {.expanded_capacity = SDL_max(16, outline->expanded_capacity * 2)};
	larger.expanded = SDL_calloc((size_t)larger.expanded_capacity, sizeof *larger.expanded);
	if (!larger.expanded) return false;
	for (int i = 0; i < outline->expanded_capacity; i++) {
		if (outline->expanded[i]) larger.expanded[get_slot(&larger, outline->expanded[i])] = outline->expanded[i];
	}
	SDL_free(outline->expanded);
	outline->expanded = larger.expanded;
	outline->expanded_capacity = larger.expanded_capacity;
	return true;
}

static void set_expanded(OutlineView *outline, void *item, bool expanded) {
	if (!item || outline_view_is_expanded(outline, item) == expanded || (expanded && !grow_expanded(outline))) return;
	size_t slot = get_slot(outline, item);
	if (expanded) {
		outline->expanded[slot] = item;
		outline->expanded_count++;
		return;
	}
	outline->expanded_count--;
	outline->expanded[slot] = NULL;
	// 之后相连的重新放一次，查找时才不会在空位停下。
	const size_t mask = (size_t)outline->expanded_capacity - 1;
	for (slot = (slot + 1) & mask; outline->expanded[slot]; slot = (slot + 1) & mask) {
		void *moved = outline->expanded[slot];
		outline->expanded[slot] = NULL;
		outline->expanded[get_slot(outline, moved)] = moved;
	}
}

// MARK: ---看得到的项---
static int get_child_count(OutlineView *outline, void *item) {
	return outline->child_count && outline->child_at ? SDL_max(0, outline->child_count(outline, item)) : 0;
}

static bool is_expandable(OutlineView *outline, void *item) {
	return outline->is_expandable ? outline->is_expandable(outline, item) : get_child_count(outline, item) > 0;
}

typedef struct RowList {
	OutlineRow *rows;
	int count, capacity;
} RowList;

// 依次添加 item 的子项，以及其中展开的子项。
static bool collect(OutlineView *outline, void *item, int level, RowList *list) {
	const int count = get_child_count(outline, item);
	for (int i = 0; i < count; i++) {
		void *child = outline->child_at(outline, item, i);
		if (!child) continue;
		if (list->count == list->capacity) {
			const int capacity = SDL_max(32, list->capacity * 2);
			OutlineRow *rows = SDL_realloc(list->rows, (size_t)capacity * sizeof *rows);
			if (!rows) return false;
			list->rows = rows;
			list->capacity = capacity;
		}
		const bool expandable = is_expandable(outline, child);
		list->rows[list->count++] = (OutlineRow){child, level, expandable};
		if (expandable && outline_view_is_expanded(outline, child) && !collect(outline, child, level + 1, list)) return false;
	}
	return true;
}

static void load(OutlineView *outline) {
	if (outline->loaded) return;
	RowList list = {outline->items, 0, outline->item_capacity};
	outline->loaded = true;
	collect(outline, NULL, 0, &list);
	outline->items = list.rows;
	outline->item_count = list.count;
	outline->item_capacity = list.capacity;
}

// row 之后，在它里面的有几行。
static int count_inside(const OutlineView *outline, int row) {
	int end = row + 1;
	while (end < outline->item_count && outline->items[end].level > outline->items[row].level) end++;
	return end - row - 1;
}

// 把 first 开始的 removed 行换成 list，并告诉列表。
static void replace_rows(OutlineView *outline, int first, int removed, const RowList *list) {
	const int count = outline->item_count - removed + list->count;
	if (count > outline->item_capacity) {
		const int capacity = SDL_max(count, outline->item_capacity * 2);
		OutlineRow *items = SDL_realloc(outline->items, (size_t)capacity * sizeof *items);
		if (!items) return;
		outline->items = items;
		outline->item_capacity = capacity;
	}
	TableView *rows = &outline->table.rows;
	const int rest = outline->item_count - first - removed;
	if (removed) {
		SDL_memmove(outline->items + first, outline->items + first + removed, (size_t)rest * sizeof *outline->items);
		outline->item_count -= removed;
		table_view_remove_rows(rows, first, removed);
	}
	if (list->count) {
		SDL_memmove(outline->items + first + list->count, outline->items + first, (size_t)rest * sizeof *outline->items);
		SDL_memcpy(outline->items + first, list->rows, (size_t)list->count * sizeof *outline->items);
		outline->item_count += list->count;
		table_view_insert_rows(rows, first, list->count);
	}
}

// 展开或收起看得到的一行。
static void toggle_row(OutlineView *outline, int row, bool expanded) {
	void *item = outline->items[row].item;
	if (outline_view_is_expanded(outline, item) == expanded) return;
	set_expanded(outline, item, expanded);
	RowList list = {0};
	if (expanded) collect(outline, item, outline->items[row].level + 1, &list);
	replace_rows(outline, row + 1, expanded ? 0 : count_inside(outline, row), &list);
	SDL_free(list.rows);
	table_view_reload_row(&outline->table.rows, row); // 三角的方向
}

static void set_children_expanded(OutlineView *outline, void *item, bool expanded) {
	const int count = get_child_count(outline, item);
	for (int i = 0; i < count; i++) {
		void *child = outline->child_at(outline, item, i);
		if (!child || (expanded && !is_expandable(outline, child))) continue;
		set_children_expanded(outline, child, expanded);
		set_expanded(outline, child, expanded);
	}
}

static void change_item(OutlineView *outline, void *item, bool expanded, bool includes_children) {
	if (!item) {
		const int count = get_child_count(outline, NULL);
		for (int i = 0; i < count; i++) {
			void *child = outline->child_at(outline, NULL, i);
			if (child) change_item(outline, child, expanded, includes_children);
		}
		return;
	}
	const int row = outline_view_get_row(outline, item);
	if (expanded && !is_expandable(outline, item)) return;
	if (row < 0) { // 现在看不到，只需要记住
		if (includes_children) set_children_expanded(outline, item, expanded);
		set_expanded(outline, item, expanded);
		return;
	}
	const bool was_expanded = outline_view_is_expanded(outline, item);
	if (includes_children && expanded && was_expanded) { // 里面有的已经展开，逐个展开剩下的
		for (int i = row + 1; i <= row + count_inside(outline, row); i++) {
			if (outline->items[i].expandable) toggle_row(outline, i, true);
		}
		set_children_expanded(outline, item, true);
		return;
	}
	if (includes_children && expanded) set_children_expanded(outline, item, true);
	toggle_row(outline, row, expanded);
	if (includes_children && !expanded) set_children_expanded(outline, item, false);
}

void outline_view_expand_item(OutlineView *outline, void *item, bool includes_children) {
	change_item(outline, item, true, includes_children);
}

void outline_view_collapse_item(OutlineView *outline, void *item, bool includes_children) {
	change_item(outline, item, false, includes_children);
}

// 用户展开或收起，带动画。之后不能再使用 outline。
static void toggle_by_user(OutlineView *outline, int row, bool includes_children) {
	void *item = outline->items[row].item;
	const bool expanded = !outline_view_is_expanded(outline, item);
	animation_begin(&outline->base, TOGGLE_ANIMATION);
	change_item(outline, item, expanded, includes_children);
	animation_end();
	if (outline->on_expand) outline->on_expand(outline, item, expanded);
}

// MARK: ---三角---
typedef struct OutlineCell {
	View base;
	OutlineView *outline; // 所在的行移除后正在淡出时，不能从父视图找到
	View *content;
	void *item;
	float indent;
	bool expandable, pressed;
	struct PathCache *arrow_caches[2];
} OutlineCell;

static bool SDLCALL layout_cell(View *view, LayoutStep step) {
	const OutlineCell *cell = TO_VIEW(view, OutlineCell);
	View *content = cell->content;
	const float left = cell->indent + TRIANGLE_LEFT + TRIANGLE_WIDTH;
	if (!content) return true;
	if (step == LAYOUT_WIDTH) content->width = content->sizing_rule_horizontal == SIZING_RULE_GROW ? SDL_max(0, view->width - left) : SDL_min(content->width, SDL_max(0, view->width - left));
	if (step == LAYOUT_HEIGHT) content->height = content->sizing_rule_vertical == SIZING_RULE_GROW ? view->height : SDL_min(content->height, view->height);
	if (step == LAYOUT_POSITION) content->x = view->x + left, content->y = view->y + (view->height - content->height) / 2;
	return true;
}

static Size SDLCALL fitting_size(View *view, float width, float height) {
	(void)width, (void)height;
	const OutlineCell *cell = TO_VIEW(view, OutlineCell);
	const View *content = cell->content;
	return (Size){cell->indent + TRIANGLE_LEFT + TRIANGLE_WIDTH + (content ? content->width : 0), content ? content->height : 0};
}

static SDL_FRect get_triangle(const OutlineCell *cell) {
	const View *view = &cell->base;
	return (SDL_FRect){view->x + cell->indent + TRIANGLE_LEFT, view->y, TRIANGLE_WIDTH, view->height};
}

static bool SDLCALL draw_cell(const View *view, ViewDrawContext *ctx) {
	OutlineCell *cell = TO_VIEW(view, OutlineCell);
	if (!cell->expandable) return true;
	const bool expanded = outline_view_is_expanded(cell->outline, cell->item);
	const SDL_FRect area = get_triangle(cell);
	const SDL_FPoint center = {area.x + area.w / 2, area.y + area.h / 2};
	// 选中的行中与文字一起变成白色。
	const SDL_Color color = ctx->label_color.a ? ctx->label_color : cell->pressed ? COLOR_LABEL : COLOR_SECONDARY_LABEL;
	return control_draw_disclosure(center, expanded, color, &cell->arrow_caches[expanded], ctx);
}

static bool SDLCALL cell_touch_began(View *view, Touch *touch) {
	OutlineCell *cell = TO_VIEW(view, OutlineCell);
	const SDL_FPoint location = touch_get_location(touch, view);
	const SDL_FRect area = get_triangle(cell);
	if (!cell->expandable || !SDL_PointInRectFloat(&location, &area)) return false; // 由行选择
	cell->pressed = true;
	view_set_needs_display(view);
	return true;
}

static void SDLCALL cell_touch_cancelled(View *view, Touch *touch) {
	(void)touch;
	TO_VIEW(view, OutlineCell)->pressed = false;
	view_set_needs_display(view);
}

static void SDLCALL cell_touch_ended(View *view, Touch *touch) {
	OutlineCell *cell = TO_VIEW(view, OutlineCell);
	const SDL_FPoint location = touch_get_location(touch, view);
	const SDL_FRect area = get_triangle(cell);
	cell_touch_cancelled(view, touch);
	OutlineView *outline = cell->outline;
	const int row = outline_view_get_row(outline, cell->item);
	if (row >= 0 && SDL_PointInRectFloat(&location, &area)) toggle_by_user(outline, row, touch->modifiers & SDL_KMOD_ALT);
}

static void SDLCALL deinit_cell(View *view) {
	OutlineCell *cell = TO_VIEW(view, OutlineCell);
	for (int i = 0; i < 2; i++) control_clear_symbol(&cell->arrow_caches[i]);
}

static const ViewClass cell_class = {
	.fitting_size = fitting_size, .layout_subviews = layout_cell, .draw_content = draw_cell, .get_drawn_bounds = view_draws_nearby, .deinit = deinit_cell
};
static const ViewResponder cell_responder = {
	.touch_began = cell_touch_began, .touch_ended = cell_touch_ended, .touch_cancelled = cell_touch_cancelled, .accepts_first_mouse = view_always_accepts_first_mouse
};

// MARK: ---表格---
static int SDLCALL get_row_count(ColumnTableView *table) {
	OutlineView *outline = from_table(table);
	load(outline);
	return outline->item_count;
}

// 第 1 列的内容前面有三角和缩进。
static View *SDLCALL get_cell(ColumnTableView *table, int row, int column, View *reused) {
	OutlineView *outline = from_table(table);
	const OutlineRow *shown = &outline->items[row];
	if (!outline->view_for_cell) return NULL;
	if (column) return outline->view_for_cell(outline, shown->item, column, reused);
	OutlineCell *cell = reused ? TO_VIEW(reused, OutlineCell) : calloc(1, sizeof *cell);
	if (!cell) return NULL;
	View *base = &cell->base;
	if (!reused) {
		view_init(base);
		view_manage_allocation(base);
		base->view_class = &cell_class;
		base->responder = &cell_responder;
		base->sizing_rule_horizontal = base->sizing_rule_vertical = SIZING_RULE_GROW;
	}
	cell->outline = outline;
	cell->item = shown->item;
	cell->expandable = shown->expandable;
	cell->indent = (float)shown->level * INDENTATION;
	View *content = outline->view_for_cell(outline, shown->item, column, cell->content);
	if (content != cell->content) {
		if (cell->content) view_destroy(cell->content);
		cell->content = content;
		if (content) view_add_subview(base, content);
		view_release(content); // 由单元格持有
	}
	view_set_needs_layout(base);
	return base;
}

static void SDLCALL select_row(ColumnTableView *table, int row) {
	OutlineView *outline = from_table(table);
	void *item = outline_view_get_item(outline, row);
	if (outline->on_select && item) outline->on_select(outline, item);
}

static void SDLCALL double_click_row(ColumnTableView *table, int row) {
	OutlineView *outline = from_table(table);
	void *item = outline_view_get_item(outline, row);
	if (outline->on_double_click && item) outline->on_double_click(outline, item);
}

// 左方向键收起，已经收起时选择外层的项；右方向键展开。其他的由 TableView 处理。
static bool SDLCALL press_began(View *view, const KeyPress *press) {
	OutlineView *outline = from_table((ColumnTableView *)((char *)view - offsetof(ColumnTableView, rows)));
	TableView *rows = &outline->table.rows;
	const bool left = press->key == SDLK_LEFT, right = press->key == SDLK_RIGHT;
	const int row = rows->selected_row;
	if ((!left && !right) || press->modifiers & (SDL_KMOD_CTRL | SDL_KMOD_GUI | SDL_KMOD_SHIFT)) return outline->table.super_responder->press_began(view, press);
	if (row < 0 || row >= outline->item_count) return true;
	const OutlineRow shown = outline->items[row];
	const bool expanded = outline_view_is_expanded(outline, shown.item), all = press->modifiers & SDL_KMOD_ALT;
	if (shown.expandable && expanded != right) {
		toggle_by_user(outline, row, all);
		return true;
	}
	if (right) return true;
	void *parent = outline_view_get_parent(outline, shown.item);
	if (!parent) return true;
	const int target = outline_view_get_row(outline, parent);
	table_view_select(rows, target);
	table_view_reveal_row(rows, target);
	if (outline->on_select) outline->on_select(outline, parent);
	return true;
}

// MARK: ---查找---
void *outline_view_get_item(OutlineView *outline, int row) {
	load(outline);
	return row >= 0 && row < outline->item_count ? outline->items[row].item : NULL;
}

int outline_view_get_row(OutlineView *outline, const void *item) {
	load(outline);
	for (int i = 0; item && i < outline->item_count; i++) {
		if (outline->items[i].item == item) return i;
	}
	return -1;
}

int outline_view_get_level(OutlineView *outline, int row) {
	load(outline);
	return row >= 0 && row < outline->item_count ? outline->items[row].level : -1;
}

void *outline_view_get_parent(OutlineView *outline, const void *item) {
	const int row = outline_view_get_row(outline, item);
	for (int i = row - 1; i >= 0; i--) {
		if (outline->items[i].level < outline->items[row].level) return outline->items[i].item;
	}
	return NULL;
}

void *outline_view_get_selected_item(OutlineView *outline) {
	return outline_view_get_item(outline, outline->table.rows.selected_row);
}

bool outline_view_select_item(OutlineView *outline, const void *item) {
	const int row = outline_view_get_row(outline, item);
	return (row >= 0 || !item) && table_view_select(&outline->table.rows, row);
}

// MARK: ---重新读取---
void outline_view_reload(OutlineView *outline) {
	outline->loaded = false;
	table_view_reload(&outline->table.rows);
}

void outline_view_reload_item(OutlineView *outline, void *item) {
	const int row = outline_view_get_row(outline, item);
	if (item && row < 0) return;
	void *selected = outline_view_get_selected_item(outline);
	if (item) outline->items[row].expandable = is_expandable(outline, item);
	RowList list = {0};
	const bool shows_children = !item || (outline->items[row].expandable && outline_view_is_expanded(outline, item));
	if (shows_children) collect(outline, item, item ? outline->items[row].level + 1 : 0, &list);
	replace_rows(outline, row + 1, item ? count_inside(outline, row) : outline->item_count, &list);
	SDL_free(list.rows);
	if (item) table_view_reload_row(&outline->table.rows, row);
	if (selected && outline->table.rows.selected_row < 0) outline_view_select_item(outline, selected);
}

// MARK: ---LifeCycle---
static void SDLCALL deinit_view(View *view) {
	OutlineView *outline = TO_VIEW(view, OutlineView);
	outline->table.base.view_class->superclass->deinit(view);
	SDL_free(outline->items);
	SDL_free(outline->expanded);
	outline->items = NULL;
	outline->expanded = NULL;
	outline->item_count = outline->item_capacity = outline->expanded_count = outline->expanded_capacity = 0;
}

static void SDLCALL get_accessibility(const View *view, AccessibilityElement *element) {
	view->view_class->superclass->get_accessibility(view, element);
	element->role = ACCESSIBILITY_ROLE_OUTLINE;
}

static const ViewClass *get_class(const ViewClass *superclass) {
	static ViewClass view_class;
	if (!view_class.superclass) {
		view_class = view_class_inherit(superclass);
		view_class.deinit = deinit_view;
		view_class.get_accessibility = get_accessibility;
	}
	return &view_class;
}

void outline_view_init(OutlineView *outline) {
	SDL_zerop(outline);
	ColumnTableView *table = &outline->table;
	column_table_view_init(table);
	outline->base.view_class = get_class(outline->base.view_class);
	table->row_count = get_row_count;
	table->view_for_cell = get_cell;
	table->on_select = select_row;
	table->on_double_click = double_click_row;
	table->row_responder.press_began = press_began;
	column_table_view_set_shows_header(table, false);
	column_table_view_add_column(table, NULL, 120);
}

OutlineView *outline_view_create(void) {
	OutlineView *outline = calloc(1, sizeof *outline);
	if (!outline) return NULL;
	outline_view_init(outline);
	view_manage_allocation(&outline->base);
	return outline;
}
