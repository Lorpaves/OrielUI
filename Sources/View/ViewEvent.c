#include "Platform/ScrollGesture.h"
#include "Graphics/Renderer.h"
#include "ViewInternal.h"
#include <stdlib.h>

// 以下数值与 SwiftUI 的 onTapGesture 一致，由实测得到。
#define TAP_DISTANCE 5.0f
#define TAP_TIME SDL_MS_TO_NS(750)
// 以下从 NSPressGestureRecognizer 中读取。
#define PRESS_DURATION 0.25f
#define PRESS_MOVEMENT 5.0f

// MARK: ---重新绘制---
static bool needs_display;

void view_set_needs_display(View *view) {
	(void)view;
	needs_display = true;
}

bool view_take_needs_display(void) {
	bool result = needs_display;
	needs_display = false;
	return result;
}

// MARK: ---正在进行的事件---
// 从按下到松开。视图销毁时由 view_forget_events 清空，所以指针总是有效。
static struct {
	Touch touch;       // touch.view 为响应的视图，没有时为 NULL
	View *owner;       // 有手势的视图，没有时为 NULL
	const View *root;
	SDL_WindowID window;
	bool active;
	SDL_FPoint start;  // 按下的位置
	Uint64 start_time;
	bool moved;        // 不再算点击
	bool panning;
	View *presser;     // 有长按手势的视图，没有或者已经移动过时为 NULL
	Uint64 press_time; // 开始计时的时间，0 表示还没有开始
	bool pressing;     // 长按已经开始
} current;

// 触控板上正在缩放和旋转的视图，没有时为 NULL。amount 为开始以来的总和，responds 表示由 ViewResponder 的 magnify 响应。
static struct { View *view; float amount; bool responds; } touchpad[2];

// 鼠标最近的位置，内容在它下面移动之后还需要使用。
static struct { const View *root, *target; SDL_FPoint location; bool held; } pointer; // 只用来比较
static const View *guarded;
static const View *window_root; // 正在处理事件的最外层的视图，回调中销毁后为 NULL
static View *scrolling_view;    // 正在响应触控板手势的视图，直到惯性结束
static struct { SDL_WindowID id; View *root; } windows[8]; // 各个窗口最外层的视图
static SDL_WindowID event_window; // 正在处理的事件属于哪个窗口

void view_guard(View *view) {
	guarded = view;
}

bool view_is_guarded(void) {
	return guarded != NULL;
}

bool view_is_tracking_touch(void) {
	return current.active;
}

void view_forget_events(View *view) {
	if (current.touch.view == view) current.touch.view = NULL;
	if (current.owner == view) current.owner = NULL;
	if (current.presser == view) {
		current.presser = NULL;
		current.pressing = false;
	}
	for (int i = 0; i < 2; i++) {
		if (touchpad[i].view == view) touchpad[i].view = NULL;
	}
	if (guarded == view) guarded = NULL;
	if (window_root == view) window_root = NULL;
	view_cancel_scroll(view);
	view_forget_dragging(view);
	for (size_t i = 0; i < SDL_arraysize(windows); i++) {
		if (windows[i].root == view) windows[i].root = NULL;
	}
	while (view->gestures) view_remove_gesture(view, view->gestures);
}

static bool is_inside(const View *view, const View *root) {
	while (view && view != root) view = view->parent;
	return view != NULL;
}

SDL_FPoint touch_get_location(const Touch *touch, const View *view) {
	return view_convert_from_root(view, touch->location);
}

View *view_find_modal(const View *root) {
	View *child = root ? root->last_child : NULL;
	while (child && !(child->floating && !child->hidden && child->responder && child->responder->press_began)) child = child->prev_sibling;
	return child;
}

// MARK: ---手势---
static GestureRecognizer *add_gesture(View *view, GestureType type, void (SDLCALL *action)(GestureRecognizer *gesture)) {
	GestureRecognizer *gesture = calloc(1, sizeof *gesture), **last = &view->gestures;
	if (!gesture) return NULL;
	*gesture = (GestureRecognizer){
		.type = type, .action = action, .enabled = true, .cancels_touches_in_view = true, .taps_required = 1,
		.minimum_press_duration = PRESS_DURATION, .allowable_movement = PRESS_MOVEMENT, .view = view
	};
	while (*last) last = &(*last)->next;
	return *last = gesture;
}

