#pragma once
#include "Controls/GridView.h"
#include "Controls/TextField.h"
#include "View/EventMonitor.h"
#include "test_tool_tip.h"

// 屏幕上的手指。时间从 finger_time 开始，单位为毫秒，每次操作前后移。
static Uint64 finger_time = 10000;

static void send_finger(View *root, Uint32 type, SDL_FingerID id, float x, float y) {
	view_handle_event(root, &(SDL_Event){.tfinger = {
		.type = type, .timestamp = SDL_MS_TO_NS(finger_time), .touchID = 700, .fingerID = id, .x = x / root->width, .y = y / root->height
	}});
}

static void finger_down(View *root, float x, float y) {
	send_finger(root, SDL_EVENT_FINGER_DOWN, 1, x, y);
}

static void finger_move(View *root, float x, float y) {
	finger_time += 8;
	send_finger(root, SDL_EVENT_FINGER_MOTION, 1, x, y);
}

static void finger_up(View *root, float x, float y) {
	finger_time += 8;
	send_finger(root, SDL_EVENT_FINGER_UP, 1, x, y);
}

static void finger_tap(View *root, float x, float y) {
	finger_down(root, x, y);
	finger_up(root, x, y);
}

// 每 8 毫秒移动一次，最后停在终点。
static void finger_swipe(View *root, SDL_FPoint from, SDL_FPoint to, int steps) {
	finger_down(root, from.x, from.y);
	for (int i = 1; i <= steps; i++) {
		float t = (float)i / (float)steps;
		finger_move(root, from.x + (to.x - from.x) * t, from.y + (to.y - from.y) * t);
	}
}

// 再过 ms 毫秒，返回还需要更新的时间，没有时为 VIEW_UPDATE_NEVER。
static Uint64 finger_wait(View *root, Uint64 ms) {
	Uint64 next;
	view_update(root, SDL_MS_TO_NS(finger_time), &next);
	finger_time += ms;
	view_update(root, SDL_MS_TO_NS(finger_time), &next);
	return next;
}

static bool is_at(double position, double expected) {
	return is_close((float)(position - expected), 0, 0.01f);
}

static struct { int clicks, began, moved, ended, cancelled; TouchType type; int tap_count; bool keeps[2]; } fingers;

static void SDLCALL count_finger_click(Button *button, void *context) {
	(void)button;
	(void)context;
	fingers.clicks++;
}

static bool SDLCALL finger_began(View *view, Touch *touch) {
	(void)view;
	fingers.began++;
	fingers.type = touch->type;
	fingers.tap_count = touch->tap_count;
	return true;
}

static void SDLCALL finger_moved(View *view, Touch *touch) {
	(void)view;
	(void)touch;
	fingers.moved++;
}

static void SDLCALL finger_ended(View *view, Touch *touch) {
	(void)view;
	fingers.ended++;
	fingers.tap_count = touch->tap_count;
}

static void SDLCALL finger_cancelled(View *view, Touch *touch) {
	(void)view;
	(void)touch;
	fingers.cancelled++;
}

static bool SDLCALL can_cancel_finger(View *view, const Touch *touch, bool vertical) {
	(void)view;
	assert(touch->type == TOUCH_DIRECT);
	return !fingers.keeps[vertical];
}

static const ViewResponder finger_responder = {
	.touch_began = finger_began, .touch_moved = finger_moved, .touch_ended = finger_ended, .touch_cancelled = finger_cancelled, .can_cancel_tracking = can_cancel_finger
};

typedef struct FingerStage {
	View root, tall, card;
	ScrollView scroll;
	Button button;
} FingerStage;

// 300 × 300 的列表，内容高 3000，开头是一个按钮和一个方块。
static void init_finger_stage(FingerStage *stage) {
	SDL_zero(fingers);
	SDL_zero(seen);
	init_box(&stage->root, 300, 400);
	stage->root.axis = AXIS_VERTICAL;
	scroll_view_init(&stage->scroll);
	stage->scroll.base.sizing_rule_horizontal = stage->scroll.base.sizing_rule_vertical = SIZING_RULE_FIXED;
	stage->scroll.base.width = stage->scroll.base.height = 300;
	view_add_subview(&stage->root, &stage->scroll.base);
	button_init(&stage->button, "OK");
	stage->button.base.sizing_rule_horizontal = stage->button.base.sizing_rule_vertical = SIZING_RULE_FIXED;
	stage->button.base.width = stage->button.base.height = 100;
	button_set_action(&stage->button, count_finger_click, NULL, NULL);
	view_add_subview(&stage->scroll.base, &stage->button.base);
	init_box(&stage->card, 100, 100);
	stage->card.responder = &finger_responder;
	view_add_subview(&stage->scroll.base, &stage->card);
	init_box(&stage->tall, 100, 2800);
	view_add_subview(&stage->scroll.base, &stage->tall);
	view_layout(&stage->root);
	finger_time += 5000;
}

