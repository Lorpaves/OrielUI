#pragma once
#include "Controls/TextEditing.h"
#include "Controls/Button.h"
#include "Controls/Menu.h"
#include "Controls/ScrollView.h"
#include "Controls/TableView.h"
#include "Controls/TextField.h"
#include "test_view_draw.h"
#include <assert.h>
#include <stdio.h>

static const char *last_choice;
static int choice_count, close_count;

static void SDLCALL record_choice(MenuItem *item) {
	assert(!item->menu->is_open); // 已经关闭
	last_choice = menu_item_get_title(item);
	choice_count++;
}

static void SDLCALL record_close(Menu *menu) {
	(void)menu;
	close_count++;
}

static bool menu_mouse(View *root, Uint32 type, Uint8 button, float x, float y) {
	SDL_Event event = {.type = type};
	if (type == SDL_EVENT_MOUSE_MOTION) {
		event.motion.x = x;
		event.motion.y = y;
	} else {
		event.button.button = button;
		event.button.x = x;
		event.button.y = y;
	}
	return view_handle_event(root, &event);
}

static void menu_right_click(View *root, float x, float y) {
	menu_mouse(root, SDL_EVENT_MOUSE_BUTTON_DOWN, SDL_BUTTON_RIGHT, x, y);
	menu_mouse(root, SDL_EVENT_MOUSE_BUTTON_UP, SDL_BUTTON_RIGHT, x, y);
}

static void menu_left_click(View *root, float x, float y) {
	menu_mouse(root, SDL_EVENT_MOUSE_BUTTON_DOWN, SDL_BUTTON_LEFT, x, y);
	menu_mouse(root, SDL_EVENT_MOUSE_BUTTON_UP, SDL_BUTTON_LEFT, x, y);
}

static void menu_key(View *root, SDL_Keycode key, SDL_Keymod mod) {
	SDL_Event event = {.type = SDL_EVENT_KEY_DOWN};
	event.key.key = key;
	event.key.mod = mod;
	view_handle_event(root, &event);
}

// 第 level 级菜单，没有时返回 NULL。
static View *get_menu_panel(const View *root, int level) {
	View *window = root->last_child;
	if (!window || !window->floating) return NULL;
	View *panel = window->first_child;
	while (panel && level--) panel = panel->next_sibling;
	return panel;
}

static ScrollView *get_menu_scroll(const View *root, int level) {
	return TO_VIEW(get_menu_panel(root, level)->first_child->first_child, ScrollView);
}

static View *get_menu_row(const View *root, int level, int index) {
	View *row = get_menu_scroll(root, level)->base.first_child;
	while (index--) row = row->next_sibling;
	return row;
}

static bool is_selected_row(const View *root, int level, int index) {
	const SDL_Color accent = COLOR_ACCENT;
	return SDL_memcmp(&get_menu_row(root, level, index)->background.color, &accent, sizeof accent) == 0;
}

static void SDLCALL count_menu_click(Button *button, void *context) {
	(void)button;
	(*(int *)context)++;
}

typedef struct MenuStage {
	View root;
	Button button;
	int clicks;
	Menu *menu, *submenu;
	MenuItem *open, *disabled, *share;
} MenuStage;

static void init_menu_stage(MenuStage *stage) {
	*stage = (MenuStage){0};
	view_init(&stage->root);
	init_box(&stage->root, 400, 300);
	stage->root.alignment_x = stage->root.alignment_y = 0;
	button_init(&stage->button, "按钮");
	button_set_action(&stage->button, count_menu_click, &stage->clicks, NULL);
	view_add_subview(&stage->root, &stage->button.base);
	Menu *menu = stage->menu = menu_create();
	menu->did_close = record_close;
	stage->open = menu_add_item(menu, "Open", record_choice, SDLK_O);
	menu_add_separator(menu);
	stage->disabled = menu_add_item(menu, "Disabled", record_choice, 0);
	stage->disabled->enabled = false;
	stage->share = menu_add_item(menu, "Share", NULL, 0);
	stage->submenu = stage->share->submenu = menu_create();
	menu_add_item(stage->submenu, "Mail", record_choice, 0);
	menu_add_item(stage->submenu, "Message", record_choice, 0);
	menu_add_item(menu, "Delete", record_choice, 0);
	stage->root.menu = menu;
	view_layout(&stage->root);
	last_choice = NULL;
	choice_count = close_count = 0;
}

