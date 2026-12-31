#pragma once
#include "test_view_state.h"

// 更新到 seconds，返回正在显示的文字，没有时为空。
static const char *tip_at(View *root, double seconds, double *wake) {
	const char *text;
	Uint64 next;
	view_update(root, (Uint64)((100 + seconds) * SDL_NS_PER_SECOND), &next);
	if (wake) *wake = next == VIEW_UPDATE_NEVER ? -1 : (double)next / SDL_NS_PER_SECOND - 100;
	return view_get_tool_tip(&text) ? text : "";
}

static bool tip_is(View *root, double seconds, const char *expected) {
	const char *text = tip_at(root, seconds, NULL);
	bool same = SDL_strcmp(text, expected) == 0;
	if (!same) printf("%g 秒时的提示 %s，应为 %s\n", seconds, text, expected);
	return same;
}

static SDL_FPoint tip_point;

static const char *SDLCALL describe_point(View *view, SDL_FPoint location) {
	tip_point = (SDL_FPoint){location.x - view->x, location.y - view->y};
	return location.x < 260 ? "左边" : NULL;
}

static void SDLCALL destroy_on_tip_tap(GestureRecognizer *tap) {
	view_destroy(tap->view);
}

// 时间和位置由 NSToolTipManager 得到。
static void test_tool_tip(void) {
	static const ViewResponder responder = {.string_for_tool_tip = describe_point};
	const char *text;
	double wake;
	View root, a, inner, b, c;
	init_box(&root, 400, 300);
	init_box(&a, 200, 100);
	init_box(&inner, 50, 50);
	init_box(&b, 200, 100);
	init_box(&c, 400, 50);
	a.tool_tip = "甲";
	inner.tool_tip = "里面";
	b.tool_tip = "乙";
	c.responder = &responder;
	view_add_subview(&root, &a);
	view_add_subview(&a, &inner);
	view_add_subview(&root, &b);
	view_add_subview(&root, &c);
	view_layout(&root);

	// 停留 1.5 秒后显示，在视图中移动不重新计时，位置为显示时指针的下面。
	send_mouse(&root, SDL_EVENT_MOUSE_MOTION, 100, 50);
	assert(!*tip_at(&root, 0, &wake) && is_close((float)wake, 1.5f, 1e-4f));
	send_mouse(&root, SDL_EVENT_MOUSE_MOTION, 120, 60);
	assert(tip_is(&root, 1.49, "") && tip_is(&root, 1.5, "甲"));
	const View *tip = view_get_tool_tip(&text);
	assert(tip->x == 120 && tip->y == 79 && tip->width > 12 && tip->height > 6);
	send_mouse(&root, SDL_EVENT_MOUSE_MOTION, 130, 70);
	assert(!SDL_strcmp(tip_at(&root, 20, &wake), "甲") && wake < 0 && view_get_tool_tip(&text)->x == 120); // 一直显示，不跟随指针

	// 进入里面的视图时立即更换。离开后先保持不变，再淡出。
	send_mouse(&root, SDL_EVENT_MOUSE_MOTION, 20, 20);
	assert(tip_is(&root, 21, "里面"));
	send_mouse(&root, SDL_EVENT_MOUSE_MOTION, 390, 20);
	assert(tip_is(&root, 22, "里面") && !SDL_strcmp(tip_at(&root, 22.2, &wake), "里面") && is_close((float)wake, 22.25f, 1e-4f));
	assert(view_get_tool_tip(&text)->opacity == 1 && tip_is(&root, 22.5, "里面") && is_close(view_get_tool_tip(&text)->opacity, 0.5f, 1e-3f));
	assert(!*tip_at(&root, 22.75, &wake) && wake < 0);

	// 刚刚消失时，另一个视图只等 0.25 秒。
	send_mouse(&root, SDL_EVENT_MOUSE_MOTION, 100, 50);
	assert(tip_is(&root, 30, "") && tip_is(&root, 31.5, "甲"));
	send_mouse(&root, SDL_EVENT_MOUSE_MOTION, 100, 150);
	assert(tip_is(&root, 32, "甲") && tip_is(&root, 32.24, "甲") && tip_is(&root, 32.25, "乙") && view_get_tool_tip(&text)->opacity == 1);

	// 按下鼠标或按键时立即消失，再次进入才重新开始。按住 Command 的快捷键不影响。
	send_key(&root, SDLK_C, TEST_COMMAND, false);
	assert(tip_is(&root, 33, "乙"));
	send_key(&root, SDLK_C, 0, false);
	assert(!view_get_tool_tip(&text) && tip_is(&root, 34, "") && tip_is(&root, 40, ""));
	send_mouse(&root, SDL_EVENT_MOUSE_MOTION, 100, 50);
	assert(tip_is(&root, 41, ""));
	send_mouse(&root, SDL_EVENT_MOUSE_BUTTON_DOWN, 100, 50);
	send_mouse(&root, SDL_EVENT_MOUSE_BUTTON_UP, 100, 50);
	assert(tip_is(&root, 45, ""));

	// 内容由回调提供，返回 NULL 时不显示。
	send_mouse(&root, SDL_EVENT_MOUSE_MOTION, 300, 230);
	assert(tip_is(&root, 50, "") && tip_is(&root, 52, "") && tip_point.x == 300 && tip_point.y == 30);
	send_mouse(&root, SDL_EVENT_MOUSE_MOTION, 390, 100);
	tip_at(&root, 53, NULL);
	send_mouse(&root, SDL_EVENT_MOUSE_MOTION, 250, 245);
	assert(tip_is(&root, 60, "") && tip_is(&root, 62, "左边"));
	// 下面放不下，放在上面。
	send_mouse(&root, SDL_EVENT_MOUSE_MOTION, 390, 100);
	tip_at(&root, 63, NULL);
	c.responder = NULL;
	c.tool_tip = "靠近右下角的提示";
	send_mouse(&root, SDL_EVENT_MOUSE_MOTION, 395, 248);
	tip_at(&root, 70, NULL);
	assert(tip_is(&root, 72, c.tool_tip));
	tip = view_get_tool_tip(&text);
	assert(tip->x + tip->width == 399 && tip->y + tip->height <= 300);
	float height = tip->height;
	c.tool_tip = "第一行\n第二行\n第三行";
	send_mouse(&root, SDL_EVENT_MOUSE_MOTION, 390, 100);
	tip_at(&root, 73, NULL);
	send_mouse(&root, SDL_EVENT_MOUSE_MOTION, 100, 249);
	tip_at(&root, 80, NULL);
	assert(tip_is(&root, 82, c.tool_tip));
	tip = view_get_tool_tip(&text);
	assert(tip->height > height * 2 && tip->y + tip->height == 232); // 249 + 1 - 18

	// 很长的文字自动换行，不会很宽。
	char longest[1024] = "";
	for (int i = 0; i < 30; i++) SDL_strlcat(longest, "很长的提示文字，", sizeof longest);
	a.tool_tip = longest;
	send_mouse(&root, SDL_EVENT_MOUSE_MOTION, 390, 100);
	tip_at(&root, 83, NULL);
	send_mouse(&root, SDL_EVENT_MOUSE_MOTION, 60, 10);
	tip_at(&root, 90, NULL);
	assert(tip_is(&root, 92, longest));
	tip = view_get_tool_tip(&text);
	assert(tip->width >= 200 && tip->width <= 340 && tip->height > 80);

	// 打开菜单时消失。显示时销毁视图，提示淡出；销毁最外层的视图时立即消失。
	Menu *menu = menu_create();
	menu_add_item(menu, "Open", NULL, 0);
	a.menu = menu;
	menu_right_click(&root, 60, 10);
	assert(menu->is_open && !view_get_tool_tip(&text));
	menu_cancel_tracking();
	a.tool_tip = "甲";
	send_mouse(&root, SDL_EVENT_MOUSE_MOTION, 390, 100);
	tip_at(&root, 100, NULL);
	send_mouse(&root, SDL_EVENT_MOUSE_MOTION, 100, 50);
	assert(tip_is(&root, 101, "") && tip_is(&root, 103, "甲"));
	view_destroy(&a);
	view_layout(&root);
	assert(tip_is(&root, 104, "甲") && tip_is(&root, 104.1, "甲")); // 现在下面是 b
	assert(tip_is(&root, 104.25, "乙"));
	view_add_tap_gesture(&b, destroy_on_tip_tap);
	click_at(&root, 100, 50);
	assert(tip_is(&root, 105, "") && root.first_child == &c);
	c.tool_tip = "丙";
	send_mouse(&root, SDL_EVENT_MOUSE_MOTION, 390, 200);
	tip_at(&root, 106, NULL);
	view_layout(&root);
	send_mouse(&root, SDL_EVENT_MOUSE_MOTION, 100, 20);
	assert(tip_is(&root, 110, "") && tip_is(&root, 112, "丙"));
	view_destroy(&root);
	assert(!view_get_tool_tip(&text));
	menu_destroy(menu);
	printf("PASS: %s\n", __func__);
}