static void SDLCALL destroy_window_on_tap(GestureRecognizer *tap) {
	view_destroy(tap->view->parent->parent);
}

static void test_finger_tap(void) {
	FingerStage stage;
	init_finger_stage(&stage);
	View *root = &stage.root;
	// SDL 把手指转换成的鼠标不重复处理。
	finger_down(root, 50, 50);
	view_handle_event(root, &(SDL_Event){.button = {.type = SDL_EVENT_MOUSE_BUTTON_DOWN, .which = SDL_TOUCH_MOUSEID, .button = SDL_BUTTON_LEFT, .x = 50, .y = 50}});
	assert(stage.button.pressed && !stage.button.base.hovered);
	finger_up(root, 50, 50);
	view_handle_event(root, &(SDL_Event){.button = {.type = SDL_EVENT_MOUSE_BUTTON_UP, .which = SDL_TOUCH_MOUSEID, .button = SDL_BUTTON_LEFT, .x = 50, .y = 50}});
	assert(fingers.clicks == 1 && !stage.button.pressed && !stage.button.base.hovered);

	// 0.35 秒以内、45 以内再次按下时算连续点击。
	finger_tap(root, 50, 150);
	assert(fingers.began == 1 && fingers.ended == 1 && fingers.type == TOUCH_DIRECT && fingers.tap_count == 1);
	finger_time += 340;
	finger_tap(root, 90, 150);
	assert(fingers.tap_count == 2);
	finger_time += 360;
	finger_tap(root, 90, 150);
	assert(fingers.tap_count == 1);
	finger_tap(root, 40, 150);
	assert(fingers.tap_count == 1);

	// 手指按着时不响应鼠标，离开之后恢复。
	finger_down(root, 50, 150);
	send_mouse(root, SDL_EVENT_MOUSE_BUTTON_DOWN, 50, 50);
	send_mouse(root, SDL_EVENT_MOUSE_BUTTON_UP, 50, 50);
	assert(fingers.clicks == 1);
	send_finger(root, SDL_EVENT_FINGER_CANCELED, 1, 50, 150);
	assert(fingers.cancelled == 1);
	send_mouse(root, SDL_EVENT_MOUSE_BUTTON_DOWN, 50, 150);
	assert(fingers.type == TOUCH_MOUSE);
	send_mouse(root, SDL_EVENT_MOUSE_BUTTON_UP, 50, 150);

	// 触控板和触控笔的手指由鼠标处理。没有收到离开时，再次按下先取消。
	int began = fingers.began;
	view_handle_event(root, &(SDL_Event){.tfinger = {.type = SDL_EVENT_FINGER_DOWN, .touchID = SDL_MOUSE_TOUCHID, .fingerID = 1, .x = 0.2f, .y = 0.4f}});
	view_handle_event(root, &(SDL_Event){.tfinger = {.type = SDL_EVENT_FINGER_DOWN, .touchID = SDL_PEN_TOUCHID, .fingerID = 1, .x = 0.2f, .y = 0.4f}});
	assert(fingers.began == began && !view_has_fingers());
	finger_down(root, 50, 150);
	finger_down(root, 50, 150);
	assert(fingers.began == began + 2 && fingers.cancelled == 2);
	view_handle_event(root, &(SDL_Event){.window = {.type = SDL_EVENT_WINDOW_FOCUS_LOST}});
	assert(fingers.cancelled == 3 && !view_has_fingers());

	// 按下和拖动都等于鼠标的左键，可以拦截。
	int swallowed = 0;
	EventMonitor *monitor = event_add_local_monitor(EVENT_MASK_LEFT_MOUSE_DOWN, swallow_event, &swallowed, NULL);
	finger_tap(root, 50, 150);
	assert(fingers.began == began + 2 && !view_has_fingers() && swallowed == 1);
	event_remove_monitor(monitor);

	// 回调中销毁整个窗口的视图。
	view_add_tap_gesture(&stage.card, destroy_window_on_tap);
	finger_tap(root, 50, 150);
	assert(!view_has_fingers() && !root->first_child);
	printf("PASS: %s\n", __func__);
}

