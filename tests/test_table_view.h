#pragma once
#include "Controls/Button.h"
#include "Graphics/Renderer.h"
#include "Controls/TableView.h"
#include "Controls/TextField.h"
#include <assert.h>
#include <stdio.h>

typedef struct TableStage {
	TableView table;
	int count;
	int created, requested; // 创建过的行，以及 cell_for_row 调用的次数
	const float *heights;
	int selected, select_count;
	Renderer renderer;
} TableStage;

static int SDLCALL stage_row_count(TableView *table) {
	return ((TableStage *)table->userdata)->count;
}

static float SDLCALL stage_row_height(TableView *table, int row) {
	return ((TableStage *)table->userdata)->heights[row];
}

static void set_row_color(View *view, int row) {
	view->background = background_color((SDL_Color){(Uint8)(row >> 16), (Uint8)(row >> 8), (Uint8)row, 255});
}

static int get_drawn_row(const Renderer *r, Uint32 index) {
	const float *color = r->views[index].color;
	return (int)SDL_lroundf(color[0] * 255) << 16 | (int)SDL_lroundf(color[1] * 255) << 8 | (int)SDL_lroundf(color[2] * 255);
}

static View *SDLCALL stage_cell(TableView *table, int row) {
	TableStage *stage = table->userdata;
	stage->requested++;
	View *cell = table_view_dequeue(table, "cell");
	if (!cell) {
		cell = view_create();
		stage->created++;
	}
	set_row_color(cell, row);
	return cell;
}

static void SDLCALL stage_select(TableView *table, int row) {
	TableStage *stage = table->userdata;
	stage->selected = row;
	stage->select_count++;
}

static void table_stage_init(TableStage *stage, int count) {
	*stage = (TableStage){.count = count, .selected = -1};
	table_view_init(&stage->table);
	View *base = &stage->table.base;
	base->sizing_rule_horizontal = base->sizing_rule_vertical = SIZING_RULE_FIXED;
	base->width = 200;
	base->height = 100;
	stage->table.row_height = 20;
	stage->table.userdata = stage;
	stage->table.row_count = stage_row_count;
	stage->table.cell_for_row = stage_cell;
	stage->table.on_select = stage_select;
	stage->table.selected_color.a = 0; // 只比较行
	stage->table.scroll.shows_bars = false;
	view_layout(base);
}

static void table_stage_draw(TableStage *stage) {
	bool ok = view_prepare_draw(&stage->table.base, &stage->renderer);
	assert(ok);
}

static void table_stage_destroy(TableStage *stage) {
	view_destroy(&stage->table.base);
	renderer_deinit(&stage->renderer);
}

// 用很小的滚轮事件慢慢滚动。
static void move_axis_by(ScrollView *scroll, float delta) {
	static double time = 1000;
	time += 0.001;
	scroll->tracking = false;
	ScrollGesture gesture = {.phase = SCROLL_PHASE_WHEEL, .x = scroll->base.x + 10, .y = scroll->base.y + 10, .dy = delta, .time = time};
	view_send_scroll(&scroll->base, &gesture);
}

static void test_table_reuse(void) {
	TableStage stage;
	table_stage_init(&stage, 100000);
	TableView *table = &stage.table;
	const Renderer *r = &stage.renderer;
	assert(table->scroll.y.content == 2000000 && !stage.created);
	table_stage_draw(&stage);
	assert(r->view_count == 5 && get_drawn_row(r, 0) == 0 && get_drawn_row(r, 4) == 4 && r->views[4].rect[1] == 80 && r->views[4].rect[2] == 200);
	assert(stage.created == 7); // 多准备一行，恰好对齐时再多一行
	int created = stage.created;

	// 没有滚动时不再询问内容，也不需要重新布局。
	int requested = stage.requested;
	table_stage_draw(&stage);
	assert(stage.requested == requested && !view_layout_if_needed(&table->base));

	// 滚动时重复使用，只询问新露出的行。
	for (int i = 1; i <= 2000; i++) {
		scroll_view_scroll_to(&table->scroll, 0, (float)i * 7);
		table_stage_draw(&stage);
		int first = i * 7 / 20;
		assert(get_drawn_row(r, 0) == first && r->views[0].rect[1] == (float)(first * 20 - i * 7));
		for (Uint32 k = 1; k < r->view_count; k++) assert(get_drawn_row(r, k) == first + (int)k);
	}
	assert(stage.created <= created + 1 && stage.requested <= 700 + 2 * created);
	assert(!view_layout_if_needed(&table->base));

	// 跳到末尾，最后几行的位置仍然准确。慢慢滚动时，很小的移动也不会丢失。
	table_view_scroll_to_row(table, 99999);
	table_stage_draw(&stage);
	assert(r->view_count == 5 && get_drawn_row(r, 4) == 99999 && r->views[4].rect[1] == 80);
	double position = table->scroll.y.position;
	for (int i = 0; i < 1000; i++) move_axis_by(&table->scroll, -0.01f);
	assert(SDL_fabs(table->scroll.y.position - (position - 10)) < 0.01);

	// 当前的行可以查到，滚出去的查不到。
	View *cell = table_view_get_cell(table, 99998);
	assert(cell && table_view_get_row(table, cell) == 99998 && !table_view_get_cell(table, 5));
	assert(table_view_get_row(table, &table->base) == -1);
	table_stage_destroy(&stage);
	printf("PASS: %s\n", __func__);
}