// MARK: ---事件拦截---
static char monitor_log[128];
static EventMonitor *own_monitor;

static bool SDLCALL log_event(const MonitoredEvent *event, void *userdata) {
	char text[16];
	int bit = 0;
	while (!((Uint32)event->type >> bit & 1)) bit++;
	SDL_snprintf(text, sizeof text, "%s%d ", (const char *)userdata, bit);
	SDL_strlcat(monitor_log, text, sizeof monitor_log);
	assert(event->root && event->timestamp && !event->press == !(event->type & (EVENT_MASK_KEY_DOWN | EVENT_MASK_KEY_UP | EVENT_MASK_FLAGS_CHANGED)));
	assert(!event->scroll == (event->type != EVENT_MASK_SCROLL_WHEEL));
	return true;
}

static bool SDLCALL swallow_event(const MonitoredEvent *event, void *userdata) {
	(void)event;
	(*(int *)userdata)++;
	return false;
}

static bool SDLCALL remove_itself(const MonitoredEvent *event, void *userdata) {
	(void)event;
	(void)userdata;
	event_remove_monitor(own_monitor);
	return true;
}

static bool SDLCALL destroy_root(const MonitoredEvent *event, void *userdata) {
	(void)userdata;
	view_destroy(event->root);
	return true;
}