static void test_finger_scroll(void) {
	FingerStage stage;
	init_finger_stage(&stage);
	View *root = &stage.root;
	ScrollView *scroll = &stage.scroll;
	// 移动不到 10 时仍然是按钮的，之后内容跟着手指移动，按钮取消。
	finger_down(root, 50, 80);
	finger_move(root, 50, 71);
	assert(stage.button.pressed && scroll->y.position == 0);
	finger_move(root, 50, 68);
	assert(!stage.button.pressed && is_at(scroll->y.position, 12));
	finger_move(root, 50, 30);
	assert(is_at(scroll->y.position, 50) && fingers.clicks == 0);
	finger_time += 300; // 停住之后离开，没有惯性
	finger_up(root, 50, 30);
	assert(finger_wait(root, 1000) == VIEW_UPDATE_NEVER || scroll->bar_alpha == 0 || is_at(scroll->y.position, 50));
	assert(is_at(scroll->y.position, 50) && fingers.clicks == 0);

	// 离开时每毫秒移动 1，速度每毫秒变为 0.998 倍，按住时停下，不算点击。
	scroll_view_scroll_to(scroll, 0, 0);
	finger_swipe(root, (SDL_FPoint){150, 290}, (SDL_FPoint){150, 210}, 10);
	assert(is_at(scroll->y.position, 80));
	finger_up(root, 150, 210); // 8 毫秒之后离开，速度不变
	Uint64 lifted = finger_time;
	Uint64 next = finger_wait(root, 200);
	float expected = 499 * (1 - SDL_powf(0.998f, 200));
	assert(next <= SDL_MS_TO_NS(finger_time) && is_close((float)scroll->y.position - 80, expected, 1));
	finger_wait(root, 300);
	expected = 499 * (1 - SDL_powf(0.998f, 500));
	assert(finger_time == lifted + 500 && is_close((float)scroll->y.position - 80, expected, 1));
	double stopped = scroll->y.position;
	int began = fingers.began;
	finger_down(root, 50, 150);
	finger_wait(root, 100);
	assert(is_close((float)(scroll->y.position - stopped), 0, 30) && fingers.began == began);
	stopped = scroll->y.position;
	finger_move(root, 50, 147); // 已经在滚动，不需要先移动 10
	assert(is_close((float)(scroll->y.position - stopped), 3, 0.01f));
	finger_time += 300;
	finger_up(root, 50, 147);
	finger_wait(root, 1000);
	assert(is_close((float)(scroll->y.position - stopped), 3, 0.01f) && fingers.began == began);

	// 滚动时点击其他地方，不影响那里的响应。
	Button outside;
	button_init(&outside, "outside");
	button_set_action(&outside, count_finger_click, NULL, NULL);
	view_add_subview(root, &outside.base);
	view_layout(root);
	finger_swipe(root, (SDL_FPoint){150, 290}, (SDL_FPoint){150, 210}, 10);
	finger_up(root, 150, 210);
	finger_wait(root, 50);
	finger_tap(root, outside.base.x + 5, outside.base.y + 5);
	assert(fingers.clicks == 1);
	// 整个过程结束之后不再更新。
	for (int i = 0; i < 400; i++) finger_wait(root, 20);
	assert(finger_wait(root, 20) == VIEW_UPDATE_NEVER);

	// 慢慢离开没有惯性。
	double before = scroll->y.position;
	finger_down(root, 150, 200);
	for (int i = 1; i <= 20; i++) finger_move(root, 150, 200 - (float)i);
	finger_up(root, 150, 180);
	finger_wait(root, 500);
	assert(is_at(scroll->y.position, before + 20));
	view_destroy(root);
	printf("PASS: %s\n", __func__);
}

