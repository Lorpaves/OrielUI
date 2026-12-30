#pragma once
#include "test_key_release.h"

static void send_other_button(View *root, Uint8 button, float x, float y, bool down) {
	view_handle_event(root, &(SDL_Event){.button = {
		.type = down ? SDL_EVENT_MOUSE_BUTTON_DOWN : SDL_EVENT_MOUSE_BUTTON_UP, .button = button, .clicks = 1, .x = x, .y = y
	}});
}

static void send_held_motion(View *root, SDL_MouseButtonFlags held, float x, float y) {
	view_handle_event(root, &(SDL_Event){.motion = {.type = SDL_EVENT_MOUSE_MOTION, .state = held, .x = x, .y = y}});
}

static Uint8 received_button;

static bool SDLCALL accept_other(View *view, Touch *touch) {
	received_button = touch->button;
	return accept_touch(view, touch);
}

static void SDLCALL record_other_pan(GestureRecognizer *pan) {
	record_pan(pan);
	static const DraggingSource source = {.within_application = DRAG_OPERATION_MOVE};
	if (pan->state == GESTURE_BEGAN) drag_begun = view_begin_dragging_session(pan->view, &(DraggingItem){.text = "中键"}, 1, &source);
}

static void test_other_buttons(void) {
	static const ViewResponder right = {
		.touch_began = accept_touch, .right_touch_began = accept_other, .touch_moved = log_moved, .touch_ended = log_ended, .touch_cancelled = log_cancelled
	};
	static const ViewResponder others = {.other_touch_began = accept_other, .touch_moved = log_moved, .touch_ended = log_ended, .touch_cancelled = log_cancelled};
	View root, a, b, c;
	init_colored_box(&root, 300, 300);
	init_hover_box(&a, 'a', 200, 200);
	init_hover_box(&b, 'b', 100, 100);
	init_hover_box(&c, 'c', 200, 100);
	view_add_subview(&root, &a);
	view_add_subview(&a, &b);
	view_add_subview(&root, &c);
	a.responder = &right;
	c.responder = &others;
	view_layout(&root);
	touch_log[0] = '\0';

	// 从里到外查找，按住时一直由它响应。其他键不处理，指针仍然是悬停。
	send_other_button(&root, SDL_BUTTON_RIGHT, 10, 10, true);
	send_held_motion(&root, SDL_BUTTON_RMASK, 10, 250);
	send_other_button(&root, SDL_BUTTON_RIGHT, 10, 250, false);
	assert(logged("ab am ae ") && received_button == SDL_BUTTON_RIGHT);
	hover_log[0] = '\0';
	send_other_button(&root, SDL_BUTTON_MIDDLE, 10, 10, true);
	send_held_motion(&root, SDL_BUTTON_MMASK, 150, 150);
	send_other_button(&root, SDL_BUTTON_MIDDLE, 150, 150, false);
	assert(logged("") && a.hovered && !b.hovered);
	for (Uint8 button = SDL_BUTTON_MIDDLE; button <= SDL_BUTTON_X2; button++) {
		if (button == SDL_BUTTON_RIGHT) continue;
		send_other_button(&root, button, 10, 250, true);
		assert(received_button == button);
		send_held_motion(&root, SDL_BUTTON_MASK(button), 20, 250);
		send_other_button(&root, button, 20, 250, false);
		assert(logged("cb cm ce "));
	}
	send_other_button(&root, SDL_BUTTON_RIGHT, 10, 250, true);
	send_other_button(&root, SDL_BUTTON_RIGHT, 10, 250, false);
	assert(logged("")); // c 只响应中键和侧键

	// 按住一个键时不响应其他键，没有收到松开时取消。
	send_mouse(&root, SDL_EVENT_MOUSE_BUTTON_DOWN, 10, 10);
	send_other_button(&root, SDL_BUTTON_RIGHT, 10, 10, true);
	send_other_button(&root, SDL_BUTTON_RIGHT, 10, 10, false);
	send_mouse(&root, SDL_EVENT_MOUSE_BUTTON_UP, 10, 10);
	assert(logged("ab ae "));
	send_other_button(&root, SDL_BUTTON_RIGHT, 10, 10, true);
	send_held_motion(&root, SDL_BUTTON_LMASK, 12, 10);
	assert(logged("ab ac "));

	// 右键与菜单：最里面的响应。
	Menu *outer = menu_create(), *inner = menu_create();
	menu_add_item(outer, "outer", NULL, 0);
	menu_add_item(inner, "inner", NULL, 0);
	root.menu = outer;
	menu_right_click(&root, 150, 150);
	assert(logged("ab ae ") && !outer->is_open);
	menu_right_click(&root, 10, 250);
	assert(logged("") && outer->is_open);
	send_other_button(&root, SDL_BUTTON_MIDDLE, 10, 250, true); // 菜单打开时，下面的视图不响应
	send_other_button(&root, SDL_BUTTON_MIDDLE, 10, 250, false);
	assert(logged("") && outer->is_open);
	menu_cancel_tracking();
	b.menu = inner;
	menu_right_click(&root, 10, 10);
	assert(logged("") && inner->is_open);
	menu_cancel_tracking();

	// 手势默认只响应左键。用其他键时不能拖出。
	GestureRecognizer *pan = view_add_pan_gesture(&c, record_other_pan);
	c.responder = NULL;
	pan->button_mask = SDL_BUTTON_MMASK;
	drag_begun = true;
	send_other_button(&root, SDL_BUTTON_MIDDLE, 10, 250, true);
	send_held_motion(&root, SDL_BUTTON_MMASK, 30, 250);
	assert(logged("cB ") && pan->translation.x == 20 && !drag_begun);
	send_other_button(&root, SDL_BUTTON_MIDDLE, 30, 250, false);
	assert(logged("cE "));
	send_mouse(&root, SDL_EVENT_MOUSE_BUTTON_DOWN, 10, 250);
	send_mouse(&root, SDL_EVENT_MOUSE_MOTION, 30, 250);
	send_mouse(&root, SDL_EVENT_MOUSE_BUTTON_UP, 30, 250);
	assert(logged(""));
	int taps = 0;
	GestureRecognizer *tap = view_add_tap_gesture(&c, count_tap), *press = view_add_press_gesture(&c, record_gesture);
	tap->userdata = &taps;
	tap->button_mask = SDL_BUTTON_RMASK | SDL_BUTTON_X1MASK;
	press->button_mask = SDL_BUTTON_X2MASK;
	menu_right_click(&root, 10, 250);
	assert(taps == 1 && !outer->is_open); // 比外层的菜单优先
	send_other_button(&root, SDL_BUTTON_X1, 10, 250, true);
	send_other_button(&root, SDL_BUTTON_X1, 10, 250, false);
	click_at(&root, 10, 250);
	assert(taps == 2);
	SDL_zero(seen);
	send_other_button(&root, SDL_BUTTON_X2, 10, 250, true);
	hold(&root, 0.3);
	send_other_button(&root, SDL_BUTTON_X2, 10, 250, false);
	assert(calls_are("BE") && taps == 2);
	view_destroy(&root);
	menu_destroy(outer);
	menu_destroy(inner);
	printf("PASS: %s\n", __func__);
}