static bool events_are(const char *expected) {
	bool same = SDL_strcmp(monitor_log, expected) == 0;
	if (!same) printf("事件 %s，应为 %s\n", monitor_log, expected);
	*monitor_log = '\0';
	return same;
}

static void test_event_monitor(void) {
	View root;
	Button button;
	TextField field;
	int clicks = 0, swallowed = 0;
	init_box(&root, 300, 200);
	button_init(&button, "OK");
	button_set_action(&button, count_click, &clicks, NULL);
	view_add_subview(&root, &button.base);
	text_field_init(&field, "");
	view_add_subview(&root, &field.base);
	view_layout(&root);
	float x = button.base.x + 5, y = button.base.y + 5;

	EventMonitor *all = event_add_local_monitor(EVENT_MASK_ANY, log_event, "a", NULL);
	EventMonitor *presses = event_add_local_monitor(EVENT_MASK_MOUSE_DOWN | EVENT_MASK_KEY_DOWN, log_event, "p", NULL);
	assert(!event_add_local_monitor(EVENT_MASK_ANY, NULL, NULL, NULL));
	send_mouse(&root, SDL_EVENT_MOUSE_MOTION, x, y);
	click_at(&root, x, y);
	send_other_button(&root, SDL_BUTTON_RIGHT, 5, 190, true);
	send_other_button(&root, SDL_BUTTON_RIGHT, 5, 190, false);
	send_other_button(&root, SDL_BUTTON_X1, 5, 190, true);
	send_held_motion(&root, SDL_BUTTON_X1MASK, 6, 190);
	send_other_button(&root, SDL_BUTTON_X1, 6, 190, false);
	assert(events_are("a6 a0 p0 a1 a2 p2 a3 a4 p4 a7 a5 ") && clicks == 1);
	send_key_event(&root, SDLK_A, 0, true, false);
	send_key_event(&root, SDLK_A, 0, false, false);
	send_key_event(&root, SDLK_LSHIFT, SDL_KMOD_LSHIFT, true, false);
	assert(events_are("a12 p12 a13 a14 "));
#ifndef SDL_PLATFORM_APPLE
	view_handle_event(&root, &(SDL_Event){.wheel = {.type = SDL_EVENT_MOUSE_WHEEL, .y = 1}});
	assert(events_are("a8 "));
#endif
	event_remove_monitor(presses);
	event_remove_monitor(NULL);

	// 返回 false 时不再处理，也不交给之后添加的。
	EventMonitor *blocker = event_add_local_monitor(EVENT_MASK_LEFT_MOUSE_DOWN | EVENT_MASK_KEY_DOWN, swallow_event, &swallowed, NULL);
	EventMonitor *last = event_add_local_monitor(EVENT_MASK_ANY, log_event, "z", NULL);
	click_at(&root, x, y);
	assert(clicks == 1 && swallowed == 1 && !button.pressed && events_are("a0 a1 z1 "));
	// 按键对应的文字也不输入，松开之后恢复。
	view_become_first_responder(&field.base);
	send_key_event(&root, SDLK_B, 0, true, false);
	view_send_text(&root, "b");
	view_send_marked_text(&root, "b", 0, 1);
	assert(!field.length && !field.mark_length);
	send_key_event(&root, SDLK_B, 0, false, false);
	view_send_text(&root, "🙂"); // 如从表情面板输入
	assert(!SDL_strcmp(field.text, "🙂"));
	event_remove_monitor(blocker);
	send_key_event(&root, SDLK_B, 0, true, false);
	view_send_text(&root, "b");
	assert(!SDL_strcmp(field.text, "🙂b"));
	*monitor_log = '\0';

	// 菜单打开时由菜单处理。
	Menu *menu = menu_create();
	menu_add_item(menu, "Open", NULL, 0);
	root.menu = menu;
	menu_right_click(&root, 5, 190);
	*monitor_log = '\0';
	send_mouse(&root, SDL_EVENT_MOUSE_MOTION, 50, 50);
	assert(menu->is_open && events_are(""));
	menu_cancel_tracking();

	// 可以在里面移除自己、销毁窗口的内容。
	own_monitor = event_add_local_monitor(EVENT_MASK_LEFT_MOUSE_DOWN, remove_itself, NULL, NULL);
	click_at(&root, x, y);
	click_at(&root, x, y);
	assert(clicks == 3);
	event_remove_monitor(all);
	event_remove_monitor(last);
	EventMonitor *closer = event_add_local_monitor(EVENT_MASK_LEFT_MOUSE_DOWN | EVENT_MASK_KEY_DOWN, destroy_root, NULL, NULL);
	send_mouse(&root, SDL_EVENT_MOUSE_BUTTON_DOWN, x, y);
	assert(!root.first_child && clicks == 3);
	init_box(&root, 100, 100);
	send_key_event(&root, SDLK_A, 0, true, false);
	event_remove_monitor(closer);
	view_destroy(&root);
	menu_destroy(menu);
	*monitor_log = '\0';
	printf("PASS: %s\n", __func__);
}