static void test_finger_bounce(void) {
	FingerStage stage;
	init_finger_stage(&stage);
	View *root = &stage.root;
	ScrollView *scroll = &stage.scroll;
	// 拉过头时越来越慢，与 _NSScrollingRubberbandFilter 相同。
	finger_down(root, 150, 50);
	finger_move(root, 150, 100);
	assert(is_close(scroll->y.stretch, -(50 * 0.55f * 300 / (300 + 50 * 0.55f)), 0.01f));
	finger_move(root, 150, 250);
	float stretch = 200 * 0.55f * 300 / (300 + 200 * 0.55f);
	assert(is_close(scroll->y.stretch, -stretch, 0.01f));
	finger_move(root, 150, 150); // 往回时沿原路
	assert(is_close(scroll->y.stretch, -(100 * 0.55f * 300 / (300 + 100 * 0.55f)), 0.01f));
	finger_time += 300;
	stretch = -scroll->y.stretch;
	finger_up(root, 150, 150);
	finger_wait(root, 100);
	float shown = -(float)scroll->y.stretch;
	assert(shown < stretch * 0.45f && shown > stretch * 0.3f); // 每毫秒变为 0.99 倍，稍早一点的时刻
	// 途中再按住，从现在的位置继续拉，不跳动。
	scroll->latency = 0;
	finger_down(root, 150, 100);
	finger_move(root, 150, 111);
	assert(-scroll->y.stretch > shown * 0.8f && -scroll->y.stretch < shown + 11);
	finger_time += 300;
	finger_up(root, 150, 111);
	for (int i = 0; i < 100; i++) finger_wait(root, 20);
	assert(scroll->y.stretch == 0 && scroll->y.position == 0);

	// 拉过头时继续向外甩，先向外一段。往回甩时继续滚动，太慢时只是弹回。
	finger_swipe(root, (SDL_FPoint){150, 50}, (SDL_FPoint){150, 130}, 5);
	stretch = -scroll->y.stretch;
	finger_up(root, 150, 130);
	finger_wait(root, 60);
	assert(-scroll->y.stretch > stretch + 5);
	for (int i = 0; i < 100; i++) finger_wait(root, 20);
	assert(scroll->y.stretch == 0 && scroll->y.position == 0 && finger_wait(root, 20) == VIEW_UPDATE_NEVER);
	finger_swipe(root, (SDL_FPoint){150, 50}, (SDL_FPoint){150, 130}, 5);
	finger_move(root, 150, 114);
	finger_move(root, 150, 98);
	assert(scroll->y.stretch < 0);
	finger_up(root, 150, 98);
	for (int i = 0; i < 300; i++) finger_wait(root, 20);
	assert(scroll->y.stretch == 0 && scroll->y.position > 500);
	scroll_view_scroll_to(scroll, 0, 0);
	finger_swipe(root, (SDL_FPoint){150, 50}, (SDL_FPoint){150, 130}, 5);
	for (int i = 1; i <= 10; i++) finger_move(root, 150, 130 - (float)i);
	finger_up(root, 150, 120);
	for (int i = 0; i < 100; i++) finger_wait(root, 20);
	assert(scroll->y.stretch == 0 && scroll->y.position == 0 && finger_wait(root, 20) == VIEW_UPDATE_NEVER);

	// 惯性撞到边缘时冲出一段再回来，之后不再更新。
	scroll_view_scroll_to(scroll, 0, 200);
	finger_swipe(root, (SDL_FPoint){150, 100}, (SDL_FPoint){150, 180}, 5); // 每毫秒 2
	finger_up(root, 150, 180);
	float farthest = 0;
	for (int i = 0; i < 200; i++) {
		finger_wait(root, 8);
		farthest = SDL_max(farthest, -scroll->y.stretch);
	}
	assert(farthest > 40 && farthest < 80 && scroll->y.stretch == 0 && scroll->y.position == 0);
	for (int i = 0; i < 50; i++) finger_wait(root, 20);
	assert(finger_wait(root, 20) == VIEW_UPDATE_NEVER);
	// 关闭回弹时停在边缘。
	scroll->bounces = false;
	finger_swipe(root, (SDL_FPoint){150, 100}, (SDL_FPoint){150, 180}, 5);
	assert(scroll->y.stretch == 0);
	finger_up(root, 150, 180);
	view_destroy(root);
	printf("PASS: %s\n", __func__);
}