static void test_menu_pointer(void) {
	MenuStage stage;
	init_menu_stage(&stage);
	View *root = &stage.root;
	menu_right_click(root, 200, 100);
	View *panel = get_menu_panel(root, 0);
	assert(panel && stage.menu->is_open && stage.menu->view == root && panel->x == 200 && panel->y == 100);
	assert(panel->height == 5 + 24 * 4 + 11 + 5 && get_menu_row(root, 0, 2)->y == 100 + 5 + 24 + 11 && get_menu_row(root, 0, 0)->width == panel->width - 10);
	assert(root->first_child == &stage.button.base && stage.button.base.x == 0); // 不影响其他视图的排列
	view_layout(root);
	assert(panel->x == 200 && stage.button.base.x == 0);
	// 移动时选中，不能用的不选中。
	menu_mouse(root, SDL_EVENT_MOUSE_MOTION, 0, 220, 115);
	assert(is_selected_row(root, 0, 0));
	menu_mouse(root, SDL_EVENT_MOUSE_MOTION, 0, 220, 150);
	assert(!is_selected_row(root, 0, 0) && !is_selected_row(root, 0, 2));
	menu_left_click(root, 220, 150);
	assert(stage.menu->is_open && !choice_count);
	menu_left_click(root, 220, 115);
	assert(!stage.menu->is_open && choice_count == 1 && last_choice == menu_item_get_title(stage.open) && close_count == 1);
	assert(!get_menu_panel(root, 0));
	// 在外面点击只是关闭菜单，不会点到下面的按钮。
	menu_right_click(root, 200, 100);
	menu_left_click(root, 10, 10);
	assert(!stage.menu->is_open && stage.clicks == 0 && choice_count == 1);
	menu_left_click(root, 10, 10);
	assert(stage.clicks == 1);
	// 在另一处点右键，换到那里。
	menu_right_click(root, 200, 100);
	menu_right_click(root, 50, 60);
	assert(stage.menu->is_open && get_menu_panel(root, 0)->x == 50 && get_menu_panel(root, 0)->y == 60);
	menu_cancel_tracking();
	assert(!stage.menu->is_open);
	// 按住右键移到一项上松开。
	menu_mouse(root, SDL_EVENT_MOUSE_BUTTON_DOWN, SDL_BUTTON_RIGHT, 200, 100);
	menu_mouse(root, SDL_EVENT_MOUSE_MOTION, 0, 220, 115);
	menu_mouse(root, SDL_EVENT_MOUSE_BUTTON_UP, SDL_BUTTON_RIGHT, 220, 115);
	assert(!stage.menu->is_open && choice_count == 2);
	// 放不下时换到左边、移进窗口。
	menu_right_click(root, 390, 290);
	panel = get_menu_panel(root, 0);
	assert(is_close(panel->x + panel->width, 390, 0.01f) && is_close(panel->y + panel->height, 295, 0.01f));
	view_destroy(root); // 打开时销毁
	assert(!stage.menu->is_open);
	menu_destroy(stage.menu);
	printf("PASS: %s\n", __func__);
}