// MARK: ---用键盘打开菜单---
static struct { Menu *menu; const View *view; SDL_FPoint point; int count, key_count; bool key_handled; } presented;

static void SDLCALL record_present(Menu *menu, View *view, SDL_FPoint point) {
	presented.menu = menu;
	presented.view = view;
	presented.point = point;
	presented.count += menu != NULL;
}

static bool SDLCALL record_menu_key(View *view, const KeyPress *press) {
	(void)view;
	(void)press;
	presented.key_count++;
	return presented.key_handled;
}

static bool presented_at(const View *view, float x, float y) {
	bool same = presented.view == view && is_close(presented.point.x, x, 0.01f) && is_close(presented.point.y, y, 0.01f);
	if (!same) printf("菜单在 (%g, %g)，应在 (%g, %g)\n", (double)presented.point.x, (double)presented.point.y, (double)x, (double)y);
	SDL_zero(presented);
	return same;
}

// 位置由 NSView 的 showContextMenuForSelection: 得到。
static void test_context_menu_key(void) {
	static const ViewResponder keys = {.context_menu_key_down = record_menu_key};
	View root;
	Button button;
	TextField field;
	TableView table;
	Renderer renderer = {0};
	init_box(&root, 300, 300);
	button_init(&button, "OK");
	button.base.focus_rule = FOCUS_ALWAYS;
	view_add_subview(&root, &button.base);
	text_field_init(&field, "hello world");
	view_add_subview(&root, &field.base);
	table_view_init(&table);
	table.row_count = count_five;
	table.cell_for_row = create_plain_cell;
	table.row_height = 30;
	table.base.sizing_rule_horizontal = table.base.sizing_rule_vertical = SIZING_RULE_FIXED;
	table.base.width = 200;
	table.base.height = 100;
	view_add_subview(&root, &table.base);
	view_layout(&root);
	view_prepare_draw(&root, &renderer);
	Menu *outer = menu_create(), *rows = menu_create();
	field.base.responder->menu_for_location(&field.base, (SDL_FPoint){field.base.x, field.base.y}); // 第一次使用时才创建，会换掉下面的
	view_end_editing(&root);
	view_set_menu_presenter(record_present);
	SDL_zero(presented);

	// 没有第一响应者，或者都没有菜单时不弹出。
	assert(!view_show_context_menu_for_selection(NULL) && !view_show_context_menu_for_selection(&button.base) && !presented.count);
	root.menu = outer;
	assert(view_show_context_menu_for_selection(&button.base) && presented.menu == outer && presented_at(&root, 150, 150));
	button.base.menu = rows;
	assert(view_show_context_menu_for_selection(&button.base) && presented.menu == rows);
	assert(presented_at(&button.base, SDL_floorf(button.base.x + button.base.width / 2), SDL_floorf(button.base.y + button.base.height / 2)));

	// 列表显示在选中的一行下面，没有选中时由外层弹出。
	table.base.menu = rows;
	assert(view_show_context_menu_for_selection(&table.base) && presented.menu == outer && presented_at(&root, 150, 150));
	table_view_select(&table, 2);
	scroll_view_scroll_to(&table.scroll, 0, 20);
	view_prepare_draw(&root, &renderer);
	assert(view_show_context_menu_for_selection(&table.base) && table.clicked_row == 2 && presented_at(&table.base, table.base.x, table.base.y + 90 - 20 + 5));

	// 输入框在光标旁边，选中较宽的文字时在它下面，并且保留选择。
	view_become_first_responder(&field.base);
	text_field_select(&field, 0, 0);
	assert(view_show_context_menu_for_selection(&field.base) && presented.view == &field.base && presented.point.y < field.base.y + field.base.height / 2);
	text_field_select(&field, 0, 11);
	assert(view_show_context_menu_for_selection(&field.base) && field.anchor == 0 && field.caret == 11);
	assert(presented.point.x == field.base.x + field.base.padding.left && presented.point.y > field.base.y + field.base.height / 2 + 5);

#ifndef SDL_PLATFORM_APPLE
	// macOS 由系统认出快捷键，需要真正的窗口。
	SDL_zero(presented);
	root.responder = &keys;
	presented.key_handled = true;
	send_key_event(&root, SDLK_APPLICATION, 0, true, false);
	assert(presented.key_count == 1 && !presented.count);
	presented.key_handled = false;
	send_key_event(&root, SDLK_F10, SDL_KMOD_LSHIFT, true, false);
	assert(presented.key_count == 2 && presented.count == 1);
	send_key_event(&root, SDLK_F10, 0, true, false);
	send_key_event(&root, SDLK_F10, SDL_KMOD_LSHIFT, true, true); // 按住不放时只弹出一次
	assert(presented.key_count == 3 && presented.count == 1);
	root.responder = NULL;
#else
	(void)keys;
#endif
	SDL_zero(presented);
	view_destroy(&root);
	menu_destroy(outer);
	menu_destroy(rows);
	menu_destroy(menu_create()); // 恢复原来的菜单
	renderer_deinit(&renderer);
	printf("PASS: %s\n", __func__);
}