// 哪些控件和手势优先于滚动。
static void test_finger_priority(void) {
	FingerStage stage;
	init_finger_stage(&stage);
	View *root = &stage.root;
	ScrollView *scroll = &stage.scroll;
	// 默认竖着横着都可以取消，返回 false 时不滚动。
	fingers.keeps[true] = true;
	finger_swipe(root, (SDL_FPoint){50, 190}, (SDL_FPoint){50, 110}, 5);
	assert(scroll->y.position == 0 && fingers.moved == 5 && !fingers.cancelled);
	finger_up(root, 50, 110);
	assert(fingers.ended == 1 && fingers.tap_count == 0); // 移动太远，不算点击
	fingers.keeps[true] = false;
	finger_swipe(root, (SDL_FPoint){50, 190}, (SDL_FPoint){50, 150}, 5);
	assert(is_at(scroll->y.position, 40) && fingers.cancelled == 1);
	finger_time += 300;
	finger_up(root, 50, 150);
	scroll_view_scroll_to(scroll, 0, 0);
	// 横着没有内容可以滚动，仍由视图响应。0.3 秒之后竖着移动也不再滚动。
	finger_swipe(root, (SDL_FPoint){20, 150}, (SDL_FPoint){80, 150}, 5);
	assert(fingers.cancelled == 1);
	finger_time += 300;
	finger_move(root, 80, 20);
	assert(scroll->y.position == 0 && fingers.cancelled == 1);
	finger_up(root, 80, 20);

	// 里面的拖动手势优先，外面的不影响滚动。
	stage.card.responder = NULL;
	GestureRecognizer *pan = view_add_pan_gesture(&stage.card, record_gesture);
	view_add_tap_gesture(&stage.card, record_gesture);
	finger_down(root, 50, 190);
	finger_move(root, 50, 181);
	assert(calls_are(""));
	finger_move(root, 50, 179);
	assert(calls_are("B") && seen.translation.y == -11 && scroll->y.position == 0);
	for (int i = 1; i <= 5; i++) finger_move(root, 50, 179 - (float)i * 4);
	assert(calls_are("CCCCC") && is_close(pan->velocity.y, -500, 5));
	finger_up(root, 50, 159);
	assert(calls_are("E") && is_close(pan->velocity.y, -500, 5));
	finger_down(root, 50, 190);
	finger_move(root, 50, 170);
	finger_time += 50; // 停住之后离开
	finger_up(root, 50, 170);
	assert(calls_are("BE") && pan->velocity.y == 0);
	finger_time += 1000;
	finger_down(root, 50, 190); // 稍微移动仍然算点击
	pan->enabled = false;
	finger_move(root, 20, 190);
	finger_up(root, 20, 190);
	assert(calls_are("T"));
	view_remove_gesture(&stage.card, pan);
	view_add_pan_gesture(root, record_gesture);
	finger_swipe(root, (SDL_FPoint){50, 190}, (SDL_FPoint){50, 110}, 5);
	assert(calls_are("") && is_at(scroll->y.position, 80));
	finger_time += 300;
	finger_up(root, 50, 110);

	// 手指只能按住滚动条的滑块，按住之后由它响应。
	assert(scroll->bar_alpha > 0);
	float start, length;
	scroll_view_get_bar(scroll, true, &start, &length);
	assert(view_hit_test(root, (SDL_FPoint){295, 280}) == &scroll->base);
	finger_down(root, 295, 280);
	assert(!scroll->y.dragging && !scroll->y.animating);
	finger_up(root, 295, 280);
	finger_down(root, 270, start + 5);
	assert(scroll->y.dragging && !scroll->y.hovered);
	finger_move(root, 270, start + 35);
	assert(scroll->y.position > 300 && scroll->y.dragging);
	finger_up(root, 270, start + 35);
	assert(!scroll->y.dragging && !scroll->y.hovered);
	view_destroy(root);
	printf("PASS: %s\n", __func__);
}

static struct { int count; const View *view; SDL_FPoint point; } finger_menu;

static void SDLCALL note_finger_menu(Menu *menu, View *view, SDL_FPoint point) {
	if (!menu) return;
	finger_menu.count++;
	finger_menu.view = view;
	finger_menu.point = point;
}

