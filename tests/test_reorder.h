#pragma once
#include "Controls/GridView.h"
#include "Controls/Reorder.h"
#include "Controls/TableView.h"
#include "test_dragging.h"

enum { REORDER_SIZE = 5 };

// 两个分区，每一项为 分区 × 10 + 编号。
typedef struct ReorderData {
	int items[2][REORDER_SIZE * 2], counts[2];
} ReorderData;

static void move_data(ReorderData *data, ReorderPath from, ReorderPath to) {
	int value = data->items[from.section][from.item], *source = data->items[from.section], *target = data->items[to.section];
	assert(from.item >= 0 && from.item < data->counts[from.section]);
	SDL_memmove(source + from.item, source + from.item + 1, (size_t)(--data->counts[from.section] - from.item) * sizeof *source);
	assert(to.item >= 0 && to.item <= data->counts[to.section]);
	SDL_memmove(target + to.item + 1, target + to.item, (size_t)(data->counts[to.section]++ - to.item) * sizeof *target);
	target[to.item] = value;
}

// 枚举拖动哪几项、放在哪里的全部情况，与直接取出再放入的结果比较。
static void test_reorder_paths(void) {
	int cases = 0;
	for (int mask = 1; mask < 1 << (REORDER_SIZE * 2); mask++) {
		ReorderPath paths[REORDER_SIZE * 2];
		ReorderData start = {.counts = {REORDER_SIZE, REORDER_SIZE}}, rest = {0};
		int count = 0, dragged[REORDER_SIZE * 2];
		for (int i = REORDER_SIZE * 2 - 1; i >= 0; i--) { // 倒着放入，由 reorder_create 排序
			if (mask >> i & 1) paths[count++] = (ReorderPath){i / REORDER_SIZE, i % REORDER_SIZE};
		}
		for (int i = 0, k = 0; i < REORDER_SIZE * 2; i++) {
			int section = i / REORDER_SIZE, value = section * 10 + i % REORDER_SIZE;
			start.items[section][i % REORDER_SIZE] = value;
			if (mask >> i & 1) dragged[k++] = value;
			else rest.items[section][rest.counts[section]++] = value;
		}
		Reorder *reorder = reorder_create(paths, count);
		assert(reorder);
		for (int section = 0; section < 2; section++) {
			for (int gap = 0; gap <= rest.counts[section]; gap++, cases++) {
				ReorderData expected = rest, moved = start;
				SDL_memmove(expected.items[section] + gap + count, expected.items[section] + gap, (size_t)(rest.counts[section] - gap) * sizeof(int));
				SDL_memcpy(expected.items[section] + gap, dragged, (size_t)count * sizeof(int));
				expected.counts[section] += count;
				reorder->gathered = true;
				reorder->gap = (ReorderPath){section, gap};
				for (int s = 0; s < 2; s++) {
					for (int i = 0; i < expected.counts[s]; i++) {
						ReorderPath shown = {s, i}, source = reorder_get_source(reorder, shown), back = reorder_get_shown(reorder, source);
						assert(start.items[source.section][source.item] == expected.items[s][i] && back.section == s && back.item == i);
						assert(reorder_is_gap(reorder, shown) == reorder_is_dragged(reorder, source));
					}
				}
				for (int i = 0; i < count; i++) {
					ReorderPath from, to;
					reorder_get_move(reorder, i, &from, &to);
					move_data(&moved, from, to);
				}
				assert(SDL_memcmp(moved.counts, expected.counts, sizeof moved.counts) == 0);
				for (int s = 0; s < 2; s++) assert(SDL_memcmp(moved.items[s], expected.items[s], (size_t)moved.counts[s] * sizeof(int)) == 0);
			}
		}
		SDL_free(reorder);
	}
	assert(cases > 6000);

	// 指针进入某一项，它让到另一边。大小不同时仍然在它上面，不会来回跳动。
	Reorder *reorder = reorder_create(&(ReorderPath){0, 1}, 1);
	reorder->gathered = true;
	reorder->gap = (ReorderPath){0, 1};
	ReorderPath gap = {0, 1};
	bool crossed = reorder_cross(reorder, (ReorderPath){0, 2}, &gap);
	assert(crossed && gap.item == 2);
	reorder->gap = gap;
	crossed = reorder_cross(reorder, (ReorderPath){0, 1}, &gap);
	assert(!crossed);
	crossed = reorder_cross(reorder, (ReorderPath){0, 2}, &gap); // 回到缺口中
	assert(!crossed);
	crossed = reorder_cross(reorder, (ReorderPath){0, 1}, &gap);
	assert(crossed && gap.item == 1);
	SDL_free(reorder);
	printf("PASS: %s\n", __func__);
}

typedef struct SortStage {
	TableView table;
	int values[64], count;
	int moves, from, to, selections;
	int ended, ended_rows[8], ended_count;
	DragOperation operation;
	float heights[64]; // 按数值
	char text[16];
	int drop_row, drops;
	TableDropOperation drop;
	char dropped[32];
} SortStage;

static SortStage *sort_stages[2];

static SortStage *get_sort_stage(const TableView *table) {
	return sort_stages[0] && &sort_stages[0]->table == table ? sort_stages[0] : sort_stages[1];
}