GestureRecognizer *view_add_tap_gesture(View *view, void (SDLCALL *action)(GestureRecognizer *gesture)) {
	return add_gesture(view, GESTURE_TAP, action);
}

GestureRecognizer *view_add_pan_gesture(View *view, void (SDLCALL *action)(GestureRecognizer *gesture)) {
	return add_gesture(view, GESTURE_PAN, action);
}

GestureRecognizer *view_add_press_gesture(View *view, void (SDLCALL *action)(GestureRecognizer *gesture)) {
	return add_gesture(view, GESTURE_PRESS, action);
}

GestureRecognizer *view_add_magnification_gesture(View *view, void (SDLCALL *action)(GestureRecognizer *gesture)) {
	return add_gesture(view, GESTURE_MAGNIFICATION, action);
}

GestureRecognizer *view_add_rotation_gesture(View *view, void (SDLCALL *action)(GestureRecognizer *gesture)) {
	return add_gesture(view, GESTURE_ROTATION, action);
}

GestureRecognizer *view_add_hover_gesture(View *view, void (SDLCALL *action)(GestureRecognizer *gesture)) {
	return add_gesture(view, GESTURE_HOVER, action);
}

void view_remove_gesture(View *view, GestureRecognizer *gesture) {
	GestureRecognizer **link = &view->gestures;
	while (*link && *link != gesture) link = &(*link)->next;
	if (!*link) return;
	*link = gesture->next;
	free(gesture);
}

static const GestureRecognizer *find_gesture(const View *view, GestureType type) {
	const GestureRecognizer *gesture = view->gestures;
	while (gesture && !(gesture->type == type && gesture->enabled)) gesture = gesture->next;
	return gesture;
}

static bool has_gesture(const View *view, GestureType type) {
	return find_gesture(view, type) != NULL;
}

// 依次调用 view 上这种手势的 action。回调中可能销毁 view 或移除手势，返回 view 是否仍然存在。
static bool recognize(View *view, GestureType type, GestureState state, SDL_FPoint location, SDL_FPoint translation) {
	bool cancels = false;
	for (int index = 0;; index++) {
		GestureRecognizer *gesture = view->gestures;
		for (int i = 0; gesture && i < index; i++) gesture = gesture->next;
		if (!gesture) break;
		if (gesture->type != type || !gesture->enabled || !gesture->action) continue;
		if (type == GESTURE_TAP && current.touch.tap_count % SDL_max(1, gesture->taps_required) != 0) continue;
		cancels |= gesture->cancels_touches_in_view && (type == GESTURE_TAP || type == GESTURE_PAN || type == GESTURE_PRESS);
		gesture->state = state;
		gesture->location = view_convert_from_root(view, location);
		gesture->translation = translation;
		gesture->magnification = type == GESTURE_MAGNIFICATION ? touchpad[0].amount : 0;
		gesture->rotation = type == GESTURE_ROTATION ? touchpad[1].amount : 0;
		gesture->tap_count = current.touch.tap_count;
		gesture->modifiers = current.touch.modifiers;
		view_set_needs_display(view);
		// 先取消 view 自己的响应，回调中可能销毁它。
		if (cancels && current.touch.view) {
			View *cancelled = current.touch.view;
			if (cancelled->responder->touch_cancelled) cancelled->responder->touch_cancelled(cancelled, &current.touch);
			current.touch.view = NULL;
		}
		view_guard(view);
		gesture->action(gesture);
		if (!view_is_guarded()) return false;
	}
	return true;
}

// MARK: ---按下和松开---
static void end_touch(bool cancelled) {
	Touch touch = current.touch;
	View *view = touch.view;
	current.active = current.pressing = false;
	current.touch.view = current.owner = current.presser = NULL;
	if (!view) return;
	void (SDLCALL *method)(View *view, Touch *touch) = cancelled ? view->responder->touch_cancelled : view->responder->touch_ended;
	if (method) method(view, &touch);
}