static void test_finger_menu(void) {
	FingerStage stage;
	init_finger_stage(&stage);
	View *root = &stage.root;
	Menu *menu = root->menu = menu_create();
	view_set_menu_presenter(note_finger_menu);
	SDL_zero(finger_menu);
	// 按住 0.725 秒，view 收到取消，手指离开之前不再响应。
	finger_down(root, 50, 150);
	assert(finger_wait(root, 0) == SDL_MS_TO_NS(finger_time + 725));
	finger_wait(root, 720);
	assert(!finger_menu.count);
	finger_wait(root, 10);
	assert(finger_menu.count == 1 && finger_menu.view == root && finger_menu.point.x == 50 && finger_menu.point.y == 150 && fingers.cancelled == 1);
	finger_move(root, 50, 50);
	finger_up(root, 50, 50);
	assert(stage.scroll.y.position == 0 && !fingers.ended && finger_menu.count == 1);
	// 移动超过 5 之后不弹出，之前不影响。
	finger_down(root, 50, 150);
	finger_move(root, 54, 150);
	finger_move(root, 56, 150);
	assert(finger_wait(root, 1000) == VIEW_UPDATE_NEVER || finger_menu.count == 1);
	finger_up(root, 56, 150);
	assert(finger_menu.count == 1 && fingers.ended == 1);
	// 有长按手势时由它响应，默认也是 0.725 秒。
	stage.card.responder = NULL;
	view_add_press_gesture(&stage.card, record_gesture);
	finger_down(root, 50, 150);
	finger_wait(root, 700);
	assert(calls_are(""));
	finger_wait(root, 30);
	assert(calls_are("B") && finger_menu.count == 1);
	finger_move(root, 50, 100); // 开始之后不再滚动
	finger_up(root, 50, 100);
	assert(calls_are("CE") && stage.scroll.y.position == 0);

	// 两指轻点，在两指中间弹出。移动、滚动或按得太久都不算。
	finger_down(root, 100, 250);
	send_finger(root, SDL_EVENT_FINGER_DOWN, 2, 160, 270);
	finger_up(root, 100, 250);
	assert(finger_menu.count == 1);
	send_finger(root, SDL_EVENT_FINGER_UP, 2, 160, 270);
	assert(finger_menu.count == 2 && finger_menu.point.x == 130 && finger_menu.point.y == 260);
	finger_down(root, 100, 250);
	send_finger(root, SDL_EVENT_FINGER_DOWN, 2, 160, 270);
	finger_time += 800;
	finger_up(root, 100, 250);
	send_finger(root, SDL_EVENT_FINGER_UP, 2, 160, 270);
	assert(finger_menu.count == 2);
	root->menu = NULL;
	menu_destroy(menu);
	menu_destroy(menu_create()); // 恢复自己画的菜单
	view_destroy(root);

	// 自己画的菜单：点一项选择它，点外面关闭。
	MenuStage drawn;
	init_menu_stage(&drawn);
	root = &drawn.root;
	menu_right_click(root, 200, 100);
	finger_time += 5000;
	finger_tap(root, 220, 115);
	assert(!drawn.menu->is_open && choice_count == 1 && last_choice == menu_item_get_title(drawn.open));
	menu_right_click(root, 200, 100);
	finger_tap(root, 10, 10);
	assert(!drawn.menu->is_open && choice_count == 1 && drawn.clicks == 0);
	menu_right_click(root, 200, 100);
	finger_down(root, 220, 115);
	finger_wait(root, 1000); // 菜单中按住不会再弹出一个
	assert(drawn.menu->is_open && !get_menu_panel(root, 1));
	finger_up(root, 220, 115);
	assert(choice_count == 2);
	view_destroy(root);
	menu_destroy(drawn.menu);
	printf("PASS: %s\n", __func__);
}

// 两指从相距 from 移动到 to，中心为 (150, 150)，角度从 0 转到 angle 度。
static void finger_pinch(View *root, float from, float to, float angle, SDL_FPoint shift, int steps) {
	send_finger(root, SDL_EVENT_FINGER_DOWN, 1, 150 - from / 2, 150);
	send_finger(root, SDL_EVENT_FINGER_DOWN, 2, 150 + from / 2, 150);
	for (int i = 1; i <= steps; i++) {
		float t = (float)i / (float)steps, half = (from + (to - from) * t) / 2, turned = angle * t * SDL_PI_F / 180;
		SDL_FPoint center = {150 + shift.x * t, 150 + shift.y * t};
		finger_time += 8;
		send_finger(root, SDL_EVENT_FINGER_MOTION, 1, center.x - half * SDL_cosf(turned), center.y - half * SDL_sinf(turned));
		send_finger(root, SDL_EVENT_FINGER_MOTION, 2, center.x + half * SDL_cosf(turned), center.y + half * SDL_sinf(turned));
	}
}

static void finger_lift_both(View *root) {
	finger_time += 200;
	send_finger(root, SDL_EVENT_FINGER_UP, 1, 0, 0);
	send_finger(root, SDL_EVENT_FINGER_UP, 2, 0, 0);
	assert(!view_has_fingers());
}