// 与创建了全部行的 ScrollView 滚动到相同的位置，画面完全相同。
static void test_table_matches_scroll_view(void) {
	enum { COUNT = 300 };
	static float heights[COUNT];
	static View rows[COUNT];
	Uint64 seed = 7;
	for (int round = 0; round < 6; round++) {
		TableStage stage;
		table_stage_init(&stage, COUNT);
		TableView *table = &stage.table;
		ScrollView scroll;
		scroll_view_init(&scroll);
		scroll.shows_bars = false;
		for (int i = 0; i < COUNT; i++) heights[i] = round ? (float)(1 + SDL_rand_r(&seed, 120)) / 2 : 20;
		stage.heights = heights;
		if (round) table->height_for_row = stage_row_height;
		View *views[2] = {&table->base, &scroll.base};
		for (int i = 0; i < 2; i++) {
			views[i]->sizing_rule_horizontal = views[i]->sizing_rule_vertical = SIZING_RULE_FIXED;
			views[i]->width = 200;
			views[i]->height = 130;
			views[i]->spacing = (float)(round % 3) * 4;
			views[i]->padding = (EdgeInset){(float)round * 3, (float)round * 5, 10, 6};
		}
		for (int i = 0; i < COUNT; i++) {
			view_init(&rows[i]);
			rows[i].sizing_rule_horizontal = SIZING_RULE_GROW;
			rows[i].sizing_rule_vertical = SIZING_RULE_FIXED;
			rows[i].height = heights[i];
			set_row_color(&rows[i], i);
			view_add_subview(&scroll.base, &rows[i]);
		}
		table_view_reload(table);
		view_layout(&table->base);
		view_layout(&scroll.base);
		assert(SDL_fabs(table->scroll.y.content - scroll.y.content) < 0.01);
		Renderer other = {0};
		for (int step = 0; step < 300; step++) {
			float y = step < 5 ? (float)step * 3 : (float)SDL_rand_r(&seed, (int)scroll.y.content * 2) / 2;
			scroll_view_scroll_to(&table->scroll, 0, y);
			scroll_view_scroll_to(&scroll, 0, y);
			table_stage_draw(&stage);
			bool ok = view_prepare_draw(&scroll.base, &other);
			assert(ok && stage.renderer.view_count == other.view_count);
			for (Uint32 i = 0; i < other.view_count; i++) {
				assert(get_drawn_row(&stage.renderer, i) == get_drawn_row(&other, i));
				for (int k = 0; k < 4; k++) assert(is_close(stage.renderer.views[i].rect[k], other.views[i].rect[k], 1e-3f));
			}
		}
		assert(stage.created < 130);
		renderer_deinit(&other);
		view_destroy(&scroll.base);
		table_stage_destroy(&stage);
	}
	printf("PASS: %s\n", __func__);
}

static void test_table_reload(void) {
	TableStage stage;
	table_stage_init(&stage, 50);
	TableView *table = &stage.table;
	const Renderer *r = &stage.renderer;
	table_view_select(table, 45);
	table_view_scroll_to_row(table, 40);
	table_stage_draw(&stage);
	int created = stage.created;
	assert(get_drawn_row(r, 0) == 40);
	// 行数变少后停在新的末尾，选中的行已经不存在。
	stage.count = 10;
	table_view_reload(table);
	table_stage_draw(&stage);
	assert(r->view_count == 5 && get_drawn_row(r, 4) == 9 && table->selected_row == -1 && stage.created == created);
	// 只更新一行。
	int requested = stage.requested;
	table_view_reload_row(table, 7);
	table_view_reload_row(table, 0); // 不在屏幕上
	table_stage_draw(&stage);
	assert(stage.requested == requested + 1 && r->view_count == 5 && get_drawn_row(r, 2) == 7);
	stage.count = 0;
	table_view_reload(table);
	table_stage_draw(&stage);
	assert(!r->view_count && table->scroll.y.content == 0);
	stage.count = 3;
	table_view_reload(table);
	table_stage_draw(&stage);
	assert(r->view_count == 3 && stage.created == created);

	// 改变大小后，行的宽度跟随，多出来的部分补齐。
	stage.count = 100;
	table_view_reload(table);
	view_layout_if_needed(&table->base);
	table->base.width = 300;
	table->base.height = 200;
	bool changed = view_layout_if_needed(&table->base);
	table_stage_draw(&stage);
	assert(changed && r->view_count == 10 && r->views[0].rect[2] == 300 && r->views[9].rect[2] == 300);
	assert(!view_find_stale_layout(&table->base));
	table_stage_destroy(&stage);
	printf("PASS: %s\n", __func__);
}

// 有文字时不能在没有 GPU 的情况下绘制，只准备看得见的行。
static void prepare_only(View *view) {
	view->view_class->prepare_draw(view);
}

static Button *stage_button;
static int button_row;

static void SDLCALL record_button_row(Button *button, void *context) {
	button_row = table_view_get_row(&((TableStage *)context)->table, &button->base);
}

static View *SDLCALL button_cell(TableView *table, int row) {
	View *cell = table_view_dequeue(table, "button");
	if (!cell) {
		cell = view_create();
		Button *button = button_create("删除");
		button_set_action(button, record_button_row, table->userdata, NULL);
		view_add_subview(cell, &button->base);
		view_release(&button->base);
	}
	if (row == 2) stage_button = TO_VIEW(cell->first_child, Button);
	return cell;
}

static bool press_key(View *root, SDL_Keycode key) {
	SDL_Event event = {.key = {.type = SDL_EVENT_KEY_DOWN, .key = key, .down = true}};
	return view_handle_event(root, &event);
}