static int SDLCALL sort_count(TableView *table) {
	return get_sort_stage(table)->count;
}

static View *SDLCALL sort_cell(TableView *table, int row) {
	View *cell = table_view_dequeue(table, "cell");
	if (!cell) cell = view_create();
	int value = get_sort_stage(table)->values[row];
	cell->background = background_color((SDL_Color){(Uint8)value, 0, 0, 255});
	return cell;
}

static float SDLCALL sort_height(TableView *table, int row) {
	const SortStage *stage = get_sort_stage(table);
	return stage->heights[stage->values[row]];
}

static bool SDLCALL sort_header(TableView *table, int row) {
	return get_sort_stage(table)->values[row] >= 100; // 100 以上为标题
}

static void SDLCALL sort_move(TableView *table, int from, int to) {
	SortStage *stage = get_sort_stage(table);
	int value = stage->values[from];
	SDL_memmove(stage->values + from, stage->values + from + 1, (size_t)(stage->count - from - 1) * sizeof(int));
	SDL_memmove(stage->values + to + 1, stage->values + to, (size_t)(stage->count - to - 1) * sizeof(int));
	stage->values[to] = value;
	stage->from = from;
	stage->to = to;
	stage->moves++;
}

static void SDLCALL sort_select(TableView *table, int row) {
	(void)row;
	get_sort_stage(table)->selections++;
}

static const TableDragging sorting = {.move_row = sort_move};

static void sort_stage_init(SortStage *stage, int count, const TableDragging *dragging) {
	*stage = (SortStage){.count = count, .drop_row = -1};
	for (int i = 0; i < count; i++) stage->values[i] = i;
	table_view_init(&stage->table);
	View *base = &stage->table.base;
	base->sizing_rule_horizontal = base->sizing_rule_vertical = SIZING_RULE_FIXED;
	base->width = 200;
	base->height = 100;
	stage->table.row_height = 20;
	stage->table.row_count = sort_count;
	stage->table.cell_for_row = sort_cell;
	stage->table.on_select = sort_select;
	stage->table.dragging = dragging;
	stage->table.scroll.shows_bars = false;
	SDL_zero(sort_stages);
	sort_stages[0] = stage;
	view_layout(base);
	Renderer r = {0};
	view_prepare_draw(base, &r);
	renderer_deinit(&r);
}

// 从上到下看得见的行，拖动的行为 "_"，如 "1 _ 2 3"。
static const char *get_shown_order(const TableView *table) {
	static char text[256];
	text[0] = 0;
	float offset = scroll_view_get_offset(&table->scroll).y;
	for (int y = 0; y < (int)table->base.height;) {
		const View *found = NULL;
		for (const View *cell = table->base.first_child; cell && !found; cell = cell->next_sibling) {
			float top = cell->y - offset;
			if (cell->width > 0 && (float)y + 0.5f >= top && (float)y + 0.5f < top + cell->height && !cell->omitted) found = cell;
		}
		if (*text) SDL_strlcat(text, " ", sizeof text);
		if (found) SDL_snprintf(text + SDL_strlen(text), sizeof text - SDL_strlen(text), "%d", found->background.color.r);
		else SDL_strlcat(text, "_", sizeof text);
		y = found ? (int)(found->y - offset + found->height) : y + 20;
	}
	return text;
}

static bool order_is(const SortStage *stage, const char *expected) {
	const char *shown = get_shown_order(&stage->table);
	if (SDL_strcmp(shown, expected) == 0) return true;
	printf("显示 %s，应为 %s\n", shown, expected);
	return false;
}

static bool values_are(const SortStage *stage, const int *expected, int count) {
	return stage->count >= count && SDL_memcmp(stage->values, expected, (size_t)count * sizeof *expected) == 0;
}

// 等预览图滑到位置。
static void finish_drag(View *root) {
	Uint64 next;
	view_update(root, SDL_NS_PER_SECOND, &next);
	view_update(root, SDL_NS_PER_SECOND + SDL_MS_TO_NS(200), &next);
}

