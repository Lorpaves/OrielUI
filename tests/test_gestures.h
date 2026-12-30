#pragma once
#include "View/ViewInternal.h"
#include "test_reorder.h"

// 记录收到的手势，如 "B" 开始、"C" 变化、"E" 结束、"X" 取消，点击为 "T"。
typedef struct GestureRecord {
	char calls[32];
	const View *view;
	SDL_FPoint location, translation;
	float magnification, rotation;
} GestureRecord;

static GestureRecord seen;

static void add_call(char call) {
	size_t length = SDL_strlen(seen.calls);
	if (length + 1 < sizeof seen.calls) SDL_strlcpy(seen.calls + length, (char[]){call, 0}, 2);
}

static void SDLCALL record_gesture(GestureRecognizer *gesture) {
	add_call(gesture->type == GESTURE_TAP ? 'T' : "BCEX"[gesture->state]);
	seen.view = gesture->view;
	seen.location = gesture->location;
	seen.translation = gesture->translation;
	if (gesture->type == GESTURE_MAGNIFICATION) seen.magnification = gesture->magnification;
	if (gesture->type == GESTURE_ROTATION) seen.rotation = gesture->rotation;
}

static bool calls_are(const char *expected) {
	bool same = SDL_strcmp(seen.calls, expected) == 0;
	if (!same) printf("收到 %s，应为 %s\n", seen.calls, expected);
	SDL_zero(seen.calls);
	return same;
}

// 按住 seconds 秒，返回之后需要在多少秒后更新，没有时小于 0。
static double hold(View *root, double seconds) {
	Uint64 next, start = SDL_NS_PER_SECOND * 3;
	view_update(root, start, &next);
	view_update(root, start + (Uint64)(seconds * SDL_NS_PER_SECOND), &next);
	return next == VIEW_UPDATE_NEVER ? -1 : ((double)next - (double)start) / SDL_NS_PER_SECOND;
}

static char touch_calls[16];

static bool SDLCALL note_touch(View *view, Touch *touch) {
	(void)view;
	(void)touch;
	SDL_strlcat(touch_calls, "b", sizeof touch_calls);
	return true;
}

static void SDLCALL note_end(View *view, Touch *touch) {
	(void)view;
	(void)touch;
	SDL_strlcat(touch_calls, "e", sizeof touch_calls);
}

static void SDLCALL note_cancel(View *view, Touch *touch) {
	(void)view;
	(void)touch;
	SDL_strlcat(touch_calls, "x", sizeof touch_calls);
}

static void SDLCALL drag_on_press(GestureRecognizer *press) {
	record_gesture(press);
	if (press->state != GESTURE_BEGAN) return;
	static const DraggingSource source = {.within_application = DRAG_OPERATION_MOVE};
	drag_begun = view_begin_dragging_session(press->view, &(DraggingItem){.text = "长按"}, 1, &source);
}

static void SDLCALL destroy_on_press(GestureRecognizer *press) {
	view_destroy(press->view);
}