static void cancel_touch(void) {
	if (!current.active) return;
	if (current.pressing && current.presser) recognize(current.presser, GESTURE_PRESS, GESTURE_CANCELLED, current.touch.location, (SDL_FPoint){0});
	else if (current.panning && current.owner) recognize(current.owner, GESTURE_PAN, GESTURE_CANCELLED, current.touch.location, (SDL_FPoint){0});
	end_touch(true);
}

static void begin_touch(View *root, const Touch *touch) {
	cancel_touch(); // 上一次没有收到松开
	current.touch = *touch;
	current.root = root;
	current.window = event_window;
	current.active = true;
	current.moved = current.panning = current.pressing = false;
	current.presser = NULL;
	current.press_time = 0;
	current.start = touch->location;
	current.start_time = touch->timestamp;
	// 从最里面的视图开始，由第一个处理的视图，或者第一个有手势的视图响应。
	View *view = view_hit_test(root, touch->location);
	while (view) {
		if (!current.presser && has_gesture(view, GESTURE_PRESS)) current.presser = view; // 外层仍然可以响应按下
		if (has_gesture(view, GESTURE_TAP) || has_gesture(view, GESTURE_PAN)) current.owner = view;
		view_guard(view);
		if (view->responder && view->responder->touch_began) {
			current.touch.view = view;
			bool began = view->responder->touch_began(view, &current.touch);
			if (!view_is_guarded()) return; // 回调中已经销毁
			if (!began) current.touch.view = NULL;
		}
		if (current.touch.view || current.owner) return;
		view = view->parent;
	}
}

// 响应的视图已经从窗口中移除时结束，返回是否还在进行。
static bool check_touch(void) {
	if (current.active && ((current.touch.view && !is_inside(current.touch.view, current.root)) || (current.owner && !is_inside(current.owner, current.root)) || (current.presser && !is_inside(current.presser, current.root)))) cancel_touch();
	return current.active;
}

bool view_get_touch(Touch *touch, SDL_FPoint *start, const View **root, SDL_WindowID *window) {
	if (!current.active) return false;
	*touch = current.touch;
	*start = current.start;
	*root = current.root;
	*window = current.window;
	return true;
}

void view_cancel_touch(void) {
	if (!current.active) return;
	current.panning = current.pressing = false; // 手势自己开始的拖放，不需要再告诉它取消
	end_touch(true);
}

View *view_find_window_root(SDL_WindowID window) {
	for (size_t i = 0; i < SDL_arraysize(windows); i++) {
		if (windows[i].root && windows[i].id == window) return windows[i].root;
	}
	return NULL;
}

SDL_Window *view_get_window(const View *view) {
	while (view && view->parent) view = view->parent;
	for (size_t i = 0; view && i < SDL_arraysize(windows); i++) {
		if (windows[i].root == view) return SDL_GetWindowFromID(windows[i].id);
	}
	return NULL;
}

View *view_get_root(SDL_Window *window) {
	return window ? view_find_window_root(SDL_GetWindowID(window)) : NULL;
}

// 记住窗口最外层的视图，系统的拖放不经过 SDL 的事件。
static void track_window(View *root, SDL_Window *window) {
	SDL_WindowID id = window ? SDL_GetWindowID(window) : 0;
	event_window = id;
	if (!id) return;
	size_t index = SDL_arraysize(windows);
	for (size_t i = 0; i < SDL_arraysize(windows); i++) {
		if (windows[i].id == id) index = i;
		else if (index == SDL_arraysize(windows) && !windows[i].root) index = i;
	}
	if (index == SDL_arraysize(windows) || (windows[index].id == id && windows[index].root == root)) return;
	bool attached = windows[index].id == id;
	windows[index].id = id;
	windows[index].root = root;
	if (!attached) view_attach_dragging(window);
}

static SDL_FPoint get_translation(void) {
	return (SDL_FPoint){current.touch.location.x - current.start.x, current.touch.location.y - current.start.y};
}

static void update_touch(SDL_FPoint location, Uint64 time) {
	current.touch.previous_location = current.touch.location;
	current.touch.location = location;
	current.touch.timestamp = time;
	SDL_FPoint moved = get_translation();
	current.moved |= SDL_fabsf(moved.x) >= TAP_DISTANCE || SDL_fabsf(moved.y) >= TAP_DISTANCE;
}