static void test_table_sort(void) {
	SortStage stage;
	sort_stage_init(&stage, 30, &sorting);
	TableView *table = &stage.table;
	View *root = &table->base;

	// 插入线与滚动条画在同一个方法中，滚动条仍然显示。
	Renderer bars = {0};
	view_prepare_draw(root, &bars);
	Uint32 views = bars.view_count;
	table->scroll.shows_bars = true;
	table->scroll.bar_alpha = 1;
	view_prepare_draw(root, &bars);
	assert(bars.view_count > views);
	table->scroll.shows_bars = false;
	renderer_deinit(&bars);

	// 能拖动的行松开后才选中。
	send_mouse(root, SDL_EVENT_MOUSE_BUTTON_DOWN, 50, 30);
	assert(table->selected_row == -1);
	send_mouse(root, SDL_EVENT_MOUSE_BUTTON_UP, 50, 32);
	assert(table->selected_row == 1 && stage.selections == 1);

	// 拖动第 0 行，指针进入某一行后它就让开。
	send_mouse(root, SDL_EVENT_MOUSE_BUTTON_DOWN, 50, 10);
	send_mouse(root, SDL_EVENT_MOUSE_MOTION, 53, 10);
	assert(order_is(&stage, "0 1 2 3 4"));
	send_mouse(root, SDL_EVENT_MOUSE_MOTION, 56, 10);
	assert(order_is(&stage, "_ 1 2 3 4") && view_is_dragging());
	send_mouse(root, SDL_EVENT_MOUSE_MOTION, 56, 21);
	assert(order_is(&stage, "1 _ 2 3 4") && table->selected_row == 0); // 选择跟随原来的行
	send_mouse(root, SDL_EVENT_MOUSE_MOTION, 56, 75);
	assert(order_is(&stage, "1 2 3 _ 4") && stage.moves == 0);
	send_mouse(root, SDL_EVENT_MOUSE_MOTION, 56, 45);
	assert(order_is(&stage, "1 2 _ 3 4"));
	send_mouse(root, SDL_EVENT_MOUSE_BUTTON_UP, 56, 45);
	assert(stage.moves == 1 && stage.from == 0 && stage.to == 2 && values_are(&stage, (int[]){1, 2, 0, 3, 4}, 5));
	assert(order_is(&stage, "1 2 _ 3 4")); // 预览图还在滑动
	finish_drag(root);
	assert(order_is(&stage, "1 2 0 3 4") && table->selected_row == 0 && stage.selections == 1);

	// 取消后恢复，不修改数据。
	send_mouse(root, SDL_EVENT_MOUSE_BUTTON_DOWN, 50, 90);
	send_mouse(root, SDL_EVENT_MOUSE_MOTION, 56, 5);
	assert(order_is(&stage, "_ 1 2 0 3"));
	send_key(root, SDLK_ESCAPE, 0, false);
	assert(order_is(&stage, "1 2 0 3 _"));
	finish_drag(root);
	assert(order_is(&stage, "1 2 0 3 4") && stage.moves == 1);
	send_mouse(root, SDL_EVENT_MOUSE_BUTTON_UP, 56, 5);

	// 放回原处时不需要通知。
	send_mouse(root, SDL_EVENT_MOUSE_BUTTON_DOWN, 50, 30);
	send_mouse(root, SDL_EVENT_MOUSE_MOTION, 56, 35);
	send_mouse(root, SDL_EVENT_MOUSE_BUTTON_UP, 56, 35);
	finish_drag(root);
	assert(order_is(&stage, "1 2 0 3 4") && stage.moves == 1);

	// 停在边缘时滚动，新出现的行内容正确。
	send_mouse(root, SDL_EVENT_MOUSE_BUTTON_DOWN, 50, 10);
	send_mouse(root, SDL_EVENT_MOUSE_MOTION, 56, 95);
	Renderer r = {0};
	Uint64 next;
	for (int i = 0; i < 100; i++) {
		view_update(root, SDL_NS_PER_SECOND * 5 + SDL_MS_TO_NS((Uint64)i * 10), &next);
		view_prepare_draw(root, &r);
	}
	int first = (int)(scroll_view_get_offset(&table->scroll).y / 20);
	assert(first > 5);
	send_mouse(root, SDL_EVENT_MOUSE_MOTION, 56, 50); // 离开边缘
	scroll_view_scroll_to(&table->scroll, 0, (float)first * 20);
	view_update(root, SDL_NS_PER_SECOND * 7, &next);
	view_prepare_draw(root, &r);
	char expected[64];
	SDL_snprintf(expected, sizeof expected, "%d %d _ %d %d", first + 1, first + 2, first + 3, first + 4); // 前面少了一行
	assert(order_is(&stage, expected));
	send_mouse(root, SDL_EVENT_MOUSE_BUTTON_UP, 56, 50);
	assert(stage.moves == 2 && stage.from == 0 && stage.to == first + 2 && stage.values[first + 2] == 1);
	finish_drag(root);
	SDL_snprintf(expected, sizeof expected, "%d %d 1 %d %d", first + 1, first + 2, first + 3, first + 4);
	assert(order_is(&stage, expected));
	view_destroy(root);
	renderer_deinit(&r);
	printf("PASS: %s\n", __func__);
}

static int SDLCALL keep_above_five(TableView *table, int row, int proposed) {
	(void)table;
	(void)row;
	return SDL_max(proposed, 2);
}

static bool SDLCALL keep_odd(TableView *table, int row) {
	return get_sort_stage(table)->values[row] % 2 == 0;
}