static void test_finger_pinch(void) {
	FingerStage stage;
	init_finger_stage(&stage);
	View *root = &stage.root;
	ScrollView *scroll = &stage.scroll;
	scroll->allows_magnification = true;
	// 前 8 用来判断，之后的倍数为距离的比例。
	finger_pinch(root, 100, 232, 0, (SDL_FPoint){0}, 40);
	assert(scroll->magnification.live && is_close(scroll->magnification.value, 232.0f / 108, 0.01f));
	// 缩放时内容仍然在手指下面，横竖都可以移动。
	SDL_FPoint origin = scroll->base.bounds_origin;
	for (int i = 1; i <= 10; i++) {
		finger_time += 8;
		send_finger(root, SDL_EVENT_FINGER_MOTION, 1, 34 - (float)i * 3, 150 - (float)i * 2);
		send_finger(root, SDL_EVENT_FINGER_MOTION, 2, 266 - (float)i * 3, 150 - (float)i * 2);
	}
	assert(is_close((scroll->base.bounds_origin.y - origin.y) * scroll->magnification.value, 20, 1.5f));
	finger_lift_both(root);
	assert(!scroll->magnification.live);
	for (int i = 0; i < 100; i++) finger_wait(root, 20);
	assert(finger_wait(root, 20) == VIEW_UPDATE_NEVER);
	scroll_view_set_magnification(scroll, 1, (SDL_FPoint){0}, false);
	scroll_view_scroll_to(scroll, 0, 0);

	// 两指一起平移是滚动，不缩放。
	finger_pinch(root, 100, 100, 0, (SDL_FPoint){0, -60}, 20);
	assert(!scroll->magnification.live && is_close((float)scroll->y.position, 60, 0.01f));
	// 抬起一根时不跳动，剩下的一根继续滚动。
	send_finger(root, SDL_EVENT_FINGER_UP, 1, 0, 0);
	assert(is_close((float)scroll->y.position, 60, 0.01f));
	finger_time += 8;
	send_finger(root, SDL_EVENT_FINGER_MOTION, 2, 200, 80);
	assert(is_close((float)scroll->y.position, 70, 0.01f));
	finger_time += 300;
	send_finger(root, SDL_EVENT_FINGER_UP, 2, 200, 80);
	scroll_view_scroll_to(scroll, 0, 0);

	// 手势优先于外层的缩放和滚动。即使也能拖动，第二根手指按下后仍然可以缩放。
	SDL_zero(fingers);
	View *card = &stage.card;
	card->responder = NULL;
	view_add_pan_gesture(card, record_gesture);
	view_add_magnification_gesture(card, record_gesture);
	view_add_rotation_gesture(card, record_gesture);
	card->x = 50;
	card->y = 50;
	card->width = card->height = 200;
	finger_pinch(root, 40, 108, 0, (SDL_FPoint){0, -20}, 40);
	assert(seen.calls[0] == 'B' && seen.calls[1] == 'C' && is_close(seen.magnification, 108.0f / 48 - 1, 0.01f));
	assert(scroll->magnification.value == 1 && scroll->y.position == 0);
	finger_lift_both(root);
	SDL_zero(seen);
	finger_pinch(root, 80, 80, 60, (SDL_FPoint){0}, 40);
	assert(seen.calls[0] == 'B' && is_close(seen.rotation, 55, 0.5f) && seen.magnification == 0);
	finger_lift_both(root);
	SDL_zero(seen);
	finger_pinch(root, 80, 80, -300, (SDL_FPoint){0}, 80); // 越过半圈时仍然连续
	assert(is_close(seen.rotation, -295, 0.5f));
	finger_lift_both(root);
	view_destroy(root);
	printf("PASS: %s\n", __func__);
}