static View *SDLCALL create_first_mouse_cell(TableView *table, int row) {
	(void)table;
	View *cell = view_create();
	if (row == 1) view_add_tap_gesture(cell, count_tap);
	return cell;
}

// 窗口没有激活时，默认只激活窗口。控件的结果与 AppKit 的 acceptsFirstMouse: 相同。
static void test_first_mouse(void) {
	static const ViewResponder accepts = {.accepts_first_mouse = view_always_accepts_first_mouse};
	View root, card, plain;
	Button button;
	TextField field;
	TableView table;
	ScrollView scroll;
	GlassEffectView glass;
	Renderer renderer = {0};
	init_box(&root, 200, 500);
	init_box(&card, 100, 40);
	init_box(&plain, 20, 20);
	view_add_subview(&root, &card);
	view_add_subview(&card, &plain);
	button_init(&button, "OK");
	view_add_subview(&root, &button.base);
	text_field_init(&field, "text");
	view_add_subview(&root, &field.base);
	table_view_init(&table);
	table.row_count = count_five;
	table.cell_for_row = create_first_mouse_cell;
	table.row_height = 30;
	scroll_view_init(&scroll);
	View *lists[] = {&table.base, &scroll.base};
	for (int i = 0; i < 2; i++) {
		lists[i]->sizing_rule_horizontal = lists[i]->sizing_rule_vertical = SIZING_RULE_FIXED;
		lists[i]->width = lists[i]->height = 100;
		view_add_subview(&root, lists[i]);
	}
	glass_effect_view_init(&glass);
	glass.base.sizing_rule_horizontal = glass.base.sizing_rule_vertical = SIZING_RULE_FIXED;
	glass.base.width = glass.base.height = 50;
	view_add_subview(&root, &glass.base);
	view_layout(&root);
	view_prepare_draw(&root, &renderer);

	const struct { const View *view; float x, y; bool accepted; } points[] = {
		{&root, 150, 490, false}, {&card, 5, 5, false}, {&card, 50, 20, false}, {&button.base, button.base.width / 2, button.base.height / 2, true}, // 按钮里的文字
		{&field.base, 10, 10, true}, {&table.base, 50, 10, true}, {&table.base, 50, 40, false}, // 行中有自己的点击手势
		{&scroll.base, 50, 50, false}, {&glass.base, 25, 25, false}
	};
	for (size_t i = 0; i < SDL_arraysize(points); i++) {
		SDL_FPoint point = {points[i].view->x + points[i].x, points[i].view->y + points[i].y};
		assert(view_accepts_first_mouse(&root, point) == points[i].accepted);
	}
	// 自己决定。里面没有响应点击的视图时，询问外层。
	view_add_tap_gesture(&card, count_tap);
	assert(!view_accepts_first_mouse(&root, (SDL_FPoint){card.x + 5, card.y + 5}));
	card.responder = &accepts;
	assert(view_accepts_first_mouse(&root, (SDL_FPoint){card.x + 5, card.y + 5}));
	view_add_tap_gesture(&plain, count_tap);
	assert(!view_accepts_first_mouse(&root, (SDL_FPoint){card.x + 5, card.y + 5}));
	view_destroy(&root);
	renderer_deinit(&renderer);
	printf("PASS: %s\n", __func__);
}

