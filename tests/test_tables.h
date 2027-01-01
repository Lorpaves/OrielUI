#pragma once
#include "Controls/ColumnTableView.h"
#include "Controls/OutlineView.h"
#include "test_colors.h"

static struct { int cells, sorts, selects, doubles, changes, column, row; bool ascending; } table_calls;

static int SDLCALL count_rows(ColumnTableView *table) {
	(void)table;
	return 100000;
}

static View *SDLCALL make_table_cell(ColumnTableView *table, int row, int column, View *reused) {
	(void)table;
	char text[32];
	if (!reused) table_calls.cells++;
	SDL_snprintf(text, sizeof text, "%d-%d", row, column);
	return column_table_view_text_cell(reused, text);
}

static void SDLCALL note_sort(ColumnTableView *table, int column, bool ascending) {
	assert(table->sorted_column == column);
	table_calls.sorts++;
	table_calls.column = column;
	table_calls.ascending = ascending;
}

static void SDLCALL note_table_select(ColumnTableView *table, int row) {
	(void)table;
	table_calls.selects++;
	table_calls.row = row;
}

static void SDLCALL note_double(ColumnTableView *table, int row) {
	(void)table;
	table_calls.doubles++;
	table_calls.row = row;
}

static void SDLCALL note_columns(ColumnTableView *table) {
	(void)table;
	table_calls.changes++;
}

static bool refresh_table(View *root, Renderer *r) {
	view_layout(root);
	return view_prepare_draw(root, r);
}

static ColumnTableView *add_column_table(View *root) {
	ColumnTableView *table = column_table_view_create();
	assert(column_table_view_add_column(table, "Name", 120) == 0 && column_table_view_add_column(table, "Date", 100) == 1 && column_table_view_add_column(table, "Size", 60) == 2);
	table->row_count = count_rows;
	table->view_for_cell = make_table_cell;
	table->on_sort = note_sort;
	table->on_select = note_table_select;
	table->on_double_click = note_double;
	table->on_columns_change = note_columns;
	table->rows.scroll.bar_style = SCROLL_BAR_OVERLAY; // 不受系统设置影响
	view_add_subview(root, &table->base);
	view_release(&table->base);
	SDL_zero(table_calls);
	return table;
}

// 数值为 NSTableView 的 frameOfCellAtColumn:row: 和 headerRectOfColumn:。
static void test_column_table_layout(void) {
	Renderer *r = create_offscreen();
	if (!r) {
		printf("SKIP: %s，没有可用的显卡\n", __func__);
		return;
	}
	View root;
	init_box(&root, 400, 220);
	ColumnTableView *table = add_column_table(&root);
	bool ok = refresh_table(&root, r);
	const View *rows = &table->rows.base, *first = column_table_view_get_cell(table, 0, 0), *second = column_table_view_get_cell(table, 1, 1), *last = column_table_view_get_cell(table, 1, 2);
	assert(ok && first && second && last && table->header.height == 28 && rows->y == 28);
	assert(first->x == 16 && first->parent->y == 28 + 5 && first->parent->height == 24 && second->x == 16 + 120 + 17 && second->parent->y == 28 + 5 + 24);
	assert(last->x == 153 + 100 + 17 && table->columns[2].shown_width == 400 - 270 - 16 && !column_table_view_get_cell(table, 50, 0)); // 最后一列填满
	assert(table_calls.cells < 60); // 只创建看得见的行
	column_table_view_set_style(table, COLUMN_TABLE_STYLE_FULL_WIDTH);
	ok = refresh_table(&root, r);
	first = column_table_view_get_cell(table, 0, 0);
	assert(ok && first->x == 6 && first->parent->y == 28);
	column_table_view_set_style(table, COLUMN_TABLE_STYLE_INSET);

	// 靠右的列，隐藏的列。
	column_table_view_get_column(table, 2)->alignment = 1;
	column_table_view_set_hidden(table, 1, true);
	ok = refresh_table(&root, r);
	last = column_table_view_get_cell(table, 0, 2);
	assert(ok && table->columns[2].x == 153 && is_close(last->x + last->width, 384, 0.01f) && column_table_view_get_cell(table, 0, 1)->hidden);
	column_table_view_set_hidden(table, 1, false);

	// 放不下时横向滚动，标题跟着移动，上下移动选择时不改变横向的位置。
	column_table_view_set_width(table, 0, 400);
	ok = refresh_table(&root, r);
	assert(ok && table->rows.content_width == 16 + 400 + 17 + 100 + 17 + 60 + 16 && table->columns[2].shown_width == 60);
	scroll_view_scroll_to(&table->rows.scroll, 100, 0);
	ok = refresh_table(&root, r);
	assert(ok && table->header.bounds_origin.x == 100);
	table_view_scroll_to_row(&table->rows, 5000);
	ok = refresh_table(&root, r);
	assert(ok && scroll_view_get_offset(&table->rows.scroll).x == 100 && column_table_view_get_cell(table, 5001, 0));
	view_destroy(&root);
	destroy_offscreen(r);
	printf("PASS: %s\n", __func__);
}