// 高度不同、标题、几行一起拖动。
static void test_table_sort_rows(void) {
	SortStage stage;
	sort_stage_init(&stage, 30, &sorting);
	TableView *table = &stage.table;
	View *root = &table->base;
	table->allows_multiple_selection = true;
	table_view_set_selected(table, 0, true);
	table_view_set_selected(table, 2, true);
	table_view_set_selected(table, 4, true);
	// 拖动没有选中的一行时只拖它自己，不改变选择。
	send_mouse(root, SDL_EVENT_MOUSE_BUTTON_DOWN, 50, 30);
	send_mouse(root, SDL_EVENT_MOUSE_MOTION, 56, 30);
	assert(order_is(&stage, "0 _ 2 3 4") && table_view_get_selected_count(table) == 3);
	send_key(root, SDLK_ESCAPE, 0, false);
	finish_drag(root);
	send_mouse(root, SDL_EVENT_MOUSE_BUTTON_UP, 56, 30);

	// 拖动选中的一行时，几行一起，连在按下的位置。
	send_mouse(root, SDL_EVENT_MOUSE_BUTTON_DOWN, 50, 50);
	send_mouse(root, SDL_EVENT_MOUSE_MOTION, 56, 50);
	assert(order_is(&stage, "1 _ _ _ 3"));
	send_mouse(root, SDL_EVENT_MOUSE_MOTION, 56, 85); // 按住的是中间的一行，与缺口的中间对齐
	assert(order_is(&stage, "1 3 5 _ _"));
	// 拖到外面时恢复原来的顺序，回来时又连在一起。
	View *extra = view_create();
	send_mouse(root, SDL_EVENT_MOUSE_MOTION, 56, 150);
	assert(order_is(&stage, "_ 1 _ 3 _"));
	send_mouse(root, SDL_EVENT_MOUSE_MOTION, 56, 25);
	assert(order_is(&stage, "_ _ _ 1 3"));
	send_mouse(root, SDL_EVENT_MOUSE_MOTION, 56, 75);
	send_mouse(root, SDL_EVENT_MOUSE_BUTTON_UP, 56, 75);
	assert(values_are(&stage, (int[]){1, 3, 0, 2, 4, 5}, 6) && table_view_is_selected(table, 2) && table_view_is_selected(table, 4) && !table_view_is_selected(table, 1));
	finish_drag(root);
	assert(order_is(&stage, "1 3 0 2 4") && table_view_get_selected_count(table) == 3);
	view_destroy(extra);
	view_destroy(root);

	// 高度不同：越过之后指针可能仍然在同一行上，不会来回跳动。
	sort_stage_init(&stage, 4, &sorting);
	for (int i = 0; i < 4; i++) stage.heights[i] = i == 1 ? 60 : 20;
	table->height_for_row = sort_height;
	table_view_reload(table);
	view_layout(root);
	Renderer r = {0};
	view_prepare_draw(root, &r);
	assert(order_is(&stage, "0 1 2"));
	send_mouse(root, SDL_EVENT_MOUSE_BUTTON_DOWN, 50, 10);
	for (int i = 0; i < 5; i++) {
		send_mouse(root, SDL_EVENT_MOUSE_MOTION, 56, 30 + (float)i);
		assert(order_is(&stage, "1 _ 2")); // 第 1 行现在为 0–60
	}
	send_mouse(root, SDL_EVENT_MOUSE_MOTION, 56, 70);
	send_mouse(root, SDL_EVENT_MOUSE_MOTION, 56, 50);
	assert(order_is(&stage, "_ 1 2"));
	send_mouse(root, SDL_EVENT_MOUSE_MOTION, 56, 95);
	send_mouse(root, SDL_EVENT_MOUSE_BUTTON_UP, 56, 95);
	finish_drag(root);
	assert(order_is(&stage, "1 2 0") && stage.moves == 1);
	view_destroy(root);

	// 标题不能拖动，也不能放到第一个标题的前面。
	sort_stage_init(&stage, 8, &sorting);
	SDL_memcpy(stage.values, (int[]){100, 1, 2, 101, 4, 5, 6, 7}, 8 * sizeof(int));
	table->is_header = sort_header;
	table_view_reload(table);
	view_layout(root);
	view_prepare_draw(root, &r);
	send_mouse(root, SDL_EVENT_MOUSE_BUTTON_DOWN, 50, 10);
	send_mouse(root, SDL_EVENT_MOUSE_MOTION, 56, 50);
	assert(!view_is_dragging());
	send_mouse(root, SDL_EVENT_MOUSE_BUTTON_UP, 56, 50);
	send_mouse(root, SDL_EVENT_MOUSE_BUTTON_DOWN, 50, 50);
	send_mouse(root, SDL_EVENT_MOUSE_MOTION, 56, 5);
	assert(order_is(&stage, "100 _ 1 101 4"));
	send_mouse(root, SDL_EVENT_MOUSE_MOTION, 56, 75); // 移到另一组
	assert(order_is(&stage, "100 1 101 _ 4"));
	send_mouse(root, SDL_EVENT_MOUSE_BUTTON_UP, 56, 75);
	finish_drag(root);
	assert(values_are(&stage, (int[]){100, 1, 101, 2, 4}, 5) && table->headers[1] == 2);
	view_destroy(root);

	// 限制能拖动的行和能放的位置。
	static const TableDragging limited = {.move_row = sort_move, .can_move_row = keep_odd, .target_row = keep_above_five};
	sort_stage_init(&stage, 30, &limited);
	send_mouse(root, SDL_EVENT_MOUSE_BUTTON_DOWN, 50, 30);
	assert(table->selected_row == 1); // 不能拖动的行按下时就选中
	send_mouse(root, SDL_EVENT_MOUSE_BUTTON_UP, 50, 30);
	send_mouse(root, SDL_EVENT_MOUSE_BUTTON_DOWN, 50, 90);
	send_mouse(root, SDL_EVENT_MOUSE_MOTION, 56, 5);
	assert(order_is(&stage, "0 1 _ 2 3"));

	// 途中数据改变时重新读取，不再拖动。
	stage.count = 29;
	table_view_remove_rows(table, 29, 1);
	view_layout(root);
	view_prepare_draw(root, &r);
	assert(order_is(&stage, "0 1 2 3 4"));
	send_mouse(root, SDL_EVENT_MOUSE_BUTTON_UP, 56, 5);
	finish_drag(root);
	assert(!stage.moves && order_is(&stage, "0 1 2 3 4"));
	view_destroy(root);
	renderer_deinit(&r);
	printf("PASS: %s\n", __func__);
}