static void move_touch(SDL_FPoint location, Uint64 time) {
	if (!check_touch()) return;
	update_touch(location, time);
	View *view = current.touch.view;
	if (view && view->responder->touch_moved) view->responder->touch_moved(view, &current.touch);
	if (current.pressing) {
		if (current.presser) recognize(current.presser, GESTURE_PRESS, GESTURE_CHANGED, location, get_translation());
		return;
	}
	const GestureRecognizer *press = current.presser ? find_gesture(current.presser, GESTURE_PRESS) : NULL;
	SDL_FPoint distance = get_translation();
	if (press && SDL_sqrtf(distance.x * distance.x + distance.y * distance.y) > press->allowable_movement) current.presser = NULL;
	if (!current.owner || !current.moved) return;
	GestureState state = current.panning ? GESTURE_CHANGED : GESTURE_BEGAN;
	current.panning = has_gesture(current.owner, GESTURE_PAN);
	if (current.panning) recognize(current.owner, GESTURE_PAN, state, location, get_translation());
}

static void finish_touch(SDL_FPoint location, Uint64 time) {
	if (!check_touch()) return;
	update_touch(location, time);
	View *owner = current.owner;
	if (current.pressing) {
		View *presser = current.presser;
		current.pressing = false;
		if (presser) recognize(presser, GESTURE_PRESS, GESTURE_ENDED, location, get_translation());
	} else if (owner && current.panning) recognize(owner, GESTURE_PAN, GESTURE_ENDED, location, get_translation());
	else if (owner && !current.moved && time <= current.start_time + TAP_TIME) recognize(owner, GESTURE_TAP, GESTURE_ENDED, location, (SDL_FPoint){0});
	if (current.active) end_touch(false);
}

// 按住没有移动，达到时间时开始长按。时间从按下之后的第一次更新算起，慢放时也相应变长。
bool view_update_press(const View *root, Uint64 now, Uint64 *next) {
	if (!current.active || current.root != root || !current.presser || current.pressing || !check_touch() || !current.presser) return false;
	const GestureRecognizer *press = find_gesture(current.presser, GESTURE_PRESS);
	if (!press) return false; // 按住时关闭了手势
	if (!current.press_time) current.press_time = now;
	Uint64 time = current.press_time + (Uint64)(SDL_max(press->minimum_press_duration, 0) * (float)SDL_NS_PER_SECOND);
	if (now < time) {
		view_request_update(next, time);
		return false;
	}
	current.pressing = true;
	current.owner = NULL; // 不再算点击或拖动
	recognize(current.presser, GESTURE_PRESS, GESTURE_BEGAN, current.touch.location, get_translation());
	return true;
}

// MARK: ---触控板---
static void send_touchpad(View *view, bool responds, const TouchpadGesture *gesture) {
	static const GestureState states[] = {GESTURE_BEGAN, GESTURE_CHANGED, GESTURE_ENDED, GESTURE_CANCELLED};
	if (responds) view->responder->magnify(view, gesture);
	else recognize(view, gesture->type == TOUCHPAD_ROTATE ? GESTURE_ROTATION : GESTURE_MAGNIFICATION, states[gesture->phase], (SDL_FPoint){gesture->x, gesture->y}, (SDL_FPoint){0});
}

// 从指针下面的视图开始，找到响应的视图。手势已经发送给 responds 为真的视图。
static View *find_touchpad_target(View *root, const TouchpadGesture *gesture, bool *responds) {
	View *view = view_hit_test(root, (SDL_FPoint){gesture->x, gesture->y});
	*responds = false;
	while (view) {
		if (gesture->type != TOUCHPAD_SMART_MAGNIFY && has_gesture(view, gesture->type == TOUCHPAD_ROTATE ? GESTURE_ROTATION : GESTURE_MAGNIFICATION)) return view;
		if (gesture->type != TOUCHPAD_ROTATE && view->responder && view->responder->magnify) {
			view_guard(view);
			*responds = view->responder->magnify(view, gesture);
			if (!view_is_guarded()) return NULL; // 回调中已经销毁
			if (*responds) return view;
		}
		view = view->floating && view->responder ? NULL : view->parent; // 菜单打开时，下面的视图不响应
	}
	return NULL;
}