static void test_table_select(void) {
	TableStage stage;
	table_stage_init(&stage, 100);
	TableView *table = &stage.table;
	View *root = &table->base;
	root->spacing = 4;
	root->padding.top = 6;
	table_view_reload(table);
	view_layout(root);
	table_stage_draw(&stage);
	// 第 2 行从 6 + 24 × 2 = 54 开始。行之间的空白不能选择。
	assert(send_mouse(root, SDL_EVENT_MOUSE_BUTTON_DOWN, 100, 55) && table->selected_row == 2 && stage.selected == 2);
	send_mouse(root, SDL_EVENT_MOUSE_BUTTON_UP, 100, 55);
	send_mouse(root, SDL_EVENT_MOUSE_BUTTON_DOWN, 100, 76);
	assert(table->selected_row == 2 && stage.select_count == 1);
	scroll_view_scroll_to(&table->scroll, 0, 240);
	table_stage_draw(&stage);
	send_mouse(root, SDL_EVENT_MOUSE_BUTTON_DOWN, 100, 7);
	assert(table->selected_row == 10 && stage.select_count == 2);

	// 点击后可以用方向键移动，并滚动到能看见的地方。
	press_key(root, SDLK_UP);
	assert(table->selected_row == 9 && stage.selected == 9);
	press_key(root, SDLK_HOME);
	press_key(root, SDLK_UP);
	assert(table->selected_row == 0 && stage.select_count == 4);
	press_key(root, SDLK_END);
	assert(table->selected_row == 99 && table->scroll.y.animating && table->scroll.y.target == table->scroll.y.content - 100);
	press_key(root, SDLK_PAGEUP);
	assert(table->selected_row == 96);
	assert(table_view_select(table, -1) && !table_view_select(table, 1000) && stage.select_count == 6);
	// 选中的颜色画在行的下面。
	table->selected_color = (SDL_Color){0, 0, 255, 255};
	scroll_view_scroll_to(&table->scroll, 0, 0);
	table_view_select(table, 1);
	table_stage_draw(&stage);
	assert(get_drawn_row(&stage.renderer, 0) == 255 && stage.renderer.views[0].rect[1] == 30 && stage.renderer.views[0].rect[3] == 20);
	table->allows_selection = false;
	send_mouse(root, SDL_EVENT_MOUSE_BUTTON_DOWN, 100, 60);
	assert(table->selected_row == 1);
	table_stage_destroy(&stage);

	// 点击行里的按钮，不会选择这一行。
	table_stage_init(&stage, 100);
	stage.table.cell_for_row = button_cell;
	stage.table.row_height = 30;
	table_view_reload(&stage.table);
	view_layout(root);
	prepare_only(root);
	button_row = -1;
	SDL_FPoint point = {stage_button->base.x + 5, stage_button->base.y + 5};
	send_mouse(root, SDL_EVENT_MOUSE_BUTTON_DOWN, point.x, point.y);
	send_mouse(root, SDL_EVENT_MOUSE_BUTTON_UP, point.x, point.y);
	assert(button_row == 2 && stage.table.selected_row == -1);
	table_stage_destroy(&stage);
	printf("PASS: %s\n", __func__);
}

static View *SDLCALL field_cell(TableView *table, int row) {
	(void)row;
	View *cell = table_view_dequeue(table, "field");
	if (!cell) {
		cell = view_create();
		TextField *field = text_field_create("");
		view_add_subview(cell, &field->base);
		view_release(&field->base);
	}
	return cell;
}

static View *SDLCALL single_use_cell(TableView *table, int row) {
	TableStage *stage = table->userdata;
	stage->created++;
	View *cell = view_create();
	set_row_color(cell, row);
	return cell;
}

static void test_table_focus(void) {
	TableStage stage;
	table_stage_init(&stage, 1000);
	TableView *table = &stage.table;
	table->cell_for_row = field_cell;
	table->base.focus_rule = FOCUS_NONE;
	// 正在输入的行滚出去后保留，不会变成另一行。
	prepare_only(&table->base);
	View *cell = table_view_get_cell(table, 1), *field = cell->first_child;
	view_become_first_responder(field);
	for (int i = 0; i < 50; i++) {
		scroll_view_scroll_to(&table->scroll, 0, (float)i * 100);
		prepare_only(&table->base);
		assert(table_view_get_cell(table, 1) == cell && field->is_first_responder);
	}
	assert(table->base.first_child == cell); // 顺序与行相同
	// 取消焦点后可以重复使用。Tab 键按行的顺序切换。
	view_end_editing(&table->base);
	prepare_only(&table->base);
	assert(!table_view_get_cell(table, 1));
	view_become_first_responder(table_view_get_cell(table, 246)->first_child);
	view_focus_next(&table->base, false);
	assert(table_view_get_cell(table, 247)->first_child->is_first_responder);
	table_view_reload(table);
	assert(!view_get_first_responder(&table->base) && !field->is_first_responder);
	table_stage_destroy(&stage);

	// 没有使用 table_view_dequeue 时，滚出去的行直接销毁。
	table_stage_init(&stage, 1000);
	stage.table.cell_for_row = single_use_cell;
	for (int i = 0; i < 100; i++) {
		scroll_view_scroll_to(&stage.table.scroll, 0, (float)i * 200);
		table_stage_draw(&stage);
		assert(stage.renderer.view_count == 5 && get_drawn_row(&stage.renderer, 0) == i * 10);
		int count = 0;
		for (View *child = stage.table.base.first_child; child; child = child->next_sibling) count++;
		assert(count <= 8);
	}
	table_stage_destroy(&stage);
	printf("PASS: %s\n", __func__);
}

// 在动画中滚动时，重复使用的行不会从原来的位置飞过来，也不会淡入。
static void test_table_animation(void) {
	TableStage stage;
	table_stage_init(&stage, 1000);
	stage.table.base.animation = ANIMATION_LINEAR(1);
	table_stage_draw(&stage);
	for (int i = 1; i < 30; i++) {
		scroll_view_scroll_to(&stage.table.scroll, 0, (float)i * 90);
		table_stage_draw(&stage);
		const Renderer *r = &stage.renderer;
		assert(r->views[0].rect[1] == (float)(i * 90 / 20 * 20 - i * 90) && r->views[0].opacity == 1 && get_drawn_row(r, 0) == i * 90 / 20);
	}
	table_stage_destroy(&stage);
	printf("PASS: %s\n", __func__);
}