static bool SDLCALL sort_item(TableView *table, int row, DraggingItem *item) {
	SortStage *stage = get_sort_stage(table);
	if (stage->values[row] == 3) return false;
	SDL_snprintf(stage->text, sizeof stage->text, "第 %d 项", stage->values[row]);
	item->text = stage->text;
	return true;
}

static void SDLCALL sort_ended(TableView *table, const int *rows, int count, DragOperation operation) {
	SortStage *stage = get_sort_stage(table);
	stage->ended++;
	stage->operation = operation;
	stage->ended_count = count;
	for (int i = 0; i < SDL_min(count, 8); i++) stage->ended_rows[i] = rows[i];
	for (int i = count - 1; operation == DRAG_OPERATION_MOVE && i >= 0; i--) {
		SDL_memmove(stage->values + rows[i], stage->values + rows[i] + 1, (size_t)(--stage->count - rows[i]) * sizeof(int));
		table_view_remove_rows(table, rows[i], 1);
	}
}

static DragOperation SDLCALL sort_validate(TableView *table, const DraggingInfo *info, int *row, TableDropOperation *drop_operation) {
	SortStage *stage = get_sort_stage(table);
	stage->drop_row = *row;
	stage->drop = *drop_operation;
	if (*row == 4) *drop_operation = TABLE_DROP_ABOVE;
	return info->source ? DRAG_OPERATION_MOVE : DRAG_OPERATION_COPY;
}

static bool SDLCALL sort_accept(TableView *table, const DraggingInfo *info, int row, TableDropOperation drop_operation) {
	SortStage *stage = get_sort_stage(table);
	stage->drops += info->item_count;
	stage->drop_row = row;
	stage->drop = drop_operation;
	SDL_strlcpy(stage->dropped, info->items[0].text, sizeof stage->dropped);
	return true;
}

// 拖到另一个列表，以及接收其他应用的内容。
static void test_table_drop(void) {
	static const TableDragging gives = {.move_row = sort_move, .item_for_row = sort_item, .within_application = DRAG_OPERATION_MOVE, .ended = sort_ended};
	static const TableDragging takes = {.types = DRAG_TYPE_TEXT, .validate_drop = sort_validate, .accept_drop = sort_accept};
	SortStage left, right;
	sort_stage_init(&left, 10, &gives);
	sort_stage_init(&right, 10, &takes);
	sort_stages[1] = &left;
	View root;
	init_colored_box(&root, 400, 100);
	root.axis = AXIS_HORIZONTAL;
	view_add_subview(&root, &left.table.base);
	view_add_subview(&root, &right.table.base);
	view_layout(&root);
	Renderer r = {0};
	view_prepare_draw(&root, &r);

	// 离两行之间不到四分之一时插入。
	const struct { float y; int row; TableDropOperation drop; } known[] = {
		{20, 1, TABLE_DROP_ABOVE}, {24, 1, TABLE_DROP_ABOVE}, {25, 1, TABLE_DROP_ON}, {35, 1, TABLE_DROP_ON}, {36, 2, TABLE_DROP_ABOVE}, {2, 0, TABLE_DROP_ABOVE}
	};
	for (size_t i = 0; i < SDL_arraysize(known); i++) {
		send_drop(&root, SDL_EVENT_DROP_POSITION, 300, known[i].y, NULL);
		assert(right.drop_row == known[i].row && right.drop == known[i].drop);
	}
	view_prepare_draw(&root, &r);
	const ViewInstance *line = NULL; // 插入的线
	for (Uint32 i = 0; i < r.view_count; i++) {
		if (r.views[i].rect[3] == 2) line = &r.views[i];
	}
	assert(line && line->rect[0] == 200 && line->rect[1] == -1 && line->rect[2] == 200);
	send_drop(&root, SDL_EVENT_DROP_POSITION, 300, 90, NULL); // 由 validate_drop 改为插入
	send_drop(&root, SDL_EVENT_DROP_TEXT, 300, 90, "外面的文字");
	send_drop(&root, SDL_EVENT_DROP_COMPLETE, 300, 90, NULL);
	assert(right.drops == 1 && right.drop_row == 4 && right.drop == TABLE_DROP_ABOVE && SDL_strcmp(right.dropped, "外面的文字") == 0);
	view_prepare_draw(&root, &r);
	for (Uint32 i = 0; i < r.view_count; i++) assert(r.views[i].rect[3] != 2);
	send_drop(&root, SDL_EVENT_DROP_POSITION, 100, 30, NULL); // 左边的不接收
	assert(right.drop_row == 4);
	send_drop(&root, SDL_EVENT_DROP_COMPLETE, 100, 30, NULL);

	// 从左边拖到右边，移走两行。在左边时仍然可以排序。
	left.table.allows_multiple_selection = true;
	table_view_set_selected(&left.table, 1, true);
	table_view_set_selected(&left.table, 2, true);
	send_mouse(&root, SDL_EVENT_MOUSE_BUTTON_DOWN, 50, 30);
	send_mouse(&root, SDL_EVENT_MOUSE_MOTION, 60, 70);
	assert(order_is(&left, "0 3 4 _ _"));
	send_mouse(&root, SDL_EVENT_MOUSE_MOTION, 300, 50);
	assert(order_is(&left, "0 _ _ 3 4") && right.drop_row == 2 && right.drop == TABLE_DROP_ON);
	send_mouse(&root, SDL_EVENT_MOUSE_BUTTON_UP, 300, 50);
	assert(right.drops == 3 && SDL_strcmp(right.dropped, "第 1 项") == 0);
	assert(left.ended == 1 && left.operation == DRAG_OPERATION_MOVE && left.ended_count == 2 && left.ended_rows[0] == 1 && left.ended_rows[1] == 2 && !left.moves);
	view_prepare_draw(&root, &r);
	assert(order_is(&left, "0 3 4 5 6"));

	// 没有内容可以拖出的行仍然可以排序。
	send_mouse(&root, SDL_EVENT_MOUSE_BUTTON_DOWN, 50, 30);
	send_mouse(&root, SDL_EVENT_MOUSE_MOTION, 60, 70);
	assert(order_is(&left, "0 4 5 _ 6"));
	send_mouse(&root, SDL_EVENT_MOUSE_BUTTON_UP, 60, 70);
	finish_drag(&root);
	assert(order_is(&left, "0 4 5 3 6") && left.moves == 1 && left.ended == 1);
	view_destroy(&root);
	renderer_deinit(&r);
	printf("PASS: %s\n", __func__);
}