// 每一行的列都与标题对齐，行的宽度盖得住全部内容。
static void check_rows(const ColumnTableView *table, int first) {
	const TableColumn *last = &table->columns[2];
	const View *rows = &table->rows.base;
	int found = 0;
	for (int row = first; row < first + 30; row++) {
		const View *cell = column_table_view_get_cell(table, row, 2);
		if (!cell || !cell->parent) continue;
		found++;
		assert(is_close(cell->x + cell->width, rows->x + last->x + last->shown_width, 0.01f));
		assert(cell->parent->width >= last->x + last->shown_width + 16 - 0.01f);
	}
	assert(found >= 5);
}

// 始终显示滚动条时，滚动条出现之后列变窄，已经显示的行也要重新排列。
static void test_column_table_bars(void) {
	Renderer *r = create_offscreen();
	if (!r) {
		printf("SKIP: %s，没有可用的显卡\n", __func__);
		return;
	}
	View root;
	init_box(&root, 400, 220);
	ColumnTableView *table = add_column_table(&root);
	table->rows.scroll.bar_style = SCROLL_BAR_LEGACY;
	column_table_view_get_column(table, 2)->alignment = 1;
	bool ok = refresh_table(&root, r);
	const float lane = view_get_content_insets(&table->rows.base).right;
	assert(ok && lane > 10 && table->rows.content_width == 0 && is_close(table->columns[2].x + table->columns[2].shown_width, 400 - lane - 16, 0.01f));
	check_rows(table, 0);
	const View *title = table->header.last_child;
	assert(is_close(title->x + title->width, table->columns[2].x + table->columns[2].shown_width + 8.5f, 0.01f));
	table_view_scroll_to_row(&table->rows, 12); // 一部分行是新的
	ok = refresh_table(&root, r);
	assert(ok);
	check_rows(table, 3);

	// 只比看得见的地方宽一点，少于滚动条的宽度。
	column_table_view_set_width(table, 0, 120 + 400 - (16 + 120 + 17 + 100 + 17 + 60 + 16) - 4);
	ok = refresh_table(&root, r);
	assert(ok && table->rows.content_width == 396 && table->columns[2].shown_width == 60);
	check_rows(table, 3);
	root.width = 500; // 窗口变宽
	view_set_needs_layout(&root);
	ok = refresh_table(&root, r);
	assert(ok && table->rows.content_width == 0);
	check_rows(table, 3);
	view_destroy(&root);
	destroy_offscreen(r);
	printf("PASS: %s\n", __func__);
}