static void test_press_gesture(void) {
	View root, card;
	init_colored_box(&root, 200, 200);
	init_colored_box(&card, 100, 100);
	view_add_subview(&root, &card);
	view_layout(&root);
	SDL_zero(seen);
	GestureRecognizer *press = view_add_press_gesture(&card, record_gesture);
	view_add_tap_gesture(&card, record_gesture);
	view_add_pan_gesture(&card, record_gesture);

	// 很快松开时仍然是点击。
	send_mouse(&root, SDL_EVENT_MOUSE_BUTTON_DOWN, 50, 50);
	double wake = hold(&root, 0.2);
	assert(is_close((float)wake, 0.25f, 1e-4f) && calls_are(""));
	send_mouse(&root, SDL_EVENT_MOUSE_BUTTON_UP, 50, 50);
	assert(calls_are("T"));
	// 达到时间时开始，之后移动和松开都属于它，不再算点击或拖动。
	send_mouse(&root, SDL_EVENT_MOUSE_BUTTON_DOWN, 50, 50);
	send_mouse(&root, SDL_EVENT_MOUSE_MOTION, 53, 50);
	hold(&root, 0.26);
	assert(calls_are("B") && seen.view == &card && seen.location.x == 53);
	send_mouse(&root, SDL_EVENT_MOUSE_MOTION, 90, 70);
	assert(calls_are("C") && seen.translation.x == 40 && seen.translation.y == 20);
	send_mouse(&root, SDL_EVENT_MOUSE_BUTTON_UP, 90, 70);
	assert(calls_are("E"));
	// 开始之前移动得太远，改为拖动。
	send_mouse(&root, SDL_EVENT_MOUSE_BUTTON_DOWN, 50, 50);
	send_mouse(&root, SDL_EVENT_MOUSE_MOTION, 56, 50);
	wake = hold(&root, 1);
	assert(calls_are("B") && wake < 0);
	send_mouse(&root, SDL_EVENT_MOUSE_BUTTON_UP, 56, 50);
	assert(calls_are("E"));
	// 自己设置时间和距离。按住时关闭后不再开始。
	press->minimum_press_duration = 1;
	press->allowable_movement = 30;
	send_mouse(&root, SDL_EVENT_MOUSE_BUTTON_DOWN, 50, 50);
	hold(&root, 0.9);
	assert(calls_are(""));
	press->enabled = false;
	hold(&root, 2);
	assert(calls_are(""));
	send_mouse(&root, SDL_EVENT_MOUSE_BUTTON_UP, 50, 50);
	press->enabled = true;
	press->minimum_press_duration = 0.25f;
	assert(calls_are("T"));
	// 从窗口中移除时取消。
	send_mouse(&root, SDL_EVENT_MOUSE_BUTTON_DOWN, 50, 50);
	hold(&root, 0.3);
	view_remove_subview(&root, &card);
	send_mouse(&root, SDL_EVENT_MOUSE_MOTION, 51, 50);
	assert(calls_are("BX"));
	send_mouse(&root, SDL_EVENT_MOUSE_BUTTON_UP, 51, 50);
	view_add_subview(&root, &card);
	view_layout(&root);

	// 开始时取消 view 自己的响应，按钮等子视图优先。
	static const ViewResponder touches = {.touch_began = note_touch, .touch_ended = note_end, .touch_cancelled = note_cancel};
	card.responder = &touches;
	send_mouse(&root, SDL_EVENT_MOUSE_BUTTON_DOWN, 50, 50);
	hold(&root, 0.3);
	send_mouse(&root, SDL_EVENT_MOUSE_BUTTON_UP, 50, 50);
	assert(calls_are("BE") && SDL_strcmp(touch_calls, "bx") == 0);
	card.responder = NULL;
	Button button;
	button_init(&button, "OK");
	view_add_subview(&card, &button.base);
	view_layout(&root);
	send_mouse(&root, SDL_EVENT_MOUSE_BUTTON_DOWN, 10, 10);
	hold(&root, 1);
	send_mouse(&root, SDL_EVENT_MOUSE_BUTTON_UP, 10, 10);
	assert(calls_are(""));

	// 长按后拖出，不需要先移动。
	press->action = drag_on_press;
	drag_begun = false;
	send_mouse(&root, SDL_EVENT_MOUSE_BUTTON_DOWN, 90, 90);
	hold(&root, 0.3);
	assert(drag_begun && view_is_dragging() && calls_are("B"));
	send_mouse(&root, SDL_EVENT_MOUSE_BUTTON_UP, 90, 90);
	assert(calls_are("") && !view_is_dragging());
	finish_drag(&root);

	// 回调中销毁。
	press->action = destroy_on_press;
	send_mouse(&root, SDL_EVENT_MOUSE_BUTTON_DOWN, 90, 90);
	hold(&root, 0.3);
	assert(!root.first_child);
	send_mouse(&root, SDL_EVENT_MOUSE_BUTTON_UP, 90, 90);
	view_destroy(&root);
	printf("PASS: %s\n", __func__);
}

// 行有长按手势时，仍然可以点击选择和拖动排序。
static void test_press_in_table(void) {
	SortStage stage;
	sort_stage_init(&stage, 30, NULL);
	TableView *table = &stage.table;
	View *root = &table->base;
	SDL_zero(seen);
	for (int row = 0; row < 5; row++) view_add_press_gesture(table_view_get_cell(table, row), record_gesture);
	send_mouse(root, SDL_EVENT_MOUSE_BUTTON_DOWN, 50, 30);
	send_mouse(root, SDL_EVENT_MOUSE_BUTTON_UP, 50, 30);
	assert(table->selected_row == 1 && calls_are(""));
	send_mouse(root, SDL_EVENT_MOUSE_BUTTON_DOWN, 50, 50);
	hold(root, 0.3);
	assert(calls_are("B") && seen.view == table_view_get_cell(table, 2));
	send_mouse(root, SDL_EVENT_MOUSE_BUTTON_UP, 50, 50);
	assert(calls_are("E"));

	table->dragging = &sorting;
	send_mouse(root, SDL_EVENT_MOUSE_BUTTON_DOWN, 50, 10);
	hold(root, 0.3); // 长按之后松开不再选择
	send_mouse(root, SDL_EVENT_MOUSE_BUTTON_UP, 50, 10);
	assert(calls_are("BE") && table->selected_row == 2);
	send_mouse(root, SDL_EVENT_MOUSE_BUTTON_DOWN, 50, 10);
	send_mouse(root, SDL_EVENT_MOUSE_MOTION, 56, 30);
	assert(view_is_dragging() && order_is(&stage, "1 _ 2 3 4"));
	hold(root, 0.5);
	send_mouse(root, SDL_EVENT_MOUSE_BUTTON_UP, 56, 30);
	finish_drag(root);
	assert(calls_are("") && order_is(&stage, "1 0 2 3 4"));
	view_destroy(root);
	printf("PASS: %s\n", __func__);
}