typedef struct SortGrid {
	GridView grid;
	int values[2][32], counts[2];
	int moves;
	GridPath from, to;
	float widths[256]; // 按数值，由内容决定宽度时使用
} SortGrid;

static SortGrid *sort_grid;

static int SDLCALL grid_sections(GridView *grid) {
	(void)grid;
	return 2;
}

static int SDLCALL grid_items(GridView *grid, int section) {
	(void)grid;
	return sort_grid->counts[section];
}

static View *SDLCALL sort_grid_cell(GridView *grid, GridPath path) {
	View *cell = grid_view_dequeue(grid, "cell");
	if (!cell) cell = view_create();
	int value = sort_grid->values[path.section][path.item];
	cell->background = background_color((SDL_Color){(Uint8)value, 0, 0, 255});
	if (sort_grid->widths[value] > 0) {
		cell->sizing_rule_horizontal = cell->sizing_rule_vertical = SIZING_RULE_FIXED;
		cell->width = sort_grid->widths[value];
		cell->height = 20;
	}
	return cell;
}

static void SDLCALL sort_grid_move(GridView *grid, GridPath from, GridPath to) {
	(void)grid;
	int *source = sort_grid->values[from.section], *target = sort_grid->values[to.section], value = source[from.item];
	SDL_memmove(source + from.item, source + from.item + 1, (size_t)(--sort_grid->counts[from.section] - from.item) * sizeof(int));
	SDL_memmove(target + to.item + 1, target + to.item, (size_t)(sort_grid->counts[to.section]++ - to.item) * sizeof(int));
	target[to.item] = value;
	sort_grid->from = from;
	sort_grid->to = to;
	sort_grid->moves++;
}

static const GridDragging grid_sorting = {.move_item = sort_grid_move};

static void sort_grid_init(SortGrid *stage, const GridSection *layout, int first, int second) {
	*stage = (SortGrid){.counts = {first, second}};
	sort_grid = stage;
	for (int i = 0; i < first; i++) stage->values[0][i] = i;
	for (int i = 0; i < second; i++) stage->values[1][i] = 100 + i;
	grid_view_init(&stage->grid);
	View *base = &stage->grid.base;
	base->sizing_rule_horizontal = base->sizing_rule_vertical = SIZING_RULE_FIXED;
	base->width = 300;
	base->height = 300;
	stage->grid.layout = layout;
	stage->grid.section_count = grid_sections;
	stage->grid.item_count = grid_items;
	stage->grid.cell_for_item = sort_grid_cell;
	stage->grid.dragging = &grid_sorting;
	stage->grid.scroll.shows_bars = false;
	view_layout(base);
	Renderer r = {0};
	view_prepare_draw(base, &r);
	renderer_deinit(&r);
}