void view_send_touchpad(View *root, const TouchpadGesture *gesture) {
	if (gesture->type == TOUCHPAD_SMART_MAGNIFY) {
		bool responds;
		find_touchpad_target(root, gesture, &responds);
		return;
	}
	int index = gesture->type == TOUCHPAD_ROTATE;
	if (gesture->phase == TOUCHPAD_PHASE_BEGAN) {
		View *previous = touchpad[index].view;
		touchpad[index].view = NULL;
		if (previous) { // 上一次没有收到结束
			TouchpadGesture cancelled = *gesture;
			cancelled.phase = TOUCHPAD_PHASE_CANCELLED;
			cancelled.change = 0;
			send_touchpad(previous, touchpad[index].responds, &cancelled);
		}
		if (!window_root) return;
		touchpad[index].amount = gesture->total;
		bool responds;
		View *view = find_touchpad_target(root, gesture, &responds);
		touchpad[index].view = view;
		touchpad[index].responds = responds;
		if (view && !responds) send_touchpad(view, false, gesture);
		return;
	}
	View *view = touchpad[index].view;
	if (!view || !is_inside(view, root)) return;
	touchpad[index].amount = gesture->total;
	if (gesture->phase >= TOUCHPAD_PHASE_ENDED) touchpad[index].view = NULL;
	send_touchpad(view, touchpad[index].responds, gesture);
}

// MARK: ---悬停---
// 找到指针下面的视图，没有时为 NULL。返回需要更新的范围，现在不应该改变时返回 NULL。
static View *find_hovered(View *root, View **target) {
	if (pointer.root != root || pointer.held) return NULL;
	View *hit = view_hit_test(root, pointer.location), *modal = view_find_modal(root);
	*target = is_inside(hit, root) ? hit : NULL;
	if (modal) return *target && is_inside(*target, modal) ? modal : NULL; // 菜单打开时，下面的视图保持不变
	return root;
}

static bool mark_hovered(View *view, const View *target) {
	bool over = view == target;
	for (View *child = view->first_child; child; child = child->next_sibling) over |= mark_hovered(child, target);
	view->internal.hover_pending = over;
	return over;
}

static View *find_hover_change(View *view, bool hovered) {
	if (view->hovered != view->internal.hover_pending && view->internal.hover_pending == hovered) return view;
	View *found = NULL;
	for (View *child = view->first_child; child && !found; child = child->next_sibling) found = find_hover_change(child, hovered);
	return found;
}

// 返回 view 是否仍然存在。
static bool send_hover(View *view, GestureState state) {
	view_guard(view);
	if (view->responder && view->responder->hover) view->responder->hover(view, view_convert_from_root(view, pointer.location), state != GESTURE_ENDED);
	return view_is_guarded() && recognize(view, GESTURE_HOVER, state, pointer.location, (SDL_FPoint){0});
}

// 视图可能销毁后又在同一个地址创建，这时 hovered 为 false。
static bool is_hover_stale(const View *target) {
	return target != pointer.target || (target && !target->hovered);
}

bool view_needs_hover_update(View *root) {
	View *target;
	return find_hovered(root, &target) && is_hover_stale(target);
}

void view_update_hover(View *root) {
	View *target, *scope = find_hovered(root, &target);
	if (!scope || !is_hover_stale(target)) return;
	pointer.target = target;
	mark_hovered(scope, target);
	// 先离开，再进入。回调里可能增删视图，每次重新查找。
	for (int hovered = 0; hovered < 2; hovered++) {
		for (View *view; (view = find_hover_change(root, hovered));) {
			view->hovered = hovered;
			send_hover(view, hovered ? GESTURE_BEGAN : GESTURE_ENDED);
		}
	}
}

// 指针移动后，先更新进入和离开的视图，再告诉仍然在里面的。
static void move_hover(View *root) {
	view_update_hover(root);
	View *target;
	if (!window_root || !find_hovered(root, &target)) return;
	while (target && send_hover(target, GESTURE_CHANGED)) target = target->parent;
}

// MARK: ---指针的形状---
static bool drag_cursor_shown; // 正在显示拖动时的指针