static void test_menu_keyboard(void) {
	MenuStage stage;
	init_menu_stage(&stage);
	View *root = &stage.root;
	menu_right_click(root, 100, 100);
	menu_key(root, SDLK_DOWN, 0);
	assert(is_selected_row(root, 0, 0));
	menu_key(root, SDLK_DOWN, 0); // 跳过分隔线和不能用的
	assert(is_selected_row(root, 0, 3) && !get_menu_panel(root, 1));
	menu_key(root, SDLK_RIGHT, 0);
	View *child = get_menu_panel(root, 1), *parent = get_menu_panel(root, 0);
	assert(child && stage.submenu->is_open && is_selected_row(root, 1, 0) && !is_selected_row(root, 0, 3));
	assert(is_close(child->x, parent->x + parent->width - 5, 0.01f) && is_close(child->y + 5, get_menu_row(root, 0, 3)->y, 0.01f)); // 第一行对齐
	menu_key(root, SDLK_LEFT, 0);
	assert(!get_menu_panel(root, 1) && !stage.submenu->is_open && is_selected_row(root, 0, 3));
	menu_key(root, SDLK_D, 0); // 首字母
	assert(is_selected_row(root, 0, 4));
	menu_key(root, SDLK_DOWN, 0);
	assert(is_selected_row(root, 0, 0));
	menu_key(root, SDLK_UP, 0);
	menu_key(root, SDLK_RETURN, 0);
	assert(!stage.menu->is_open && choice_count == 1 && SDL_strcmp(last_choice, "Delete") == 0);
	menu_right_click(root, 100, 100);
	menu_key(root, SDLK_ESCAPE, 0);
	assert(!stage.menu->is_open && choice_count == 1 && close_count == 2);
	// 快捷键只在菜单打开时有效。
	menu_key(root, SDLK_O, stage.open->key_equivalent_modifiers);
	assert(choice_count == 1);
	menu_right_click(root, 100, 100);
	menu_key(root, SDLK_O, SDL_KMOD_NONE);
	assert(stage.menu->is_open);
	menu_key(root, SDLK_O, stage.open->key_equivalent_modifiers & SDL_KMOD_GUI ? SDL_KMOD_LGUI : SDL_KMOD_LCTRL);
	assert(!stage.menu->is_open && choice_count == 2);
	menu_destroy(stage.menu);
	view_destroy(root);
	printf("PASS: %s\n", __func__);
}

// 指针停留后展开子菜单，斜着移向子菜单时经过其他行不会切换。
static void test_menu_submenu(void) {
	MenuStage stage;
	init_menu_stage(&stage);
	View *root = &stage.root;
	menu_right_click(root, 100, 100);
	const View *share = get_menu_row(root, 0, 3), *delete = get_menu_row(root, 0, 4);
	Uint64 next;
	menu_mouse(root, SDL_EVENT_MOUSE_MOTION, 0, share->x + 10, share->y + 10);
	view_update(root, SDL_GetTicksNS(), &next);
	assert(!get_menu_panel(root, 1) && next != VIEW_UPDATE_NEVER);
	view_update(root, SDL_GetTicksNS() + SDL_MS_TO_NS(200), &next);
	const View *child = get_menu_panel(root, 1);
	assert(child && !is_selected_row(root, 1, 0));
	menu_mouse(root, SDL_EVENT_MOUSE_MOTION, 0, delete->x + 30, delete->y + 4);
	view_update(root, SDL_GetTicksNS(), &next);
	assert(get_menu_panel(root, 1) && !is_selected_row(root, 0, 4));
	menu_mouse(root, SDL_EVENT_MOUSE_MOTION, 0, child->x + 20, child->y + 35);
	view_update(root, SDL_GetTicksNS() + SDL_NS_PER_SECOND, &next);
	assert(is_selected_row(root, 1, 1));
	// 停在其他行上时切换，子菜单关闭。
	menu_mouse(root, SDL_EVENT_MOUSE_MOTION, 0, delete->x + 10, delete->y + 4);
	assert(!get_menu_panel(root, 1) && is_selected_row(root, 0, 4));
	menu_mouse(root, SDL_EVENT_MOUSE_MOTION, 0, share->x + 10, share->y + 10);
	menu_left_click(root, share->x + 10, share->y + 10); // 点击立即展开
	child = get_menu_panel(root, 1);
	assert(child);
	menu_left_click(root, child->x + 20, child->y + 10);
	assert(choice_count == 1 && SDL_strcmp(last_choice, "Mail") == 0 && !stage.submenu->is_open);
	menu_destroy(stage.menu);
	view_destroy(root);
	printf("PASS: %s\n", __func__);
}