// 从左到右、从上到下看得见的项，拖动的项为 "_"，分区之间用 "|"。
static bool grid_is(SortGrid *stage, const char *expected) {
	char text[256] = "";
	GridView *grid = &stage->grid;
	for (int section = 0; section < 2; section++) {
		if (section) SDL_strlcat(text, " |", sizeof text);
		int count = 0;
		for (int best = 0; best >= 0;) { // 按位置排序
			static const View *used[64];
			const View *found = NULL;
			best = -1;
			for (int value = 0; value < 200; value++) {
				int item = -1;
				for (int i = 0; i < 2 * 32 && item < 0; i++) {
					if (i % 32 < stage->counts[i / 32] && stage->values[i / 32][i % 32] == value) item = i;
				}
				const View *cell = item >= 0 ? grid_view_get_cell(grid, GRID_PATH(item / 32, item % 32)) : NULL;
				if (!cell) continue;
				bool seen = false;
				for (int i = 0; i < count; i++) seen |= used[i] == cell;
				SDL_FRect frame = grid_view_get_item_frame(grid, GRID_PATH(item / 32, item % 32));
				bool second = frame.y >= grid->base.y + 150; // 两个分区各占一半
				if (seen || second != section || (found && (found->y < cell->y || (found->y == cell->y && found->x < cell->x)))) continue;
				found = cell;
				best = value;
			}
			if (best < 0 || count >= 64) break;
			used[count++] = found;
			SDL_strlcat(text, *text ? " " : "", sizeof text);
			if (found->omitted) SDL_strlcat(text, "_", sizeof text);
			else SDL_snprintf(text + SDL_strlen(text), sizeof text - SDL_strlen(text), "%d", best);
		}
	}
	if (SDL_strcmp(text, expected) == 0) return true;
	printf("显示 %s，应为 %s\n", text, expected);
	return false;
}

static void test_grid_sort(void) {
	// 每行 3 个，每个 100 × 50。
	static const GridItem item = {.width = GRID_FRACTIONAL_WIDTH(1 / 3.0f), .height = GRID_FRACTIONAL_HEIGHT(1)};
	static const GridGroup row = {.width = GRID_FRACTIONAL_WIDTH(1), .height = GRID_ABSOLUTE(50), .axis = AXIS_HORIZONTAL, .subitems = {&item}};
	static const GridSection columns = {.group = &row};
	SortGrid stage;
	sort_grid_init(&stage, &columns, 9, 6);
	GridView *grid = &stage.grid;
	View *root = &grid->base;
	assert(grid_is(&stage, "0 1 2 3 4 5 6 7 8 | 100 101 102 103 104 105"));

	send_mouse(root, SDL_EVENT_MOUSE_BUTTON_DOWN, 150, 25);
	assert(grid->selected_path.section < 0);
	send_mouse(root, SDL_EVENT_MOUSE_BUTTON_UP, 150, 25);
	assert(grid->selected_path.item == 1);

	// 在分区中移动。
	send_mouse(root, SDL_EVENT_MOUSE_BUTTON_DOWN, 150, 25);
	send_mouse(root, SDL_EVENT_MOUSE_MOTION, 160, 25);
	assert(grid_is(&stage, "0 _ 2 3 4 5 6 7 8 | 100 101 102 103 104 105"));
	send_mouse(root, SDL_EVENT_MOUSE_MOTION, 150, 75);
	assert(grid_is(&stage, "0 2 3 4 _ 5 6 7 8 | 100 101 102 103 104 105") && grid->selected_path.item == 4);
	send_mouse(root, SDL_EVENT_MOUSE_MOTION, 50, 25);
	assert(grid_is(&stage, "_ 0 2 3 4 5 6 7 8 | 100 101 102 103 104 105"));
	// 移到另一个分区，前面的分区少了一项，后面的跟着移动。
	send_mouse(root, SDL_EVENT_MOUSE_MOTION, 150, 175);
	assert(grid_is(&stage, "0 2 3 4 5 6 7 8 | 100 _ 101 102 103 104 105") && !stage.moves);
	send_mouse(root, SDL_EVENT_MOUSE_BUTTON_UP, 150, 175);
	assert(stage.moves == 1 && stage.from.section == 0 && stage.from.item == 1 && stage.to.section == 1 && stage.to.item == 1);
	assert(stage.counts[0] == 8 && stage.counts[1] == 7 && stage.values[1][1] == 1 && stage.values[0][1] == 2);
	finish_drag(root);
	assert(grid_is(&stage, "0 2 3 4 5 6 7 8 | 100 1 101 102 103 104 105") && grid_view_is_selected(grid, GRID_PATH(1, 1)));

	// 取消后恢复。
	send_mouse(root, SDL_EVENT_MOUSE_BUTTON_DOWN, 150, 175);
	send_mouse(root, SDL_EVENT_MOUSE_MOTION, 50, 25);
	assert(grid_is(&stage, "_ 0 2 3 4 5 6 7 8 | 100 101 102 103 104 105"));
	send_key(root, SDLK_ESCAPE, 0, false);
	finish_drag(root);
	assert(grid_is(&stage, "0 2 3 4 5 6 7 8 | 100 1 101 102 103 104 105") && stage.moves == 1);
	send_mouse(root, SDL_EVENT_MOUSE_BUTTON_UP, 50, 25);

	// 分区的空白处为最后，几项一起移动，来自两个分区。
	grid->allows_multiple_selection = true;
	grid_view_select(grid, GRID_PATH(0, 0));
	grid_view_set_selected(grid, GRID_PATH(0, 2), true);
	grid_view_set_selected(grid, GRID_PATH(1, 0), true);
	send_mouse(root, SDL_EVENT_MOUSE_BUTTON_DOWN, 50, 25);
	send_mouse(root, SDL_EVENT_MOUSE_MOTION, 60, 25);
	assert(grid_is(&stage, "_ _ _ 2 4 5 6 7 8 | 1 101 102 103 104 105"));
	send_mouse(root, SDL_EVENT_MOUSE_MOTION, 250, 285);
	send_mouse(root, SDL_EVENT_MOUSE_BUTTON_UP, 250, 285);
	finish_drag(root);
	assert(stage.counts[0] == 6 && stage.counts[1] == 9);
	const int expected[] = {1, 101, 102, 103, 104, 105, 0, 3, 100};
	for (int i = 0; i < 9; i++) assert(stage.values[1][i] == expected[i]);
	assert(grid_view_get_selected_count(grid) == 3 && grid_view_is_selected(grid, GRID_PATH(1, 8)));
	view_destroy(root);

	// 数据已经移动后通知，与拖动的结果相同。
	sort_grid_init(&stage, &columns, 9, 6);
	sort_grid_move(grid, GRID_PATH(0, 0), GRID_PATH(1, 6));
	grid_view_move_item(grid, GRID_PATH(0, 0), GRID_PATH(1, 6));
	assert(grid->loaded && grid_is(&stage, "1 2 3 4 5 6 7 8 | 100 101 102 103 104 105 0"));
	view_destroy(root);
	printf("PASS: %s\n", __func__);
}