// 只在需要改变时设置，不影响应用自己设置的指针。
static void set_cursor(SDL_SystemCursor shape) {
	static SDL_SystemCursor shown = SDL_SYSTEM_CURSOR_DEFAULT;
	static SDL_Cursor *cursor;
	if ((shape == shown && !drag_cursor_shown) || !SDL_WasInit(SDL_INIT_VIDEO)) return;
	SDL_Cursor *created = SDL_CreateSystemCursor(shape);
	if (!created) return;
	SDL_SetCursor(created);
	SDL_DestroyCursor(cursor);
	cursor = created;
	shown = shape;
	drag_cursor_shown = false;
}

// 拖动时表示松开后会做什么。
static void set_drag_cursor(DragOperation operation) {
	static SDL_Cursor *cursors[3]; // 与程序同生命周期
	if (!SDL_WasInit(SDL_INIT_VIDEO)) return;
	int index = operation & DRAG_OPERATION_COPY ? 1 : operation & DRAG_OPERATION_LINK ? 2 : 0;
	if (index && !cursors[index]) cursors[index] = system_drag_create_cursor(operation);
	drag_cursor_shown = index && cursors[index];
	if (drag_cursor_shown) {
		SDL_SetCursor(cursors[index]);
		return;
	}
#ifdef SDL_PLATFORM_APPLE
	set_cursor(SDL_SYSTEM_CURSOR_DEFAULT);
#else
	set_cursor(operation ? SDL_SYSTEM_CURSOR_DEFAULT : SDL_SYSTEM_CURSOR_NOT_ALLOWED);
#endif
}

// 由最里面设置了形状的视图决定。按住时为响应的视图。
static void update_cursor(View *root) {
	if (view_is_dragging()) {
		set_drag_cursor(view_get_dragging_operation());
		return;
	}
	View *view = current.active && current.touch.view ? current.touch.view : view_hit_test(root, pointer.location);
	SDL_SystemCursor shape = SDL_SYSTEM_CURSOR_DEFAULT;
	for (; view && !shape; view = view->parent) {
		bool custom = view->responder && view->responder->cursor_for_location;
		shape = custom ? view->responder->cursor_for_location(view, view_convert_from_root(view, pointer.location)) : view->cursor;
	}
	set_cursor(shape);
}

// MARK: ---主循环以外---
void view_refresh_window(SDL_Window *window) {
	View *root = view_find_window_root(SDL_GetWindowID(window));
	Renderer *renderer = renderer_find(window);
	if (!root || !renderer) return;
	Uint64 next;
	bool changed = view_update(root, SDL_GetTicksNS(), &next);
	changed |= view_layout_if_needed(root);
	if (!changed || view_draw(root, renderer)) return;
	view_layout(root); // 应用只用自己的变量记录需要布局，现在还没有机会执行
	if (!view_draw(root, renderer)) SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "Draw in a nested loop: %s", SDL_GetError());
}

// MARK: ---菜单---
static void (SDLCALL *present_menu)(Menu *menu, View *view, SDL_FPoint point);

void view_set_menu_presenter(void (SDLCALL *present)(Menu *menu, View *view, SDL_FPoint point)) {
	present_menu = present;
}

// 从 location 处的视图到最外层，由第一个有菜单的视图弹出。
static bool open_menu(View *root, SDL_FPoint location) {
	for (View *view = view_hit_test(root, location); view && present_menu; view = view->parent) {
		bool custom = view->responder && view->responder->menu_for_location;
		Menu *menu = custom ? view->responder->menu_for_location(view, view_convert_from_root(view, location)) : view->menu;
		if (!menu) continue;
		present_menu(menu, view, location);
		view_set_needs_display(view);
		return true;
	}
	return false;
}

// 按照系统的习惯，Windows 在松开右键时弹出，其他系统在按下时。没有窗口时由自己画，也在按下时。
static bool opens_menu_when_pressed(const View *root) {
#ifdef SDL_PLATFORM_WINDOWS
	return !view_get_window(root);
#else
	(void)root;
	return true;
#endif
}

// 右键先交给正在显示的菜单，不处理时再弹出 touch 处的菜单。
static void handle_right_button(View *root, Touch *touch, bool pressed) {
	View *modal = view_find_modal(root);
	touch->view = modal;
	if (modal && !pressed) {
		if (modal->responder->touch_ended) modal->responder->touch_ended(modal, touch);
		return;
	}
	if (modal && modal->responder->touch_began && modal->responder->touch_began(modal, touch)) return;
	if (pressed == opens_menu_when_pressed(root)) open_menu(root, touch->location);
}