// 第 index 行在窗口中的位置。
static float get_menu_row_y(const View *root, int level, int index) {
	return get_menu_row(root, level, index)->y - scroll_view_get_offset(get_menu_scroll(root, level)).y;
}

static bool scroll_menu(View *root, float x, float y, float dy) {
	static double time = 5000;
	time += 1;
	return view_send_scroll(root, &(ScrollGesture){.phase = SCROLL_PHASE_WHEEL, .x = x, .y = y, .dy = dy, .time = time});
}

// 比窗口高时可以滚动，上下显示箭头。
static void test_menu_scroll(void) {
	MenuStage stage;
	init_menu_stage(&stage);
	View *root = &stage.root;
	for (int i = 0; i < 30; i++) menu_add_item(stage.menu, "Row", record_choice, 0);
	menu_right_click(root, 100, 100);
	const View *panel = get_menu_panel(root, 0), *clip = panel->first_child, *up = clip->next_sibling, *down = up->next_sibling;
	assert(panel->y == 5 && panel->height == 290 && get_menu_row_y(root, 0, 34) > 300);
	assert(up->hidden && !down->hidden && clip->y == 5 && clip->height == 290 - 24);

	// 滚轮滚动后，选中指针下面的行。箭头挡住的行点不到。
	Uint64 now = SDL_GetTicksNS(), next;
	menu_mouse(root, SDL_EVENT_MOUSE_MOTION, 0, 120, 20);
	assert(is_selected_row(root, 0, 0));
	assert(scroll_menu(root, 120, 20, 100) && get_menu_row_y(root, 0, 0) == 10 - 100);
	assert(view_update(root, now, &next));
	view_layout(root); // 重新布局后位置不变
	assert(get_menu_row_y(root, 0, 0) == 10 - 100 && !up->hidden && clip->y == 5 + 24 && clip->height == 290 - 48);
	menu_mouse(root, SDL_EVENT_MOUSE_MOTION, 0, 120, 100);
	assert(scroll_menu(root, 120, 100, 48) && view_update(root, now, &next));
	int row = 0;
	while (get_menu_row_y(root, 0, row) + 24 <= 100) row++;
	assert(is_selected_row(root, 0, row));
	menu_left_click(root, 120, 10); // 在箭头上
	assert(stage.menu->is_open && !choice_count);

	// 到头后停住，不回弹。
	scroll_menu(root, 120, 100, 5000);
	view_update(root, now, &next);
	Renderer renderer = {0};
	view_prepare_draw(root, &renderer);
	assert(is_close(get_menu_row_y(root, 0, 34) + 24 + 5, 295, 0.01f) && !up->hidden && down->hidden && clip->height == 290 - 24);
	assert(!scroll_menu(root, 120, 100, 50) && !scroll_menu(root, 10, 100, -50)); // 在菜单以外不滚动
	menu_left_click(root, 120, 280);
	assert(!stage.menu->is_open && choice_count == 1);

	now += SDL_NS_PER_SECOND; // 淡出结束
	view_update(root, now, &next);
	now += SDL_NS_PER_SECOND;
	view_update(root, now, &next);

	// 用键盘选择时，不被箭头挡住。指针没有移动时，不改变选择。
	menu_right_click(root, 100, 100);
	menu_key(root, SDLK_UP, 0);
	assert(is_selected_row(root, 0, 34) && is_close(get_menu_row_y(root, 0, 34) + 24 + 5, 295, 0.01f));
	for (int i = 0; i < 20; i++) menu_key(root, SDLK_UP, 0);
	view_update(root, now, &next);
	assert(is_selected_row(root, 0, 14) && is_close(get_menu_row_y(root, 0, 14), 5 + 24, 0.01f));
	menu_key(root, SDLK_HOME, 0);
	assert(get_menu_row_y(root, 0, 0) == 10);

	// 停在箭头上时滚动。
	menu_mouse(root, SDL_EVENT_MOUSE_MOTION, 0, 120, 290);
	assert(!is_selected_row(root, 0, 0));
	view_update(root, now, &next);
	assert(next == now + SDL_MS_TO_NS(200));
	view_update(root, next, &next);
	view_update(root, now + SDL_MS_TO_NS(300), &next);
	assert(is_close(get_menu_row_y(root, 0, 0), 10 - 38.4f, 0.1f) && next == now + SDL_MS_TO_NS(300));
	view_update(root, now + SDL_NS_PER_SECOND * 60, &next);
	view_update(root, now + SDL_NS_PER_SECOND * 60, &next);
	assert(is_close(get_menu_row_y(root, 0, 34) + 24 + 5, 295, 0.01f)); // 到头后不再更新
	view_destroy(root);
	menu_destroy(stage.menu);
	renderer_deinit(&renderer);
	printf("PASS: %s\n", __func__);
}