// MARK: ---自动行高---
// 高度由宽度和内容决定，相当于会换行的文字。
static Size SDLCALL wrap_area(View *view, float width, float height) {
	(void)height;
	float area = 2000 + (float)(view->background.color.b * 37 % 100) * 80;
	if (width == FLT_MAX) return (Size){.width = 400};
	return (Size){width, SDL_ceilf(area / SDL_max(1, width))};
}

static float SDLCALL no_min_width(View *view) {
	(void)view;
	return 0;
}

static const ViewClass wrapping_class = {.fitting_size = wrap_area, .get_min_width = no_min_width};

static View *SDLCALL wrapping_cell(TableView *table, int row) {
	View *cell = stage_cell(table, row);
	cell->view_class = &wrapping_class;
	return cell;
}

// 某一行显示在哪里，没有显示时返回 false。
static bool find_drawn_row(const Renderer *r, int row, float rect[4]) {
	for (Uint32 i = 0; i < r->view_count; i++) {
		if (get_drawn_row(r, i) != row) continue;
		SDL_memcpy(rect, r->views[i].rect, 4 * sizeof *rect);
		return true;
	}
	return false;
}

static void test_table_automatic_height(void) {
	enum { COUNT = 200 };
	static View rows[COUNT];
	TableStage stage;
	table_stage_init(&stage, COUNT);
	TableView *table = &stage.table;
	table->cell_for_row = wrapping_cell;
	table->row_height = TABLE_AUTOMATIC_HEIGHT;
	table->estimated_row_height = 15; // 实际为 10–50，与估计的相差很多
	table->base.spacing = 3;
	table_view_reload(table);
	view_layout(&table->base);
	const Renderer *r = &stage.renderer;
	assert(SDL_fabs(table->scroll.y.content - (COUNT * 15 + (COUNT - 1) * 3)) < 0.01);

	// 从中间慢慢向上滚动，每一行移动的距离都正好等于滚动的距离，不会跳动。
	table_view_scroll_to_row(table, 120);
	table_stage_draw(&stage);
	assert(get_drawn_row(r, 0) == 120 && r->views[0].rect[1] == 0);
	for (int step = 0; step < 900; step++) {
		float before[COUNT];
		for (int row = 0; row < COUNT; row++) {
			float rect[4];
			before[row] = find_drawn_row(r, row, rect) ? rect[1] : FLT_MAX;
		}
		float distance = step < 600 ? -4 : 7;
		double position = table->scroll.y.position;
		scroll_view_scroll_to(&table->scroll, 0, (float)position + distance);
		float moved = (float)(table->scroll.y.position - position);
		table_stage_draw(&stage);
		for (int row = 0; row < COUNT; row++) {
			float rect[4];
			if (before[row] != FLT_MAX && find_drawn_row(r, row, rect)) assert(is_close(rect[1], before[row] - moved, 0.01f));
		}
	}

	// 全部显示过之后，与创建了全部行的 ScrollView 相同。
	ScrollView scroll;
	scroll_view_init(&scroll);
	scroll.shows_bars = false;
	scroll.base.sizing_rule_horizontal = scroll.base.sizing_rule_vertical = SIZING_RULE_FIXED;
	scroll.base.width = 200;
	scroll.base.height = 100;
	scroll.base.spacing = 3;
	for (int i = 0; i < COUNT; i++) {
		view_init(&rows[i]);
		set_row_color(&rows[i], i);
		rows[i].view_class = &wrapping_class;
		rows[i].sizing_rule_horizontal = SIZING_RULE_GROW;
		view_add_subview(&scroll.base, &rows[i]);
	}
	Renderer other = {0};
	for (int width = 200; width >= 100; width -= 50) {
		scroll.base.width = table->base.width = (float)width;
		view_layout(&scroll.base);
		int anchor = get_drawn_row(r, 1);
		float before[4], after[4];
		find_drawn_row(r, anchor, before);
		view_layout_if_needed(&table->base);
		table_stage_draw(&stage);
		// 宽度改变后所有行的高度都变了，看到的仍是原来的内容。
		assert(width == 200 || (find_drawn_row(r, anchor, after) && SDL_fabsf(after[1] - before[1]) < 60));
		for (int row = 0; row < COUNT; row++) {
			table_view_scroll_to_row(table, row);
			table_stage_draw(&stage);
		}
		// 滚动到的行显示在最上面，最后一行完整显示。
		float rect[4];
		assert(find_drawn_row(r, COUNT - 1, rect) && is_close(rect[1] + rect[3], 100, 0.01f));
		assert(is_close((float)table->scroll.y.content, (float)scroll.y.content, 0.01f));
		for (int step = 0; step < 100; step++) {
			float y = (float)(step * 61 % (int)(scroll.y.content - 100));
			scroll_view_scroll_to(&table->scroll, 0, y);
			scroll_view_scroll_to(&scroll, 0, y);
			table_stage_draw(&stage);
			bool ok = view_prepare_draw(&scroll.base, &other);
			assert(ok && other.view_count == r->view_count);
			for (Uint32 i = 0; i < other.view_count; i++) {
				assert(get_drawn_row(r, i) == get_drawn_row(&other, i));
				for (int k = 0; k < 4; k++) assert(is_close(r->views[i].rect[k], other.views[i].rect[k], 1e-2f));
			}
		}
	}
	renderer_deinit(&other);
	view_destroy(&scroll.base);

	// 平滑滚动到很远的行，途中不断发现实际的高度，结束时仍然完整显示。
	table_view_reload(table);
	table_view_scroll_to_row(table, 0);
	table_stage_draw(&stage);
	view_become_first_responder(&table->base);
	press_key(&table->base, SDLK_END);
	Uint64 now = SDL_NS_PER_SECOND, next;
	for (int i = 0; i < 300; i++, now += SDL_NS_PER_SECOND / 60) {
		view_update(&table->base, now, &next);
		table_stage_draw(&stage);
	}
	float rect[4];
	assert(!table->scroll.y.animating && find_drawn_row(r, COUNT - 1, rect) && is_close(rect[1] + rect[3], 100, 0.6f));
	table_stage_destroy(&stage);
	printf("PASS: %s\n", __func__);
}