// MARK: ---滚动---
void view_cancel_scroll(View *view) {
	if (scrolling_view == view) scrolling_view = NULL;
}

// 返回 view 是否响应。回调中可能销毁 view，之后用 view_is_guarded 判断是否仍然存在。
static bool send_gesture(View *view, const ScrollGesture *gesture) {
	view_guard(view);
	return view->responder && view->responder->scroll_wheel && view->responder->scroll_wheel(view, gesture);
}

bool view_send_scroll(View *root, const ScrollGesture *gesture) {
	ScrollPhase phase = gesture->phase;
	bool moved = gesture->dx != 0 || gesture->dy != 0, wheel = phase == SCROLL_PHASE_WHEEL;
	if (wheel && !moved) return false;
	if (scrolling_view && phase == SCROLL_PHASE_BEGAN) {
		ScrollGesture cancelled = *gesture;
		cancelled.phase = SCROLL_PHASE_CANCELLED;
		cancelled.dx = cancelled.dy = 0;
		if (!send_gesture(scrolling_view, &cancelled)) scrolling_view = NULL;
	}
	if (scrolling_view && !wheel && is_inside(scrolling_view, root)) {
		View *view = scrolling_view;
		if (phase == SCROLL_PHASE_MOMENTUM_ENDED) scrolling_view = NULL;
		if (send_gesture(view, gesture)) return true;
		scrolling_view = NULL;
	}
	if (!wheel && phase != SCROLL_PHASE_BEGAN && phase != SCROLL_PHASE_CHANGED) return false;

	// 与 NSView 相同，从指针下面的视图开始，不处理时交给外层。
	for (View *view = view_hit_test(root, (SDL_FPoint){gesture->x, gesture->y}); view; view = view->parent) {
		if (send_gesture(view, gesture)) {
			// 只是把手指放上时还不知道方向，开始移动后再决定由谁响应。
			if (!wheel && moved && view_is_guarded()) scrolling_view = view;
			return true;
		}
		if (!view_is_guarded()) return true; // 回调中已经销毁
		if (view->floating && view->responder) return false; // 菜单打开时，下面的视图不滚动
	}
	return false;
}

// MARK: ---分发---
static bool follows_window_state(const View *view) {
	bool found = view->background.type == BACKGROUND_GLASS || view->background.type == BACKGROUND_MATERIAL_BEHIND_WINDOW;
	for (const View *child = view->first_child; child && !found; child = child->next_sibling) found = follows_window_state(child);
	return found;
}

static void handle_motion(View *root, SDL_FPoint location, bool held, Uint64 time) {
	pointer.root = root;
	pointer.location = location;
	pointer.held = held;
	if (view_is_dragging()) {
		if (held) view_move_dragging(location);
		else view_end_dragging(true); // 没有收到松开
	} else if (held) {
		move_touch(location, time);
	} else {
		cancel_touch(); // 没有收到松开
		move_hover(root);
	}
	if (window_root) update_cursor(root);
}

static void handle_button(View *root, const SDL_MouseButtonEvent *button, SDL_FPoint location) {
	bool pressed = button->type == SDL_EVENT_MOUSE_BUTTON_DOWN;
	Touch touch = {
		.location = location, .previous_location = location, .tap_count = SDL_max(1, button->clicks), .button = button->button,
		.modifiers = SDL_GetModState(), .timestamp = SDL_GetTicksNS()
	};
	pointer.root = root;
	pointer.location = location;
	if (view_is_dragging()) {
		if (button->button != SDL_BUTTON_LEFT || pressed) return;
		pointer.held = false;
		view_move_dragging(location);
		view_end_dragging(false);
		if (window_root) update_cursor(root);
		return;
	}
	if (button->button == SDL_BUTTON_RIGHT) {
		handle_right_button(root, &touch, pressed);
		return;
	}
#ifdef SDL_PLATFORM_APPLE
	// 按住 Control 点击等于右键，那里没有菜单时仍是普通的点击。
	if (pressed && touch.modifiers & SDL_KMOD_CTRL && !view_find_modal(root) && open_menu(root, location)) return;
#endif
	pointer.held = pressed;
	if (pressed) begin_touch(root, &touch);
	else finish_touch(location, touch.timestamp); // 之后不能再使用 root，回调中可能已经销毁
}