// 菜单打开时，下面的视图不滚动，包括最外层就是 ScrollView 的时候。
static void test_menu_blocks_scroll(void) {
	ScrollView scroll;
	View box;
	scroll_view_init(&scroll);
	scroll.base.sizing_rule_horizontal = scroll.base.sizing_rule_vertical = SIZING_RULE_FIXED;
	scroll.base.width = 300;
	scroll.base.height = 200;
	init_box(&box, 300, 1000);
	view_add_subview(&scroll.base, &box);
	Menu *menu = menu_create();
	for (int i = 0; i < 20; i++) menu_add_item(menu, "Row", record_choice, 0);
	scroll.base.menu = menu;
	view_layout(&scroll.base);
	assert(scroll_menu(&scroll.base, 100, 100, 30) && scroll.y.position == 30);
	menu_right_click(&scroll.base, 100, 100);
	const View *panel = get_menu_panel(&scroll.base, 0);
	assert(!scroll_menu(&scroll.base, 20, 100, 30) && scroll.y.position == 30);
	assert(scroll_menu(&scroll.base, 120, 100, 30) && scroll.y.position == 30 && get_menu_scroll(&scroll.base, 0)->y.position == 30);
	assert(panel->height == 190);
	menu_cancel_tracking();
	assert(scroll_menu(&scroll.base, 120, 100, 30) && scroll.y.position == 60);
	view_destroy(&scroll.base);
	menu_destroy(menu);
	printf("PASS: %s\n", __func__);
}

static Menu *inner_menu;
static Menu *SDLCALL choose_menu(View *view, SDL_FPoint location) {
	return location.x - view->x < 20 ? inner_menu : NULL;
}

// 由最里面有菜单的视图响应，没有时使用外层的。位置包括滚动和旋转。
static void test_menu_lookup(void) {
	MenuStage stage;
	init_menu_stage(&stage);
	View *root = &stage.root, inner, leaf;
	inner_menu = menu_create();
	menu_add_item(inner_menu, "Inner", record_choice, 0);
	init_box(&inner, 100, 100);
	init_box(&leaf, 40, 40);
	ScrollView scroll;
	scroll_view_init(&scroll);
	scroll.base.sizing_rule_horizontal = scroll.base.sizing_rule_vertical = SIZING_RULE_FIXED;
	scroll.base.width = 200;
	scroll.base.height = 60;
	view_add_subview(root, &scroll.base);
	view_add_subview(&scroll.base, &inner);
	view_add_subview(&inner, &leaf);
	view_layout(root);
	scroll_view_scroll_to(&scroll, 0, 30);
	leaf.transform.rotation = 90;
	SDL_FPoint point = {leaf.x + 5, leaf.y + 12}, there = view_convert_to_root(&leaf, point), back = view_convert_from_root(&leaf, there);
	assert(is_close(back.x, point.x, 0.01f) && is_close(back.y, point.y, 0.01f) && is_close(there.x, leaf.x + 28, 0.01f) && is_close(there.y, leaf.y + 5 - 30, 0.01f));
	leaf.transform.rotation = 0;
	static const ViewResponder chooses_menu = {.menu_for_location = choose_menu};
	leaf.responder = &chooses_menu;
	menu_right_click(root, leaf.x + 10, leaf.y - 30 + 35);
	assert(inner_menu->is_open && inner_menu->view == &leaf);
	menu_cancel_tracking();
	menu_right_click(root, leaf.x + 30, leaf.y - 30 + 35); // 没有时使用外层的
	assert(!inner_menu->is_open && stage.menu->is_open && stage.menu->view == root);
	menu_cancel_tracking();
	Menu *empty = menu_create(); // 空的菜单不会弹出，可以挡住外层的
	inner.menu = empty;
	menu_right_click(root, leaf.x + 30, leaf.y - 30 + 35);
	assert(!stage.menu->is_open);
	menu_pop_up(inner_menu, &inner, (SDL_FPoint){inner.x + 30, inner.y + 50}); // 自己弹出
	assert(inner_menu->is_open && get_menu_panel(root, 0)->x == inner.x + 30 && get_menu_panel(root, 0)->y == inner.y + 20);
	view_destroy(root);
	menu_destroy(stage.menu);
	menu_destroy(inner_menu);
	menu_destroy(empty);
	printf("PASS: %s\n", __func__);
}