static void send_pinch(View *root, bool rotates, TouchpadPhase phase, float x, float y, float change) {
	drain_display(root); // 记住窗口正在使用的 root
	static float totals[2];
	totals[rotates] = (phase == TOUCHPAD_PHASE_BEGAN ? 0 : totals[rotates]) + change;
	view_send_touchpad(root, &(TouchpadGesture){.type = rotates ? TOUCHPAD_ROTATE : TOUCHPAD_MAGNIFY, .phase = phase, .x = x, .y = y, .change = change, .total = totals[rotates]});
}

static void test_touchpad_gestures(void) {
	View root, card, inner;
	init_colored_box(&root, 200, 200);
	init_colored_box(&card, 100, 100);
	init_colored_box(&inner, 40, 40);
	view_add_subview(&root, &card);
	view_add_subview(&card, &inner);
	view_layout(&root);
	SDL_zero(seen);
	view_add_magnification_gesture(&card, record_gesture);
	view_add_rotation_gesture(&card, record_gesture);
	view_add_rotation_gesture(&inner, record_gesture);

	// 数值从 0 开始累加。只有 inner 响应它上面的旋转，缩放由外层响应。
	send_pinch(&root, false, TOUCHPAD_PHASE_BEGAN, 20, 20, 0);
	assert(calls_are("B") && seen.view == &card && seen.magnification == 0);
	send_pinch(&root, false, TOUCHPAD_PHASE_CHANGED, 20, 20, 0.25f);
	send_pinch(&root, true, TOUCHPAD_PHASE_BEGAN, 20, 20, 0);
	assert(calls_are("CB") && seen.view == &inner && is_close(seen.magnification, 0.25f, 1e-5f));
	send_pinch(&root, true, TOUCHPAD_PHASE_CHANGED, 20, 20, 30);
	send_pinch(&root, false, TOUCHPAD_PHASE_CHANGED, 150, 150, -0.5f); // 指针移到外面后仍由原来的视图响应
	assert(calls_are("CC") && seen.view == &card && is_close(seen.magnification, -0.25f, 1e-5f) && seen.rotation == 30);
	send_pinch(&root, false, TOUCHPAD_PHASE_ENDED, 150, 150, 0);
	send_pinch(&root, true, TOUCHPAD_PHASE_CANCELLED, 150, 150, 0);
	assert(calls_are("EX"));
	send_pinch(&root, true, TOUCHPAD_PHASE_CHANGED, 20, 20, 5);
	assert(calls_are(""));

	// 应用自己的事件不会当成手势，即使编号相同。
	for (Uint32 type = SDL_EVENT_USER; type < SDL_EVENT_USER + 8; type++) view_handle_event(&root, &(SDL_Event){.user = {.type = type}});
	assert(calls_are(""));

	// 按下的过程不受影响，外面没有手势时忽略。
	send_pinch(&root, false, TOUCHPAD_PHASE_BEGAN, 150, 150, 0);
	send_pinch(&root, false, TOUCHPAD_PHASE_CHANGED, 50, 50, 1);
	send_pinch(&root, false, TOUCHPAD_PHASE_ENDED, 50, 50, 0);
	assert(calls_are(""));
	// 上一次没有收到结束时先取消。途中销毁后不再发送。
	send_pinch(&root, true, TOUCHPAD_PHASE_BEGAN, 20, 20, 0);
	send_pinch(&root, true, TOUCHPAD_PHASE_BEGAN, 80, 80, 0);
	assert(calls_are("BXB") && seen.view == &card);
	view_destroy(&card);
	send_pinch(&root, true, TOUCHPAD_PHASE_CHANGED, 80, 80, 10);
	send_pinch(&root, true, TOUCHPAD_PHASE_ENDED, 80, 80, 0);
	assert(calls_are(""));

#ifndef SDL_PLATFORM_APPLE
	// SDL 给出的是与上一次的比例，换算为总共增加了多少。
	init_colored_box(&card, 200, 200);
	view_add_magnification_gesture(&card, record_gesture);
	view_add_subview(&root, &card);
	view_layout(&root);
	const struct { SDL_EventType type; float scale; } pinches[] = {{SDL_EVENT_PINCH_BEGIN, 0}, {SDL_EVENT_PINCH_UPDATE, 2}, {SDL_EVENT_PINCH_UPDATE, 0.75f}, {SDL_EVENT_PINCH_END, 0}};
	for (size_t i = 0; i < SDL_arraysize(pinches); i++) view_handle_event(&root, &(SDL_Event){.pinch = {.type = pinches[i].type, .scale = pinches[i].scale}});
	assert(calls_are("BCCE") && is_close(seen.magnification, 0.5f, 1e-5f));
#endif
	view_destroy(&root);
	printf("PASS: %s\n", __func__);
}