// 拖动时按键只用来取消，或者改变操作。
static bool handle_dragging_key(View *root, const SDL_Event *event) {
	if ((event->type != SDL_EVENT_KEY_DOWN && event->type != SDL_EVENT_KEY_UP) || !view_is_dragging()) return false;
	if (event->type == SDL_EVENT_KEY_DOWN && event->key.key == SDLK_ESCAPE) view_end_dragging(true);
	else view_move_dragging(pointer.location);
	if (window_root) update_cursor(root);
	return true;
}

static bool handle_event(View *root, const SDL_Event *event) {
	SDL_Window *window = SDL_GetWindowFromEvent(event);
	float unit = view_get_window_unit(window);
	track_window(root, window);
	if (handle_dragging_key(root, event)) return false;
	if (view_send_menu_event(root, event)) return false;
	TouchpadGesture pinch;
	if (touchpad_gesture_from_event(event, &pinch)) {
		pinch.x /= unit;
		pinch.y /= unit;
		view_send_touchpad(root, &pinch);
		return false;
	}
	ScrollGesture gesture;
	if (scroll_gesture_from_event(event, &gesture)) {
		gesture.x /= unit;
		gesture.y /= unit;
		return view_send_scroll(root, &gesture);
	}
	switch (event->type) {
		case SDL_EVENT_KEY_DOWN:
		case SDL_EVENT_KEY_UP: view_send_key(root, &event->key); break;
		case SDL_EVENT_TEXT_INPUT: view_send_text(root, event->text.text); break;
		case SDL_EVENT_TEXT_EDITING: view_send_marked_text(root, event->edit.text, event->edit.start, event->edit.length); break;
		case SDL_EVENT_MOUSE_MOTION:
			handle_motion(root, (SDL_FPoint){event->motion.x / unit, event->motion.y / unit}, event->motion.state & SDL_BUTTON_LMASK, SDL_GetTicksNS());
			break;
		case SDL_EVENT_MOUSE_BUTTON_DOWN:
		case SDL_EVENT_MOUSE_BUTTON_UP:
			if (event->button.button != SDL_BUTTON_LEFT && event->button.button != SDL_BUTTON_RIGHT) break;
			handle_button(root, &event->button, (SDL_FPoint){event->button.x / unit, event->button.y / unit});
			break;
		case SDL_EVENT_WINDOW_MOUSE_LEAVE: // 取消悬停。按住时仍由原来的视图响应
			if (!(SDL_GetMouseState(NULL, NULL) & SDL_BUTTON_LMASK)) handle_motion(root, (SDL_FPoint){-1e6f, -1e6f}, false, SDL_GetTicksNS());
			break;
		case SDL_EVENT_WINDOW_RESIZED:
		case SDL_EVENT_WINDOW_FOCUS_LOST:
			if (event->type == SDL_EVENT_WINDOW_FOCUS_LOST) view_end_dragging(true);
			if (present_menu && view_find_modal(root)) {
				present_menu(NULL, NULL, (SDL_FPoint){0}); // 关闭菜单
				return true;
			}
			if (event->type == SDL_EVENT_WINDOW_RESIZED) break;
			// fallthrough
		case SDL_EVENT_WINDOW_FOCUS_GAINED: // 焦点框、液态玻璃的高光和透出的桌面随窗口激活显示
			return view_get_first_responder(root) != NULL || follows_window_state(root);
		case SDL_EVENT_DROP_POSITION:
		case SDL_EVENT_DROP_FILE:
		case SDL_EVENT_DROP_TEXT:
		case SDL_EVENT_DROP_COMPLETE: view_handle_drop(root, &event->drop, (SDL_FPoint){event->drop.x / unit, event->drop.y / unit}); break;
		case SDL_EVENT_SYSTEM_THEME_CHANGED: return true; // 动态颜色跟随系统的外观，液态玻璃跟随系统的色调
		default: break;
	}
	return false;
}

bool view_handle_event(View *root, const SDL_Event *event) {
	window_root = root;
	bool changed = root && handle_event(root, event);
	return view_take_needs_display() || changed;
}