static int SDLCALL count_five(TableView *table) {
	(void)table;
	return 5;
}

static View *SDLCALL create_plain_cell(TableView *table, int row) {
	(void)table;
	(void)row;
	return view_create();
}

// 默认的右键菜单中某个命令所在的行，前面的几项不一定都有。
static const View *get_edit_row(const View *root, Command command) {
	int row = 0;
	bool line = true; // 开头和连着的分隔线不显示
	for (const MenuItem *item = text_get_edit_menu(NULL)->first_item; item; item = item->next) {
		if (item->command == command) return get_menu_row(root, 0, row);
		if (item->hidden || (item->is_separator && line)) continue;
		line = item->is_separator;
		row++;
	}
	return NULL;
}

static void test_menu_controls(void) {
	MenuStage stage;
	init_menu_stage(&stage);
	View *root = &stage.root;
	TableView table;
	table_view_init(&table);
	table.row_count = count_five;
	table.cell_for_row = create_plain_cell;
	table.row_height = 30;
	table.base.sizing_rule_horizontal = table.base.sizing_rule_vertical = SIZING_RULE_FIXED;
	table.base.width = 200;
	table.base.height = 180;
	table.base.menu = stage.menu;
	TextField field;
	text_field_init(&field, "hello world");
	view_add_subview(root, &table.base);
	view_add_subview(root, &field.base);
	view_layout(root);
	table_view_select(&table, 0);
	menu_right_click(root, table.base.x + 20, table.base.y + 75);
	assert(table.clicked_row == 2 && table.selected_row == 0 && stage.menu->view == &table.base);
	menu_cancel_tracking();
	menu_right_click(root, table.base.x + 20, table.base.y + 170);
	assert(table.clicked_row == -1 && stage.menu->is_open);
	menu_cancel_tracking();
	// 输入框：选中点击处的词，并获得焦点。
	menu_right_click(root, field.base.x + 12, field.base.y + 10);
	assert(field.base.is_first_responder && field.anchor == 0 && field.caret == 5 && get_menu_panel(root, 0));
	menu_key(root, SDLK_X, 0); // 菜单打开时不会输入
	assert(SDL_strcmp(field.text, "hello world") == 0);
	menu_left_click(root, get_edit_row(root, COMMAND_CUT)->x + 20, get_edit_row(root, COMMAND_CUT)->y + 10);
	assert(SDL_strcmp(field.text, " world") == 0);
	menu_right_click(root, field.base.x + 30, field.base.y + 10);
	menu_left_click(root, get_edit_row(root, COMMAND_SELECT_ALL)->x + 20, get_edit_row(root, COMMAND_SELECT_ALL)->y + 10);
	assert(field.anchor == 0 && field.caret == 6);
	menu_right_click(root, field.base.x + 30, field.base.y + 10);
	view_destroy(&field.base); // 打开时销毁
	assert(!get_menu_panel(root, 0));
	view_destroy(root);
	menu_destroy(stage.menu);
	printf("PASS: %s\n", __func__);
}