static void test_column_table_header(void) {
	Renderer *r = create_offscreen();
	if (!r) {
		printf("SKIP: %s，没有可用的显卡\n", __func__);
		return;
	}
	View root;
	init_box(&root, 400, 220);
	ColumnTableView *table = add_column_table(&root);
	bool ok = refresh_table(&root, r);
	assert(ok);
	// 点标题排序，再点反过来。滑到另一个上松开不算。
	click_toggle(&root, 50, 14);
	assert(table_calls.sorts == 1 && table_calls.column == 0 && table_calls.ascending && table->sorted_column == 0);
	click_toggle(&root, 50, 14);
	assert(table_calls.sorts == 2 && !table_calls.ascending);
	click_toggle(&root, 200, 14);
	assert(table_calls.sorts == 3 && table_calls.column == 1 && table_calls.ascending);
	column_table_view_get_column(table, 1)->sortable = false;
	click_toggle(&root, 200, 14);
	assert(table_calls.sorts == 3);

	// 分隔线在两列之间，即 16 + 120 + 8.5。到最小宽度后停住。
	const ViewResponder *responder = table->header.responder;
	assert(responder->cursor_for_location(&table->header, (SDL_FPoint){146, 14}) == SDL_SYSTEM_CURSOR_EW_RESIZE && responder->cursor_for_location(&table->header, (SDL_FPoint){130, 14}) == SDL_SYSTEM_CURSOR_DEFAULT);
	send_mouse(&root, SDL_EVENT_MOUSE_BUTTON_DOWN, 144.5f, 14);
	drag_mouse(&root, 164.5f, 14);
	assert(table->columns[0].width == 140 && table->columns[1].x == 173 && table_calls.changes == 0);
	drag_mouse(&root, 2, 14);
	send_mouse(&root, SDL_EVENT_MOUSE_BUTTON_UP, 2, 14);
	assert(table->columns[0].width == 10 && table_calls.changes == 1 && table_calls.sorts == 3);
	column_table_view_set_width(table, 0, 120);
	ok = refresh_table(&root, r);
	column_table_view_size_to_fit(table, 0);
	assert(ok && table->columns[0].width > 20 && table->columns[0].width < 120);
	column_table_view_set_width(table, 0, 120);
	view_layout(&root);

	// 拖动标题改变顺序，编号不变。
	send_mouse(&root, SDL_EVENT_MOUSE_BUTTON_DOWN, 50, 14);
	drag_mouse(&root, 53, 14);
	assert(!table->drag.moved);
	drag_mouse(&root, 140, 14);
	assert(table->drag.moved && column_table_view_get_position(table, 0) == 1 && column_table_view_get_position(table, 1) == 0);
	drag_mouse(&root, 60, 14);
	assert(column_table_view_get_position(table, 0) == 0); // 又移回来
	drag_mouse(&root, 140, 14);
	send_mouse(&root, SDL_EVENT_MOUSE_BUTTON_UP, 140, 14);
	ok = refresh_table(&root, r);
	assert(ok && table_calls.changes == 2 && table_calls.sorts == 3 && table->drag.column == -1);
	assert(table->columns[1].x == 16 && table->columns[0].x == 16 + 100 + 17 && column_table_view_get_cell(table, 0, 0)->x == table->columns[0].x);
	column_table_view_move_column(table, 2, 0);
	assert(table->order[0] == 2 && table->order[1] == 1 && table->order[2] == 0);

	// 选择和双击。
	click_toggle(&root, 200, 28 + 5 + 24 * 2 + 5);
	assert(table->rows.selected_row == 2 && table_calls.selects == 1 && table_calls.row == 2 && table_calls.doubles == 0);
	Touch touch = {.view = &table->rows.base, .location = {200, 28 + 5 + 24 * 3 + 5}, .tap_count = 2, .button = SDL_BUTTON_LEFT};
	table->rows.base.responder->touch_began(&table->rows.base, &touch);
	table->rows.base.responder->touch_ended(&table->rows.base, &touch);
	assert(table_calls.doubles == 1 && table_calls.row == 3 && table->rows.selected_row == 3);
	send_key(&root, SDLK_DOWN, 0, false);
	assert(table->rows.selected_row == 4);
	assert(column_table_view_set_title(table, 1, "Modified") && SDL_strcmp(table->columns[1].title, "Modified") == 0);
	view_destroy(&root);
	destroy_offscreen(r);
	printf("PASS: %s\n", __func__);
}

// 编号为几位数字，如 12 的子项为 121 和 122，三位的没有子项。
static int SDLCALL count_children(OutlineView *outline, void *item) {
	(void)outline;
	const intptr_t key = (intptr_t)item;
	return !item ? 3 : key < 100 ? 2 : 0;
}