// MARK: ---增删---
// 数据为每一行的编号，显示为行的颜色。
typedef struct RowData {
	int ids[400];
	int count, next_id;
} RowData;

static RowData row_data;

static int SDLCALL data_count(TableView *table) {
	(void)table;
	return row_data.count;
}

static View *SDLCALL data_cell(TableView *table, int row) {
	return stage_cell(table, row_data.ids[row]);
}

static View *SDLCALL data_wrapping_cell(TableView *table, int row) {
	return wrapping_cell(table, row_data.ids[row]);
}

static void data_insert(int row, int count) {
	SDL_memmove(row_data.ids + row + count, row_data.ids + row, (size_t)(row_data.count - row) * sizeof(int));
	for (int i = 0; i < count; i++) row_data.ids[row + i] = row_data.next_id++;
	row_data.count += count;
}

static void data_remove(int row, int count) {
	SDL_memmove(row_data.ids + row, row_data.ids + row + count, (size_t)(row_data.count - row - count) * sizeof(int));
	row_data.count -= count;
}

static void data_stage_init(TableStage *stage, int count, bool automatic) {
	row_data = (RowData){0};
	data_insert(0, count);
	table_stage_init(stage, 0);
	stage->table.row_count = data_count;
	stage->table.cell_for_row = automatic ? data_wrapping_cell : data_cell;
	if (automatic) stage->table.row_height = TABLE_AUTOMATIC_HEIGHT;
	table_view_reload(&stage->table);
	view_layout(&stage->table.base);
}

static void table_stage_update(TableStage *stage, double seconds) {
	Uint64 now = SDL_NS_PER_SECOND + (Uint64)(seconds * SDL_NS_PER_SECOND), next;
	view_update(&stage->table.base, now, &next);
	table_stage_draw(stage);
	if (stage->renderer.animating) view_update(&stage->table.base, now, &next);
}

static bool row_is_at(const Renderer *r, int id, float y, float opacity) {
	for (Uint32 i = 0; i < r->view_count; i++) {
		if (get_drawn_row(r, i) == id && is_close(r->views[i].rect[1], y, 0.05f) && is_close(r->views[i].opacity, opacity, 0.01f)) return true;
	}
	return false;
}

static void test_table_change_rows(void) {
	TableStage stage;
	data_stage_init(&stage, 100, false);
	TableView *table = &stage.table;
	const Renderer *r = &stage.renderer;
	table_view_select(table, 3);
	table_stage_update(&stage, 0);

	// 插入：新的行淡入，下面的行向下移动，移出屏幕的行不会突然消失。
	data_insert(2, 1); // 编号 100
	animation_begin(&table->base, ANIMATION_LINEAR(1));
	table_view_insert_rows(table, 2, 1);
	animation_end();
	assert(table->selected_row == 4 && table->count == 101);
	table_stage_update(&stage, 1);
	assert(row_is_at(r, 2, 40, 1) && row_is_at(r, 4, 80, 1));
	table_stage_update(&stage, 1.5);
	assert(row_is_at(r, 1, 20, 1) && row_is_at(r, 100, 40, 0.5f) && row_is_at(r, 2, 50, 1) && row_is_at(r, 4, 90, 1));
	table_stage_update(&stage, 2.1);
	table_stage_update(&stage, 2.2);
	assert(r->view_count == 5 && row_is_at(r, 100, 40, 1) && row_is_at(r, 3, 80, 1));

	// 删除：消失的行淡出，屏幕以外的行从原来的位置移动进来。
	data_remove(1, 2);
	animation_begin(&table->base, ANIMATION_LINEAR(1));
	table_view_remove_rows(table, 1, 2);
	animation_end();
	table_stage_update(&stage, 3);
	assert(row_is_at(r, 1, 20, 1) && row_is_at(r, 100, 40, 1) && row_is_at(r, 2, 60, 1));
	table_stage_update(&stage, 3.5);
	assert(row_is_at(r, 0, 0, 1) && row_is_at(r, 1, 20, 0.5f) && row_is_at(r, 2, 40, 1) && row_is_at(r, 4, 80, 1));
	// 途中再次删除，从当前的位置继续。
	data_remove(1, 1); // 编号 2
	animation_begin(&table->base, ANIMATION_LINEAR(1));
	table_view_remove_rows(table, 1, 1);
	animation_end();
	table_stage_update(&stage, 3.5);
	assert(row_is_at(r, 2, 40, 1) && row_is_at(r, 3, 60, 1) && row_is_at(r, 4, 80, 1));
	table_stage_update(&stage, 5);
	table_stage_update(&stage, 5.1);
	assert(r->view_count == 5 && row_is_at(r, 0, 0, 1) && row_is_at(r, 3, 20, 1) && row_is_at(r, 6, 80, 1));
	assert(!animation_first_leaving(&table->base) && table->selected_row == 1);

	// 在看得见的部分以上增删，看到的内容完全不动。
	table_view_scroll_to_row(table, 40);
	table_stage_update(&stage, 6);
	int id = get_drawn_row(r, 0);
	for (int i = 0; i < 2; i++) {
		if (i) data_remove(5, 4);
		else data_insert(10, 6);
		animation_begin(&table->base, ANIMATION_LINEAR(1));
		if (i) table_view_remove_rows(table, 5, 4);
		else table_view_insert_rows(table, 10, 6);
		animation_end();
		for (int k = 0; k < 5; k++) {
			table_stage_update(&stage, 6 + i * 2 + k * 0.3);
			for (int row = 0; row < 5; row++) assert(row_is_at(r, id + row, (float)row * 20, 1));
		}
	}

	// 删除末尾的行，内容变短后停在新的末尾，途中没有跳动。
	table_view_scroll_to_row(table, table->count - 1);
	table_stage_update(&stage, 11);
	id = get_drawn_row(r, 4);
	data_remove(row_data.count - 2, 2);
	animation_begin(&table->base, ANIMATION_LINEAR(1));
	table_view_remove_rows(table, table->count - 2, 2);
	animation_end();
	table_stage_update(&stage, 12);
	assert(row_is_at(r, id, 80, 1) && row_is_at(r, id - 2, 40, 1));
	table_stage_update(&stage, 12.5);
	assert(row_is_at(r, id - 2, 60, 1) && row_is_at(r, id, 80, 0.5f) && row_is_at(r, id - 5, 0, 1));
	table_stage_update(&stage, 14);
	table_stage_update(&stage, 14.1);
	assert(r->view_count == 5 && row_is_at(r, id - 2, 80, 1));

	// 没有动画时立即改变。行数对不上时重新读取全部内容。
	data_remove(row_data.count - 1, 1);
	table_view_remove_rows(table, table->count - 1, 1);
	table_stage_update(&stage, 15);
	assert(r->view_count == 5 && row_is_at(r, id - 3, 80, 1));
	data_insert(0, 3);
	table_view_insert_rows(table, 0, 1);
	table_stage_update(&stage, 16);
	assert(table->count == row_data.count && r->view_count == 5);
	table_stage_destroy(&stage);
	printf("PASS: %s\n", __func__);
}