// 使用虚拟的视频驱动，不会显示窗口，也不改变指针。返回是否需要 stop_dummy_video，已经使用其他驱动时不改变。
static bool start_dummy_video(void) {
	if (SDL_WasInit(SDL_INIT_VIDEO)) return false;
	SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "dummy");
	bool started = SDL_InitSubSystem(SDL_INIT_VIDEO);
	SDL_ResetHint(SDL_HINT_VIDEO_DRIVER);
	return started;
}

static int cursor_calls;

static SDL_SystemCursor SDLCALL count_cursor(View *view, SDL_FPoint location) {
	(void)location;
	cursor_calls++;
	return view->cursor;
}

// 指针不动，下面的内容改变时，指针的形状也更新。
static void test_cursor_update(void) {
	static const ViewResponder responder = {.cursor_for_location = count_cursor, .touch_began = accept_touch};
	bool started = start_dummy_video();
	View root, a, b;
	Renderer renderer = {0};
	Uint64 next;
	init_box(&root, 200, 200);
	init_box(&a, 200, 200);
	init_box(&b, 200, 200);
	a.responder = b.responder = &responder;
	a.cursor = SDL_SYSTEM_CURSOR_POINTER;
	b.cursor = SDL_SYSTEM_CURSOR_TEXT;
	view_add_subview(&root, &a);
	view_add_subview(&root, &b);
	view_layout(&root);
	send_mouse(&root, SDL_EVENT_MOUSE_MOTION, 50, 50);
	view_update(&root, 1, &next);
	assert(cursor_calls && !view_needs_pointer_update(&root));

	// 滚动之后，下一次更新时改变。绘制之后会要求再更新一次。
	root.bounds_origin.y = 200;
	assert(view_needs_pointer_update(&root));
	view_prepare_draw(&root, &renderer);
	assert(renderer.animating);
	view_update(&root, 2, &next);
	assert(!view_needs_pointer_update(&root) && b.hovered);
	// 同一个视图改变了形状。
	b.cursor = SDL_SYSTEM_CURSOR_MOVE;
	if (started) assert(view_needs_pointer_update(&root));
	view_update(&root, 3, &next);
	assert(!view_needs_pointer_update(&root));
	// 按住时保持不变，在别的视图上松开后更新。
	root.bounds_origin.y = 100;
	view_update(&root, 4, &next);
	send_mouse(&root, SDL_EVENT_MOUSE_BUTTON_DOWN, 50, 50);
	send_mouse(&root, SDL_EVENT_MOUSE_MOTION, 50, 150);
	view_update(&root, 5, &next);
	assert(!view_needs_pointer_update(&root) && a.hovered);
	send_mouse(&root, SDL_EVENT_MOUSE_BUTTON_UP, 50, 150);
	assert(view_needs_pointer_update(&root));
	view_update(&root, 6, &next);
	assert(!view_needs_pointer_update(&root) && b.hovered);
	send_mouse(&root, SDL_EVENT_MOUSE_MOTION, -10, -10);
	touch_log[0] = '\0';
	view_destroy(&root);
	renderer_deinit(&renderer);
	if (started) SDL_QuitSubSystem(SDL_INIT_VIDEO);
	printf("PASS: %s\n", __func__);
}