static void *SDLCALL get_child(OutlineView *outline, void *item, int index) {
	(void)outline;
	return (void *)((intptr_t)item * 10 + index + 1);
}

static View *SDLCALL make_outline_cell(OutlineView *outline, void *item, int column, View *reused) {
	(void)outline, (void)column;
	char text[32];
	SDL_snprintf(text, sizeof text, "%d", (int)(intptr_t)item);
	return column_table_view_text_cell(reused, text);
}

static struct { int expands, selects; intptr_t item; bool expanded; } outline_calls;

static void SDLCALL note_expand(OutlineView *outline, void *item, bool expanded) {
	assert(outline_view_is_expanded(outline, item) == expanded);
	outline_calls.expands++;
	outline_calls.item = (intptr_t)item;
	outline_calls.expanded = expanded;
}

static void SDLCALL note_outline_select(OutlineView *outline, void *item) {
	(void)outline;
	outline_calls.selects++;
	outline_calls.item = (intptr_t)item;
}

static bool outline_is(OutlineView *outline, const char *expected, int selected) {
	char text[256] = "";
	for (int i = 0; outline_view_get_item(outline, i); i++) SDL_snprintf(text + SDL_strlen(text), sizeof text - SDL_strlen(text), i ? " %d" : "%d", (int)(intptr_t)outline_view_get_item(outline, i));
	if (SDL_strcmp(text, expected) == 0 && outline->table.rows.selected_row == selected) return true;
	fprintf(stderr, "列表为 %s 选中 %d，应为 %s 选中 %d\n", text, outline->table.rows.selected_row, expected, selected);
	return false;
}

#define ITEM(key) ((void *)(intptr_t)(key))