// 只重新读取一行：高度改变后，下面的行移动。
static float expanded_height;

static View *SDLCALL expanding_cell(TableView *table, int row) {
	View *cell = stage_cell(table, row);
	cell->min_height = row == 1 ? expanded_height : 20;
	return cell;
}

static void test_table_expand_row(void) {
	TableStage stage;
	table_stage_init(&stage, 50);
	TableView *table = &stage.table;
	const Renderer *r = &stage.renderer;
	expanded_height = 20;
	table->cell_for_row = expanding_cell;
	table->selected_color = (SDL_Color){0, 0, 255, 255}; // 编号相当于 255
	table->row_height = TABLE_AUTOMATIC_HEIGHT;
	table_view_reload(table);
	table_stage_update(&stage, 0);
	View *cell = table_view_get_cell(table, 1);
	table_view_select(table, 2);
	for (int i = 0; i < 2; i++) {
		float from = expanded_height, to = expanded_height = i ? 20 : 60;
		animation_begin(&table->base, ANIMATION_LINEAR(1));
		table_view_reload_row(table, 1);
		animation_end();
		assert(table_view_get_cell(table, 1) == cell); // 仍是原来的视图
		table_stage_update(&stage, 1 + i * 2);
		assert(row_is_at(r, 2, 20 + from, 1));
		table_stage_update(&stage, 1.5 + i * 2);
		float rect[4];
		assert(row_is_at(r, 255, 20 + (from + to) / 2, 1)); // 选中的颜色跟随这一行
		assert(row_is_at(r, 2, 20 + (from + to) / 2, 1) && find_drawn_row(r, 1, rect) && is_close(rect[3], (from + to) / 2, 0.05f));
		table_stage_update(&stage, 2.5 + i * 2);
		assert(row_is_at(r, 2, 20 + to, 1));
	}
	table_stage_destroy(&stage);
	printf("PASS: %s\n", __func__);
}

// 随机增删和滚动之后，与重新创建的列表完全相同。
static void test_table_change_random(void) {
	for (int automatic = 0; automatic < 2; automatic++) {
		for (Uint64 seed = 1; seed <= 12; seed++) {
			Uint64 random = seed * 977;
			TableStage stage;
			data_stage_init(&stage, 1 + SDL_rand_r(&random, 60), automatic);
			TableView *table = &stage.table;
			table->base.spacing = (float)SDL_rand_r(&random, 5);
			table_view_reload(table);
			double time = 0;
			for (int step = 0; step < 60; step++) {
				bool animated = SDL_rand_r(&random, 3);
				if (animated) animation_begin(&table->base, SDL_rand_r(&random, 2) ? ANIMATION_BOUNCY : ANIMATION_LINEAR(0.4f));
				for (int i = SDL_rand_r(&random, 3); i >= 0; i--) {
					int row = SDL_rand_r(&random, row_data.count + 1), count = 1 + SDL_rand_r(&random, 5);
					if (SDL_rand_r(&random, 2) && row_data.count + count < 300) {
						data_insert(row, count);
						table_view_insert_rows(table, row, count);
					} else if (row < row_data.count) {
						count = SDL_min(count, row_data.count - row);
						data_remove(row, count);
						table_view_remove_rows(table, row, count);
					}
				}
				if (animated) animation_end();
				if (SDL_rand_r(&random, 3) == 0) scroll_view_scroll_to(&table->scroll, 0, (float)SDL_rand_r(&random, 1 + (int)table->scroll.y.content));
				for (int frame = SDL_rand_r(&random, 4); frame >= 0; frame--) table_stage_update(&stage, time += 0.07);
				if (step % 10 != 9) continue;
				// 等动画结束后比较。
				for (int frame = 0; frame < 4; frame++) table_stage_update(&stage, time += 3);
				assert(!animation_first_leaving(&table->base) && table->count == row_data.count);
				TableStage fresh;
				RowData data = row_data;
				data_stage_init(&fresh, 0, automatic);
				row_data = data;
				fresh.table.base.spacing = table->base.spacing;
				table_view_reload(&fresh.table);
				view_layout(&fresh.table.base);
				if (automatic) {
					for (int row = 0; row < row_data.count; row++) {
						table_view_scroll_to_row(&fresh.table, row);
						table_stage_draw(&fresh);
						table_view_scroll_to_row(table, row);
						table_stage_draw(&stage);
					}
				}
				assert(is_close((float)fresh.table.scroll.y.content, (float)table->scroll.y.content, 0.05f));
				for (int i = 0; i < 5; i++) {
					float y = (float)SDL_rand_r(&random, 1 + (int)table->scroll.y.content);
					scroll_view_scroll_to(&table->scroll, 0, y);
					scroll_view_scroll_to(&fresh.table.scroll, 0, y);
					table_stage_draw(&stage);
					table_stage_draw(&fresh);
					assert(stage.renderer.view_count == fresh.renderer.view_count);
					for (Uint32 k = 0; k < fresh.renderer.view_count; k++) {
						assert(get_drawn_row(&stage.renderer, k) == get_drawn_row(&fresh.renderer, k));
						assert(is_close(stage.renderer.views[k].rect[1], fresh.renderer.views[k].rect[1], 0.05f) && stage.renderer.views[k].opacity == 1);
					}
				}
				table_stage_destroy(&fresh);
			}
			assert(stage.table.cell_count < 40);
			table_stage_destroy(&stage);
		}
	}
	printf("PASS: %s\n", __func__);
}