static void test_finger_controls(void) {
	SortStage stage;
	sort_stage_init(&stage, 30, &sorting);
	TableView *table = &stage.table;
	View *root = &table->base;
	finger_time += 5000;
	// 滚动时不选择，也不会变成拖动。轻点时选择。
	finger_swipe(root, (SDL_FPoint){100, 90}, (SDL_FPoint){100, 30}, 5);
	assert(is_at(table->scroll.y.position, 60) && table->selected_row < 0 && !view_is_dragging() && !root->is_first_responder);
	finger_time += 300;
	finger_up(root, 100, 30);
	finger_wait(root, 100); // 点击按显示的位置判断
	finger_tap(root, 100, 10);
	assert(table->selected_row == 3 && root->is_first_responder && stage.selections == 1);
	// 按住 0.15 秒之后移动是拖动，松开后移到新的位置。
	finger_down(root, 100, 10);
	finger_wait(root, 160);
	finger_move(root, 100, 22);
	assert(view_is_dragging() && is_at(table->scroll.y.position, 60));
	finger_move(root, 100, 50);
	finger_up(root, 100, 50);
	assert(!view_is_dragging() && stage.moves == 1 && stage.from == 3 && stage.to == 5);
	for (int i = 0; i < 50; i++) finger_wait(root, 20);
	// 取消时恢复原来的顺序。
	finger_down(root, 100, 10);
	finger_wait(root, 160);
	finger_move(root, 100, 22);
	assert(view_is_dragging());
	send_finger(root, SDL_EVENT_FINGER_CANCELED, 1, 100, 22);
	assert(!view_is_dragging() && stage.moves == 1);
	for (int i = 0; i < 50; i++) finger_wait(root, 20);
	// 内容放得下时不能滚动，很快移动也不是拖动或选择。
	table_view_select(table, -1);
	stage.selections = 0;
	stage.count = 3;
	table_view_reload(table);
	view_layout(root);
	finger_swipe(root, (SDL_FPoint){100, 10}, (SDL_FPoint){100, 58}, 5);
	assert(!view_is_dragging() && table->scroll.y.position == 0);
	finger_up(root, 100, 58);
	assert(stage.selections == 0);
	view_destroy(root);

	// 网格相同。
	static SortGrid cells;
	static const GridItem item = {.width = GRID_FRACTIONAL_WIDTH(1 / 3.0f), .height = GRID_FRACTIONAL_HEIGHT(1)};
	static const GridGroup row = {.width = GRID_FRACTIONAL_WIDTH(1), .height = GRID_ABSOLUTE(40), .axis = AXIS_HORIZONTAL, .subitems = {&item}};
	static const GridSection columns = {.group = &row};
	sort_grid_init(&cells, &columns, 30, 3);
	GridView *grid = &cells.grid;
	root = &grid->base;
	finger_swipe(root, (SDL_FPoint){50, 200}, (SDL_FPoint){50, 160}, 5);
	assert(is_at(grid->scroll.y.position, 40) && grid->selected_path.section < 0 && !view_is_dragging());
	finger_time += 300;
	finger_up(root, 50, 160);
	finger_wait(root, 100); // 点击按显示的位置判断
	finger_tap(root, 50, 20);
	assert(grid->selected_path.section == 0 && grid->selected_path.item == 3);
	finger_down(root, 50, 20);
	finger_wait(root, 160);
	finger_move(root, 70, 20);
	assert(view_is_dragging());
	finger_move(root, 150, 20);
	finger_up(root, 150, 20);
	assert(!view_is_dragging() && cells.moves == 1 && cells.from.item == 3 && cells.to.item == 4);
	view_destroy(root);

	// 输入框在离开时才移动光标，双击选词，横向移动选择文字，竖向移动可以滚动。
	View window, tall;
	ScrollView scroll;
	TextField field;
	init_box(&window, 300, 200);
	scroll_view_init(&scroll);
	view_add_subview(&window, &scroll.base);
	text_field_init(&field, "hello world");
	view_add_subview(&scroll.base, &field.base);
	init_box(&tall, 100, 900);
	view_add_subview(&scroll.base, &tall);
	view_layout(&window);
	float x = field.base.x + field.base.padding.left, y = field.base.y + field.base.height / 2;
	finger_down(&window, x + 1, y);
	assert(!field.base.is_first_responder);
	finger_up(&window, x + 1, y);
	assert(field.base.is_first_responder && field.anchor == 0 && field.caret == 0);
	finger_tap(&window, x + 2, y);
	assert(field.anchor == 0 && field.caret == 5);
	finger_time += 1000;
	finger_swipe(&window, (SDL_FPoint){x + 1, y}, (SDL_FPoint){x + 90, y}, 5);
	assert(field.selecting && field.anchor == 0 && field.caret == 11);
	finger_move(&window, x + 90, y - 100);
	assert(field.selecting && scroll.y.stretch == 0);
	finger_up(&window, x + 90, y - 100);
	assert(!field.selecting && field.caret == 11);
	view_end_editing(&window);
	finger_time += 1000;
	finger_swipe(&window, (SDL_FPoint){x + 1, y}, (SDL_FPoint){x + 1, y + 40}, 5);
	assert(scroll.y.stretch < 0);
	finger_up(&window, x + 1, y + 40);
	assert(!field.base.is_first_responder && !field.pending);
	view_destroy(&window);
	printf("PASS: %s\n", __func__);
}