// MARK: ---指针---
static void test_custom_cursor(void) {
	bool started = start_dummy_video();
	SDL_Surface *image = SDL_CreateSurface(64, 64, SDL_PIXELFORMAT_RGBA32);
	assert(image && cursor_create(NULL, 1, (SDL_FPoint){0}) == SDL_SYSTEM_CURSOR_DEFAULT);
	SDL_FillSurfaceRect(image, NULL, SDL_MapSurfaceRGBA(image, 255, 0, 0, 255));
	SDL_SystemCursor first = cursor_create(image, 2, (SDL_FPoint){16, 16}), second = cursor_create(image, 1, (SDL_FPoint){500, -5});
	assert((int)first == (int)SDL_SYSTEM_CURSOR_COUNT && (int)second == (int)first + 1);
	SDL_DestroySurface(image); // 已经复制

	View root, a;
	TextField field;
	Uint64 next;
	init_box(&root, 200, 200);
	init_box(&a, 200, 100);
	a.cursor = first;
	view_add_subview(&root, &a);
	text_field_init(&field, "");
	view_add_subview(&root, &field.base);
	view_layout(&root);
	send_mouse(&root, SDL_EVENT_MOUSE_MOTION, 50, 50);
	view_update(&root, 1, &next);
	assert(cursor_is_shown(first) && !view_needs_pointer_update(&root));
	// 正在显示时释放，恢复为箭头。编号可以重复使用。
	cursor_destroy(first);
	assert(cursor_is_shown(SDL_SYSTEM_CURSOR_DEFAULT));
	view_update(&root, 2, &next);
	assert(!view_needs_pointer_update(&root)); // 还在使用已经释放的，显示为箭头
	a.cursor = SDL_SYSTEM_CURSOR_DEFAULT;
	cursor_destroy(second);
	cursor_destroy(second);
	cursor_destroy(SDL_SYSTEM_CURSOR_POINTER);

	// 打字时隐藏，移动鼠标后显示。快捷键不隐藏。
	if (started) {
		view_become_first_responder(&field.base);
		send_key(&root, SDLK_C, TEST_COMMAND, false);
		assert(SDL_CursorVisible());
		send_key(&root, SDLK_A, 0, false);
		assert(!SDL_CursorVisible());
		send_mouse(&root, SDL_EVENT_MOUSE_MOTION, 50, 50); // 位置没有变
		assert(!SDL_CursorVisible());
		send_mouse(&root, SDL_EVENT_MOUSE_MOTION, 51, 50);
		assert(SDL_CursorVisible());
		SDL_HideCursor(); // 应用自己隐藏的不受影响
		send_key(&root, SDLK_A, 0, false);
		send_mouse(&root, SDL_EVENT_MOUSE_MOTION, 52, 50);
		assert(!SDL_CursorVisible());
		SDL_ShowCursor();
	}
	send_mouse(&root, SDL_EVENT_MOUSE_MOTION, -10, -10);
	view_destroy(&root);
	if (started) SDL_QuitSubSystem(SDL_INIT_VIDEO);
	printf("PASS: %s\n", __func__);
}