// MARK: ---标题---
// 编号为 10 的倍数的行是标题。
static bool SDLCALL data_is_header(TableView *table, int row) {
	(void)table;
	return row_data.ids[row] % 10 == 0;
}

static void test_table_headers(void) {
	TableStage stage;
	data_stage_init(&stage, 100, false);
	TableView *table = &stage.table;
	View *root = &table->base;
	const Renderer *r = &stage.renderer;
	table->is_header = data_is_header;
	table_view_reload(table);
	view_layout(root);
	table_stage_update(&stage, 0);
	assert(table->header_count == 10 && r->view_count == 5 && row_is_at(r, 0, 0, 1));

	// 每一组的标题停在顶部，下一个标题靠近时被推走，最后画才能盖住其他行。
	for (int y = 0; y <= 1900; y += 3) {
		scroll_view_scroll_to(&table->scroll, 0, (float)y);
		table_stage_draw(&stage);
		int header = y / 200 * 10, next = (header + 10) * 20 - y;
		assert(row_is_at(r, header, (float)SDL_min(0, next - 20), 1));
		assert(y % 200 == 0 || get_drawn_row(r, r->view_count - 1) == header);
		for (int row = header + 1; row < SDL_min(100, (y + 100) / 20); row++) assert(row * 20 - y <= -20 || row_is_at(r, row, (float)(row * 20 - y), 1));
	}
	// 拉过顶部时，标题跟着一起移动。
	scroll_view_scroll_to(&table->scroll, 0, 0);
	table->scroll.y.stretch = table->base.bounds_origin.y = -15;
	table_stage_draw(&stage);
	assert(table->floating == -1 && row_is_at(r, 0, 15, 1));

	// 标题不能选择，挡住的行也不会被点到。方向键跳过标题，移动到的行不会被标题挡住。
	scroll_view_scroll_to(&table->scroll, 0, 90);
	table_stage_draw(&stage);
	send_mouse(root, SDL_EVENT_MOUSE_BUTTON_DOWN, 50, 5);
	assert(table->selected_row == -1 && !stage.select_count);
	send_mouse(root, SDL_EVENT_MOUSE_BUTTON_DOWN, 50, 25);
	assert(table->selected_row == 5);
	table_view_select(table, 9);
	press_key(root, SDLK_DOWN);
	assert(table->selected_row == 11);
	press_key(root, SDLK_UP);
	assert(table->selected_row == 9);
	press_key(root, SDLK_HOME);
	press_key(root, SDLK_UP);
	assert(table->selected_row == 1 && !table_view_select(table, 20) && table->selected_row == 1);
	table_view_scroll_to_row(table, 57);
	table_stage_draw(&stage);
	assert(row_is_at(r, 50, 0, 1) && row_is_at(r, 57, 20, 1));
	table_view_reveal_row(table, 53);
	assert(table->scroll.y.target == 52 * 20 - 8);

	// 增删途中标题也停在顶部。
	row_data.next_id = 101; // 新的行不是标题
	table_view_scroll_to_row(table, 35);
	table_stage_update(&stage, 10);
	for (int i = 0; i < 2; i++) {
		int row = 36 + i;
		if (i) data_remove(row, 2);
		else data_insert(row, 2);
		animation_begin(root, ANIMATION_LINEAR(1));
		if (i) table_view_remove_rows(table, row, 2);
		else table_view_insert_rows(table, row, 2);
		animation_end();
		for (int k = 0; k < 6; k++) {
			table_stage_update(&stage, 11 + i * 3 + k * 0.25);
			assert(row_is_at(r, 30, 0, 1) && row_is_at(r, 35, 20, 1));
		}
	}
	// 正在消失的行不会盖住标题。
	data_remove(34, 1);
	animation_begin(root, ANIMATION_LINEAR(1));
	table_view_remove_rows(table, 34, 1);
	animation_end();
	table_stage_update(&stage, 18);
	table_stage_update(&stage, 18.5);
	assert(row_is_at(r, 34, 0, 0.5f) && get_drawn_row(r, r->view_count - 1) == 30);
	table_stage_update(&stage, 19.5);
	// 删除停在顶部的标题，换成上一个。
	data_remove(30, 1);
	table_view_remove_rows(table, 30, 1);
	table_stage_update(&stage, 20);
	table_stage_update(&stage, 21);
	assert(table->header_count == 9 && row_is_at(r, 20, 0, 1));
	table_stage_destroy(&stage);
	printf("PASS: %s\n", __func__);
}

// MARK: ---多选---
#ifdef SDL_PLATFORM_APPLE
#define COMMAND_KEY SDL_KMOD_LGUI
#else
#define COMMAND_KEY SDL_KMOD_LCTRL
#endif

static void click_with(View *root, float y, SDL_Keymod mod) {
	SDL_SetModState(mod);
	send_mouse(root, SDL_EVENT_MOUSE_BUTTON_DOWN, 50, y);
	send_mouse(root, SDL_EVENT_MOUSE_BUTTON_UP, 50, y);
	SDL_SetModState(SDL_KMOD_NONE);
}