// 宽度由内容决定，以及横向滚动的分区。
static void test_grid_sort_sizes(void) {
	static const GridItem tag = {.width = GRID_ESTIMATED(50), .height = GRID_ABSOLUTE(20)};
	static const GridGroup tags = {.width = GRID_FRACTIONAL_WIDTH(1), .height = GRID_ABSOLUTE(150), .axis = AXIS_HORIZONTAL, .subitems = {&tag}};
	static const GridSection flow = {.group = &tags};
	SortGrid stage;
	sort_grid_init(&stage, &flow, 5, 0);
	GridView *grid = &stage.grid;
	View *root = &grid->base;
	const float widths[] = {40, 200, 40, 60, 80};
	for (int i = 0; i < 5; i++) stage.widths[i] = widths[i];
	grid_view_reload(grid);
	view_layout(root);
	Renderer r = {0};
	view_prepare_draw(root, &r);
	SDL_FRect wide = grid_view_get_item_frame(grid, GRID_PATH(0, 1));
	assert(wide.x == 40 && wide.w == 200);
	// 宽的一项让开后仍然在指针下面，不会来回跳动。
	send_mouse(root, SDL_EVENT_MOUSE_BUTTON_DOWN, 20, 10);
	for (int i = 0; i < 5; i++) {
		send_mouse(root, SDL_EVENT_MOUSE_MOTION, 60 + (float)i, 10);
		wide = grid_view_get_item_frame(grid, GRID_PATH(0, 1));
		assert(wide.x == 0 && wide.w == 200 && grid_view_get_item_frame(grid, GRID_PATH(0, 0)).x == 200);
	}
	send_mouse(root, SDL_EVENT_MOUSE_BUTTON_UP, 65, 10);
	finish_drag(root);
	assert(stage.values[0][0] == 1 && stage.values[0][1] == 0 && grid_view_get_item_frame(grid, GRID_PATH(0, 1)).w == 40);
	view_destroy(root);

	static const GridItem photo = {.width = GRID_FRACTIONAL_WIDTH(1), .height = GRID_FRACTIONAL_HEIGHT(1)};
	static const GridGroup cards = {.width = GRID_ABSOLUTE(100), .height = GRID_ABSOLUTE(150), .axis = AXIS_HORIZONTAL, .subitems = {&photo}};
	static const GridSection shelf = {.group = &cards, .orthogonal_scrolling = GRID_ORTHOGONAL_CONTINUOUS};
	sort_grid_init(&stage, &shelf, 10, 4);
	scroll_view_scroll_to(grid_view_get_scroll_view(grid, 0), 200, 0);
	view_prepare_draw(root, &r);
	send_mouse(root, SDL_EVENT_MOUSE_BUTTON_DOWN, 50, 50); // 第 2 项
	send_mouse(root, SDL_EVENT_MOUSE_MOTION, 250, 50);
	assert(grid_view_get_item_frame(grid, GRID_PATH(0, 2)).x == 400 && grid_view_get_item_frame(grid, GRID_PATH(0, 4)).x == 300);
	send_mouse(root, SDL_EVENT_MOUSE_MOTION, 150, 200); // 移到下面的分区
	assert(grid_view_get_item_frame(grid, GRID_PATH(0, 2)).y == 150);
	send_mouse(root, SDL_EVENT_MOUSE_BUTTON_UP, 150, 200);
	finish_drag(root);
	assert(stage.moves == 1 && stage.to.section == 1 && stage.to.item == 1 && stage.values[1][1] == 2 && stage.counts[0] == 9);
	view_prepare_draw(root, &r);
	const View *moved = grid_view_get_cell(grid, GRID_PATH(1, 1));
	assert(moved && !moved->omitted && moved->parent == &grid_view_get_scroll_view(grid, 1)->base);
	view_destroy(root);
	renderer_deinit(&r);
	printf("PASS: %s\n", __func__);
}