// 期望的结果由 NSOutlineView 得到。
static void test_outline_view(void) {
	Renderer *r = create_offscreen();
	if (!r) {
		printf("SKIP: %s，没有可用的显卡\n", __func__);
		return;
	}
	View root;
	init_box(&root, 300, 600);
	OutlineView *outline = outline_view_create();
	outline->child_count = count_children;
	outline->child_at = get_child;
	outline->view_for_cell = make_outline_cell;
	outline->on_expand = note_expand;
	outline->on_select = note_outline_select;
	view_add_subview(&root, &outline->base);
	view_release(&outline->base);
	SDL_zero(outline_calls);
	assert(outline_is(outline, "1 2 3", -1) && outline->table.header.hidden);
	outline_view_expand_item(outline, ITEM(1), true);
	outline_view_expand_item(outline, ITEM(2), false);
	assert(outline_is(outline, "1 11 111 112 12 121 122 2 21 22 3", -1) && outline_calls.expands == 0);
	bool ok = refresh_table(&root, r);
	const View *cell = column_table_view_get_cell(&outline->table, 0, 0), *inner = column_table_view_get_cell(&outline->table, 2, 0);
	assert(ok && cell->first_child->x == 25 && inner->first_child->x == 51 && inner->first_child->x - cell->first_child->x == 26); // 每级缩进 13
	assert(outline_view_get_level(outline, 2) == 2 && outline_view_get_parent(outline, ITEM(111)) == ITEM(11) && !outline_view_get_parent(outline, ITEM(2)));

	// 里面有选中的项时收起，变成没有选中。再展开时里面仍然是原来的样子。
	outline_view_select_item(outline, ITEM(111));
	outline_view_collapse_item(outline, ITEM(1), false);
	assert(outline_is(outline, "1 2 21 22 3", -1));
	outline_view_expand_item(outline, ITEM(1), false);
	assert(outline_is(outline, "1 11 111 112 12 121 122 2 21 22 3", -1));
	// 方向键：左边收起，已经收起时选择外层的项；右边展开。
	view_become_first_responder(&outline->table.rows.base);
	outline_view_select_item(outline, ITEM(1));
	const struct { SDL_Keycode key; SDL_Keymod mod; const char *shown; int selected; } keys[] = {
		{SDLK_LEFT, 0, "1 2 21 22 3", 0}, {SDLK_LEFT, 0, "1 2 21 22 3", 0}, {SDLK_RIGHT, 0, "1 11 111 112 12 121 122 2 21 22 3", 0}, {SDLK_RIGHT, 0, "1 11 111 112 12 121 122 2 21 22 3", 0},
		{SDLK_DOWN, 0, "1 11 111 112 12 121 122 2 21 22 3", 1}, {SDLK_DOWN, 0, "1 11 111 112 12 121 122 2 21 22 3", 2}, {SDLK_RIGHT, 0, "1 11 111 112 12 121 122 2 21 22 3", 2},
		{SDLK_LEFT, 0, "1 11 111 112 12 121 122 2 21 22 3", 1}, {SDLK_UP, 0, "1 11 111 112 12 121 122 2 21 22 3", 0}, {SDLK_LEFT, SDL_KMOD_LALT, "1 2 21 22 3", 0}, {SDLK_RIGHT, 0, "1 11 12 2 21 22 3", 0},
		{SDLK_LEFT, 0, "1 2 21 22 3", 0}, {SDLK_RIGHT, SDL_KMOD_LALT, "1 11 111 112 12 121 122 2 21 22 3", 0}
	};
	for (size_t i = 0; i < SDL_arraysize(keys); i++) {
		send_key(&root, keys[i].key, keys[i].mod, false);
		ok = refresh_table(&root, r);
		assert(ok && outline_is(outline, keys[i].shown, keys[i].selected));
	}
	assert(outline_calls.expands == 6);

	// 点三角只展开和收起，不改变选择；点文字时选择。
	outline->table.rows.base.leaves_below = true;
	cell = column_table_view_get_cell(&outline->table, outline_view_get_row(outline, ITEM(2)), 0);
	const float y = cell->y + 12;
	click_toggle(&root, 18, y);
	ok = refresh_table(&root, r);
	assert(ok && outline_is(outline, "1 11 111 112 12 121 122 2 3", 0) && outline_calls.item == 2 && !outline_calls.expanded);
	outline_calls.selects = 0;
	click_toggle(&root, 60, y);
	assert(outline_view_get_selected_item(outline) == ITEM(2) && outline_calls.selects == 1 && outline_calls.item == 2);
	view_destroy(&root);
	destroy_offscreen(r);
	printf("PASS: %s\n", __func__);
}

// 随机展开和收起，每次都与重新读取的结果相同。
static void test_outline_random(void) {
	OutlineView *outline = outline_view_create(), *fresh = outline_view_create();
	OutlineView *both[] = {outline, fresh};
	for (int i = 0; i < 2; i++) {
		both[i]->child_count = count_children;
		both[i]->child_at = get_child;
		both[i]->view_for_cell = make_outline_cell;
	}
	Uint64 state = 7;
	outline_view_get_item(outline, 0);
	for (int step = 0; step < 3000; step++) {
		const int length = SDL_rand_r(&state, 3);
		intptr_t key = SDL_rand_r(&state, 3) + 1;
		for (int i = 0; i < length; i++) key = key * 10 + SDL_rand_r(&state, 2) + 1;
		void *item = SDL_rand_r(&state, 40) ? ITEM(key) : NULL;
		const bool expands = SDL_rand_r(&state, 2), all = SDL_rand_r(&state, 4) == 0;
		for (int i = 0; i < 2; i++) (expands ? outline_view_expand_item : outline_view_collapse_item)(both[i], item, all);
		outline_view_reload(fresh);
		if (SDL_rand_r(&state, 10) == 0) outline_view_reload_item(outline, item);
		int count = 0;
		while (outline_view_get_item(fresh, count)) count++;
		assert(outline->item_count == count && outline->expanded_count == fresh->expanded_count);
		for (int i = 0; i < count; i++) assert(outline_view_get_item(outline, i) == outline_view_get_item(fresh, i) && outline_view_get_level(outline, i) == outline_view_get_level(fresh, i));
	}
	view_release(&outline->base);
	view_release(&fresh->base);
	printf("PASS: %s\n", __func__);
}
#undef ITEM