static void press_with(View *root, SDL_Keycode key, SDL_Keymod mod) {
	SDL_Event event = {.key = {.type = SDL_EVENT_KEY_DOWN, .key = key, .mod = mod, .down = true}};
	view_handle_event(root, &event);
}

// 选中的行是否正好是列出的这些，以 -1 结尾。
static bool selection_is(const TableView *table, const int *rows) {
	int count = 0, row = table_view_next_selected(table, -1);
	for (; rows[count] >= 0; count++, row = table_view_next_selected(table, row)) {
		if (row != rows[count] || !table_view_is_selected(table, row)) return false;
	}
	return row == -1 && table_view_get_selected_count(table) == count && (count == 0) == (table->selected_row < 0) &&
		(count == 0 || table_view_is_selected(table, table->selected_row));
}

#define SELECTED(...) selection_is(table, (const int[]){__VA_ARGS__, -1})

static void test_table_multiple_selection(void) {
	const SDL_Keymod command = COMMAND_KEY, shift = SDL_KMOD_LSHIFT;
	TableStage stage;
	data_stage_init(&stage, 100, false);
	TableView *table = &stage.table;
	View *root = &table->base;
	const Renderer *r = &stage.renderer;
	table_stage_update(&stage, 0);
	// 没有打开时，修饰键不起作用。
	click_with(root, 10, 0);
	click_with(root, 50, command);
	assert(SELECTED(2));
	table->allows_multiple_selection = true;

	click_with(root, 90, command);
	click_with(root, 10, command);
	assert(SELECTED(0, 2, 4) && table->selected_row == 0 && stage.selected == 0);
	click_with(root, 50, command); // 取消一行
	assert(SELECTED(0, 4) && stage.selected == 2);
	click_with(root, 90, shift); // 从最近点击的行开始
	assert(SELECTED(2, 3, 4) && table->selected_row == 4);
	click_with(root, 10, shift); // 起点不变
	assert(SELECTED(0, 1, 2));
	click_with(root, 70, 0);
	assert(SELECTED(3));
	press_with(root, SDLK_DOWN, shift);
	press_with(root, SDLK_DOWN, shift);
	assert(SELECTED(3, 4, 5));
	press_with(root, SDLK_UP, shift);
	press_with(root, SDLK_UP, shift);
	press_with(root, SDLK_UP, shift);
	assert(SELECTED(2, 3) && table->selected_row == 2);
	press_with(root, SDLK_DOWN, 0);
	assert(SELECTED(3));
	int count = stage.select_count;
	press_with(root, SDLK_A, command);
	assert(table_view_get_selected_count(table) == 100 && stage.select_count == count + 1);
	assert(table_view_select(table, -1) && !table_view_select(table, -1) && table_view_next_selected(table, -1) == -1);

	// 相邻的几行连在一起，只有两端是圆角。
	table->selected_color = (SDL_Color){0, 0, 255, 255};
	scroll_view_scroll_to(&table->scroll, 0, 0);
	for (int row = 1; row <= 3; row++) table_view_set_selected(table, row, true);
	assert(!table_view_set_selected(table, 3, true) && !table_view_set_selected(table, 100, true));
	table_stage_draw(&stage);
	assert(r->view_count == 8 && r->views[0].corner_radius[0] == 6 && r->views[0].corner_radius[2] == 0);
	assert(r->views[1].corner_radius[0] == 0 && r->views[2].corner_radius[0] == 0 && r->views[2].corner_radius[2] == 6);
	table_stage_destroy(&stage);

	// 不包括标题。
	data_stage_init(&stage, 30, false);
	table->allows_multiple_selection = true;
	table->is_header = data_is_header;
	table_view_reload(table);
	table_view_select_all(table);
	assert(table_view_get_selected_count(table) == 27 && !table_view_is_selected(table, 10) && !table_view_set_selected(table, 20, true));
	table_stage_destroy(&stage);

	// 随机增删后，选中的仍是原来的那些数据，标题的位置也正确。
	for (Uint64 seed = 1; seed <= 20; seed++) {
		Uint64 random = seed * 31;
		data_stage_init(&stage, 80, false);
		table->allows_multiple_selection = true;
		table->is_header = data_is_header;
		table_view_reload(table);
		static bool chosen[4000];
		SDL_memset(chosen, 0, sizeof chosen);
		for (int step = 0; step < 100; step++) {
			int row = SDL_rand_r(&random, row_data.count + 1), change = 1 + SDL_rand_r(&random, 6);
			if (SDL_rand_r(&random, 2) && row_data.count < 300) {
				data_insert(row, change);
				table_view_insert_rows(table, row, change);
			} else if (row < row_data.count) {
				change = SDL_min(change, row_data.count - row);
				data_remove(row, change);
				table_view_remove_rows(table, row, change);
			}
			for (int i = 0; i < 3 && row_data.count; i++) {
				row = SDL_rand_r(&random, row_data.count);
				bool on = SDL_rand_r(&random, 3);
				if (row_data.ids[row] % 10 == 0) continue;
				table_view_set_selected(table, row, on);
				chosen[row_data.ids[row]] = on;
			}
			if (step % 5 == 0) table_stage_draw(&stage);
			int selected = 0, headers = 0;
			for (int i = 0; i < row_data.count; i++) {
				assert(table_view_is_selected(table, i) == chosen[row_data.ids[i]]);
				selected += chosen[row_data.ids[i]];
				if (row_data.ids[i] % 10 == 0) assert(headers < table->header_count && table->headers[headers++] == i);
			}
			assert(selected == table_view_get_selected_count(table) && headers == table->header_count);
			assert(selected ? table_view_is_selected(table, table->selected_row) : table->selected_row == -1);
		}
		table_stage_destroy(&stage);
	}
	printf("PASS: %s\n", __func__);
}
