#include "Platform/ScrollGesture.h"
#include "Foundation/CallbackContext.h"
#include "Platform/SystemMenu.h"
#include "Platform/SystemMouse.h"
#include "Graphics/Renderer.h"
#include "ViewInternal.h"
#include <stdlib.h>

// 以下数值与 SwiftUI 的 onTapGesture 一致，由实测得到。
#define TAP_DISTANCE 5.0f
#define TAP_TIME SDL_MS_TO_NS(750)
// 以下为手指的，从 NSPanGestureRecognizer、NSClickGestureRecognizer 和 NSPressGestureRecognizer 中读取。
#define FINGER_PAN_DISTANCE 10.0f
#define FINGER_TAP_DISTANCE 45.0f
#define FINGER_PRESS_DURATION 0.725f
#define FINGER_DOUBLE_TAP_TIME SDL_MS_TO_NS(350)
// 以下从 NSPressGestureRecognizer 中读取。
#define PRESS_DURATION 0.25f
#define PRESS_MOVEMENT 5.0f
// 以下从 NSPanGestureRecognizer 使用的 _NS1DVelocityFilter 中读取，单位为秒。
#define VELOCITY_WEIGHT 0.8f      // 最近一次移动所占的比例
#define VELOCITY_MIN_TIME 0.002   // 间隔太短的移动不计算
#define VELOCITY_MAX_TIME 0.2     // 停了这么久之后重新计算

#define OUTSIDE -1e6f // 指针离开窗口之后的位置
// 以下从 NSView 中读取。
#define SELECTION_DISTANCE 5.0f // 用键盘打开的菜单与选中内容的距离

// MARK: ---重新绘制---
static bool needs_display; // 不知道是哪个窗口，用于还没有添加到窗口中的最外层的视图

static View *get_root(View *view) {
	while (view && view->parent) view = view->parent;
	return view;
}

// 每个窗口分别记录。view 为 NULL 或者不在窗口中时，不知道影响到哪里，全部重新绘制。
void view_set_needs_display(View *view) {
	View *root = get_root(view);
	renderer_wake();
	if (root && root->internal.window) {
		root->internal.needs_display = true;
		return;
	}
	needs_display = true;
	SDL_Window **windows = SDL_WasInit(SDL_INIT_VIDEO) ? SDL_GetWindows(NULL) : NULL;
	for (int i = 0; windows && windows[i]; i++) {
		root = view_get_root(windows[i]);
		if (root) root->internal.needs_display = true;
	}
	SDL_free(windows);
}

bool view_take_needs_display(View *root) {
	bool result = root->internal.needs_display || (needs_display && !root->internal.window);
	root->internal.needs_display = needs_display = false;
	return result;
}

// MARK: ---最外层的视图---
static RootGuard *guards;

void view_guard_root(RootGuard *guard, const View *root) {
	*guard = (RootGuard){root, guards};
	guards = guard;
}

bool view_unguard_root(RootGuard *guard) {
	guards = guard->outer;
	return guard->root != NULL;
}

bool view_root_is_alive(void) {
	return !guards || guards->root;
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
	Velocity x, y;
	bool moved;        // 可以开始拖动
	bool strayed;      // 不再算点击
	bool panning;
	View *presser;     // 有长按手势的视图，没有或者已经移动过时为 NULL
	Uint64 press_time; // 开始计时的时间，0 表示还没有开始
	bool pressing;     // 长按已经开始
} current;

// 已经点击、正在等双击等手势失败的视图，没有时为 NULL。其中的手势 waiting 为真。
static struct {
	View *view;
	const View *root;
	Touch touch; // 最近一次点击
	Uint64 time; // 开始等待的时间，0 表示还没有开始
	bool held;   // 又按下了，松开之前不计时
} waiting;

// 触控板上正在缩放和旋转的视图，没有时为 NULL。amount 为开始以来的总和，responds 表示由 ViewResponder 的 magnify 响应。
static struct { View *view; float amount; bool responds; } touchpad[2];

// 鼠标最近的位置，内容在它下面移动之后还需要使用。
static struct { const View *root, *target; SDL_FPoint location; bool held; } pointer; // 只用来比较
static bool nested; // 正在由 view_refresh_window 更新，指针在系统的菜单上，或者正在拖到其他应用
static const View *guarded;
static View *scrolling_view;    // 正在响应触控板手势的视图，直到惯性结束
static SDL_WindowID event_window; // 正在处理的事件属于哪个窗口
static View *menu_view;           // 即将弹出菜单的视图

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
	if (waiting.view == view) waiting.view = NULL;
	if (menu_view == view) menu_view = NULL;
	if (current.presser == view) {
		current.presser = NULL;
		current.pressing = false;
	}
	for (int i = 0; i < 2; i++) {
		if (touchpad[i].view == view) touchpad[i].view = NULL;
	}
	if (guarded == view) guarded = NULL;
	for (RootGuard *guard = guards; guard; guard = guard->outer) {
		if (guard->root == view) guard->root = NULL;
	}
	view_cancel_scroll(view);
	view_forget_dragging(view);
	view_forget_tool_tip(view);
	view_forget_fingers(view);
	view_forget_window(view);
	view_forget_performs(view);
	while (view->gestures) view_remove_gesture(view, view->gestures);
}

#define ROOT_PROPERTY "orielui.root" // SDL 的窗口的属性，最外层的视图
#define ATTACHED_PROPERTY "orielui.attached"

void view_forget_window(const View *view) {
	SDL_Window *window = view->internal.window && SDL_WasInit(SDL_INIT_VIDEO) ? SDL_GetWindowFromID(view->internal.window) : NULL;
	if (window && view_get_root(window) == view) SDL_ClearProperty(SDL_GetWindowProperties(window), ROOT_PROPERTY);
	if (pointer.root == view) pointer.root = NULL;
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
		.type = type, .action = action, .enabled = true, .cancels_touches_in_view = true, .button_mask = SDL_BUTTON_LMASK, .taps_required = 1,
		.allowable_movement = PRESS_MOVEMENT, .view = view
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
	CallbackContext *context = gesture->context;
	free(gesture);
	callback_context_release(context);
}

void gesture_set_context(GestureRecognizer *gesture, void *context, void (SDLCALL *destroy_context)(void *context)) {
	callback_context_replace(&gesture->context, context, destroy_context);
}

void *gesture_get_context(const GestureRecognizer *gesture) {
	return gesture ? callback_context_get_value(gesture->context) : NULL;
}

// button 为按下的键，与它无关的手势为 0。
static bool responds(const GestureRecognizer *gesture, GestureType type, Uint8 button) {
	return gesture->type == type && gesture->enabled && (!button || gesture->button_mask & SDL_BUTTON_MASK(button));
}

static const GestureRecognizer *find_gesture(const View *view, GestureType type, Uint8 button) {
	const GestureRecognizer *gesture = view->gestures;
	while (gesture && !responds(gesture, type, button)) gesture = gesture->next;
	return gesture;
}

static bool has_gesture(const View *view, GestureType type, Uint8 button) {
	return find_gesture(view, type, button) != NULL;
}

// 与 NSPanGestureRecognizer 相同，最近的移动影响最大。
void view_track_velocity(Velocity *velocity, float delta, Uint64 time) {
	double passed = velocity->time && time > velocity->time ? (double)(time - velocity->time) / SDL_NS_PER_SECOND : 0;
	if (passed > VELOCITY_MAX_TIME) {
		velocity->known = false;
	} else if (passed > 0) {
		bool reversed = delta != 0 && velocity->known && (delta < 0) != (SDL_copysignf(1, velocity->value) < 0);
		if (reversed) *velocity = (Velocity){0};
		if (passed < VELOCITY_MIN_TIME) return;
		float latest = delta / (float)passed;
		velocity->value = velocity->known ? velocity->value * (1 - VELOCITY_WEIGHT) + latest * VELOCITY_WEIGHT : latest;
		velocity->known = true;
	}
	velocity->time = time;
}

// 调用 action，返回手势所在的视图是否仍然存在。
static bool perform(GestureRecognizer *gesture, GestureState state, SDL_FPoint location, SDL_FPoint translation, const Touch *touch) {
	View *view = gesture->view;
	GestureType type = gesture->type;
	gesture->state = state;
	gesture->location = view_convert_from_root(view, location);
	gesture->translation = translation;
	gesture->velocity = type == GESTURE_PAN ? (SDL_FPoint){current.x.known ? current.x.value : 0, current.y.known ? current.y.value : 0} : (SDL_FPoint){0};
	gesture->magnification = type == GESTURE_MAGNIFICATION ? touchpad[0].amount : 0;
	gesture->rotation = type == GESTURE_ROTATION ? touchpad[1].amount : 0;
	gesture->tap_count = touch->tap_count;
	gesture->modifiers = touch->modifiers;
	view_set_needs_display(view);
	view_guard(view);
	CallbackContext *context = callback_context_retain(gesture->context);
	gesture->action(gesture);
	callback_context_release(context); // 里面也可能销毁 view，所以在 view_is_guarded 之前
	return view_is_guarded();
}

static bool is_due(const GestureRecognizer *tap, int count) {
	return count % SDL_max(1, tap->taps_required) == 0;
}

// 连续点击了 count 次，返回 tap 现在是否响应。还要等其他手势失败时记为 waiting。
static bool takes_tap(GestureRecognizer *tap, int count) {
	bool due = is_due(tap, count), defeated = false, blocked = false;
	if (!due && !tap->waiting) return false;
	for (GestureRecognizer *other = tap->view->gestures; other && tap->should_require_failure_of; other = other->next) {
		bool active = other != tap && other->action && responds(other, GESTURE_TAP, current.touch.button);
		if (!active || !tap->should_require_failure_of(tap, other)) continue;
		if (is_due(other, count)) defeated = true;
		else blocked = true;
	}
	tap->waiting = !defeated && (blocked || !due);
	return due && !defeated && !blocked;
}

// 依次调用 view 上这种手势的 action。回调中可能销毁 view 或移除手势，返回 view 是否仍然存在。
static bool recognize(View *view, GestureType type, GestureState state, SDL_FPoint location, SDL_FPoint translation) {
	bool by_touch = type == GESTURE_TAP || type == GESTURE_PAN || type == GESTURE_PRESS;
	for (int index = 0;; index++) {
		GestureRecognizer *gesture = view->gestures;
		for (int i = 0; gesture && i < index; i++) gesture = gesture->next;
		if (!gesture) break;
		if (!gesture->action || !responds(gesture, type, by_touch ? current.touch.button : 0)) continue;
		bool takes = type != GESTURE_TAP || takes_tap(gesture, current.touch.tap_count);
		if (!takes && !gesture->waiting) continue;
		// 先取消 view 自己的响应，回调中可能销毁它。
		View *cancelled = by_touch && gesture->cancels_touches_in_view ? current.touch.view : NULL;
		if (cancelled) {
			if (cancelled->responder->touch_cancelled) cancelled->responder->touch_cancelled(cancelled, &current.touch);
			current.touch.view = NULL;
		}
		if (takes && !perform(gesture, state, location, translation, &current.touch)) return false;
	}
	return true;
}

// MARK: ---等待双击---
static GestureRecognizer *find_waiting(const View *view) {
	GestureRecognizer *tap = view->gestures;
	while (tap && !tap->waiting) tap = tap->next;
	return tap;
}

static void wait_for_taps(View *view) {
	waiting.view = find_waiting(view) ? view : NULL;
	waiting.root = current.root;
	waiting.touch = current.touch;
	waiting.time = 0;
	waiting.held = false;
}

// 没有等到双击，轮到等待的手势响应。视图已经从窗口中移除时不再响应。
static void fail_taps(void) {
	View *view = waiting.view;
	Touch touch = waiting.touch;
	bool attached = view && is_inside(view, waiting.root);
	waiting.view = NULL;
	for (GestureRecognizer *tap; view && (tap = find_waiting(view));) {
		tap->waiting = false;
		if (attached && tap->enabled && tap->action && !perform(tap, GESTURE_ENDED, touch.location, (SDL_FPoint){0}, &touch)) return;
	}
}

static void update_waiting(const View *root, Uint64 now, Uint64 *next) {
	if (!waiting.view || waiting.held || waiting.root != root) return;
	if (!waiting.time) waiting.time = now;
	Uint64 time = waiting.time + (waiting.touch.type == TOUCH_DIRECT ? FINGER_DOUBLE_TAP_TIME : system_mouse_get_double_click_interval());
	if (now < time) view_request_update(next, time);
	else fail_taps();
}

// MARK: ---菜单---
static void (SDLCALL *present_menu)(Menu *menu, View *view, SDL_FPoint point);

void view_set_menu_presenter(void (SDLCALL *present)(Menu *menu, View *view, SDL_FPoint point)) {
	present_menu = present;
}

static bool has_menu(const View *view) {
	return view->menu || (view->responder && view->responder->menu_for_location);
}

static Menu *get_menu(View *view, SDL_FPoint location) {
	if (!has_menu(view)) return NULL;
	bool custom = view->responder && view->responder->menu_for_location;
	Menu *menu = custom ? view->responder->menu_for_location(view, view_convert_from_root(view, location)) : view->menu;
	return present_menu ? menu : NULL; // 创建第一个菜单时才设置，可能就在上面
}

static void show_menu(Menu *menu, View *view, SDL_FPoint location) {
	view_abort_tool_tip();
	present_menu(menu, view, location);
	view_set_needs_display(view);
}

// 从 location 处的视图到最外层，由第一个有菜单的视图弹出。
static bool open_menu(View *root, SDL_FPoint location) {
	for (View *view = view_hit_test(root, location); view; view = view->parent) {
		Menu *menu = get_menu(view, location);
		if (!menu) continue;
		show_menu(menu, view, location);
		return true;
	}
	return false;
}

bool view_open_touch_menu(View *root, SDL_FPoint location) {
	for (View *view = view_hit_test(root, location); view; view = view->parent) {
		Menu *menu = get_menu(view, location);
		if (!menu) continue;
		menu_view = view;
		view_abort_touch(); // 系统的菜单关闭之后才返回，所以先取消
		if (menu_view) show_menu(menu, view, location);
		menu_view = NULL;
		return true;
	}
	return false;
}

// 位置与 NSView 的 showContextMenuForSelection: 相同：没有说明选中内容的位置时在正中，否则在它的下面，又高又窄的在旁边。
bool view_show_context_menu_for_selection(View *view) {
	View *root = view;
	while (root && root->parent) root = root->parent;
	for (; view; view = view->parent) {
		if (!has_menu(view)) continue;
		SDL_FPoint center = {SDL_floorf(view->x + view->width / 2), SDL_floorf(view->y + view->height / 2)}, point = center;
		if (view->responder && view->responder->selection_anchor_rect) {
			SDL_FRect rect;
			if (!view->responder->selection_anchor_rect(view, &rect)) continue;
			center = (SDL_FPoint){rect.x + rect.w / 2, rect.y + rect.h / 2};
			point = rect.w <= rect.h ? (SDL_FPoint){rect.x + rect.w, rect.y} : (SDL_FPoint){rect.x, rect.y + rect.h + SELECTION_DISTANCE};
		}
		Menu *menu = get_menu(view, view_convert_to_root(view, center));
		if (!menu) continue;
		point = view_convert_to_root(view, point);
		show_menu(menu, view, (SDL_FPoint){SDL_clamp(point.x, root->x, root->x + root->width), SDL_clamp(point.y, root->y, root->y + root->height)});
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

void view_abort_touch(void) {
	if (!current.active) return;
	if (current.pressing && current.presser) recognize(current.presser, GESTURE_PRESS, GESTURE_CANCELLED, current.touch.location, (SDL_FPoint){0});
	else if (current.panning && current.owner) recognize(current.owner, GESTURE_PAN, GESTURE_CANCELLED, current.touch.location, (SDL_FPoint){0});
	end_touch(true);
	if (waiting.held) fail_taps();
}

TouchType view_get_touch_type(void) {
	return current.active ? current.touch.type : TOUCH_MOUSE;
}

bool view_touch_is_recognized(void) {
	return current.active && (current.panning || current.pressing);
}

bool view_touch_has_press(void) {
	return current.active && current.presser;
}

bool view_touch_keeps_tracking(bool vertical, Uint64 time) {
	Touch touch = current.touch;
	if (!current.active || !touch.view || !touch.view->responder->can_cancel_tracking) return false;
	touch.timestamp = time; // 从按下到现在可能一直没有移动
	return !touch.view->responder->can_cancel_tracking(touch.view, &touch, vertical);
}

const View *view_find_scroll_barrier(bool vertical, Uint64 time) {
	if (view_touch_keeps_tracking(vertical, time)) return current.touch.view;
	bool pans = current.active && current.owner && has_gesture(current.owner, GESTURE_PAN, current.touch.button);
	return pans ? current.owner : NULL; // 里面的内容仍然可以滚动
}

const View *view_find_pinch_barrier(void) {
	for (int i = 0; i < 2; i++) {
		if (touchpad[i].view) return touchpad[i].responds ? touchpad[i].view->parent : touchpad[i].view;
	}
	return NULL;
}

typedef bool (SDLCALL *TouchBegan)(View *view, Touch *touch);

static TouchBegan get_touch_began(const View *view, Uint8 button) {
	const ViewResponder *responder = view->responder;
	if (!responder) return NULL;
	return button == SDL_BUTTON_LEFT ? responder->touch_began : button == SDL_BUTTON_RIGHT ? responder->right_touch_began : responder->other_touch_began;
}

// 从最里面的视图开始，由第一个处理的视图，或者第一个有手势的视图响应。右键还可以是有菜单的视图。
static void find_touch_target(View *root, SDL_FPoint location) {
	const Uint8 button = current.touch.button;
	for (View *view = view_hit_test(root, location); view; view = view->parent) {
		if (!current.presser && has_gesture(view, GESTURE_PRESS, button)) current.presser = view; // 外层仍然可以响应按下
		if (has_gesture(view, GESTURE_TAP, button) || has_gesture(view, GESTURE_PAN, button)) current.owner = view;
		view_guard(view);
		TouchBegan method = get_touch_began(view, button);
		if (method) {
			current.touch.view = view;
			bool began = method(view, &current.touch);
			if (!view_is_guarded()) return; // 回调中已经销毁
			if (!began) current.touch.view = NULL;
		}
		if (current.touch.view || current.owner) return;
		if (button != SDL_BUTTON_RIGHT || !has_menu(view)) continue;
		if (!opens_menu_when_pressed(root)) return; // 松开时再弹出
		Menu *menu = get_menu(view, location);
		if (!menu) continue;
		current.active = false; // 菜单会取走松开
		current.presser = NULL;
		show_menu(menu, view, location);
		return;
	}
}

// 正在由视图响应，而不只是按着。
static bool is_captured(void) {
	return current.active && (current.touch.view || current.owner || current.presser);
}

void view_begin_touch(View *root, const Touch *touch) {
	view_abort_touch(); // 上一次没有收到松开
	if (touch->tap_count <= 1 || touch->button != waiting.touch.button) fail_taps();
	if (!view_root_is_alive()) return; // 回调中已经销毁
	current.touch = *touch;
	current.root = root;
	current.window = event_window;
	current.active = true;
	current.moved = current.strayed = current.panning = current.pressing = false;
	current.owner = current.presser = NULL;
	current.press_time = 0;
	current.start = touch->location;
	current.start_time = touch->timestamp;
	current.x = current.y = (Velocity){0};
	find_touch_target(root, touch->location);
	if (waiting.view != current.owner) fail_taps(); // 第二次点在了别的视图上
	waiting.held = true;
}

// 响应的视图已经从窗口中移除时结束，返回是否还在进行。
static bool check_touch(void) {
	if (current.active && ((current.touch.view && !is_inside(current.touch.view, current.root)) || (current.owner && !is_inside(current.owner, current.root)) || (current.presser && !is_inside(current.presser, current.root)))) view_abort_touch();
	return current.active;
}

bool view_get_touch(Touch *touch, SDL_FPoint *start, const View **root, SDL_WindowID *window) {
	if (!current.active || current.touch.button != SDL_BUTTON_LEFT) return false; // 只能用左键拖出，拖动由松开左键结束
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

View *view_get_root(SDL_Window *window) {
	return window ? SDL_GetPointerProperty(SDL_GetWindowProperties(window), ROOT_PROPERTY, NULL) : NULL;
}

View *view_find_window_root(SDL_WindowID window) {
	return view_get_root(SDL_GetWindowFromID(window));
}

SDL_Window *view_get_window(const View *view) {
	while (view && view->parent) view = view->parent;
	if (!view || !view->internal.window || !SDL_WasInit(SDL_INIT_VIDEO)) return NULL;
	SDL_Window *window = SDL_GetWindowFromID(view->internal.window);
	return view_get_root(window) == view ? window : NULL;
}

// MARK: ---第一次点击---
bool SDLCALL view_always_accepts_first_mouse(View *view, SDL_FPoint location) {
	(void)view;
	(void)location;
	return true;
}

// 弹出框等小窗口接收键盘时，所属的窗口仍然像激活的一样，第一次点击就有反应，如点空白处关闭弹出框。
static bool has_open_popup(SDL_Window *window) {
	int count = 0;
	bool found = false;
	SDL_Window **windows = window ? SDL_GetWindows(&count) : NULL;
	for (int i = 0; i < count && !found; i++) found = SDL_GetWindowParent(windows[i]) == window && !(SDL_GetWindowFlags(windows[i]) & SDL_WINDOW_HIDDEN);
	SDL_free(windows);
	return found;
}

bool view_accepts_first_mouse(View *root, SDL_FPoint location) {
	const Uint8 button = SDL_BUTTON_LEFT;
	if (has_open_popup(view_get_window(root))) return true;
	for (View *view = view_hit_test(root, location); view; view = view->parent) {
		bool custom = view->responder && view->responder->accepts_first_mouse;
		if (custom && view->responder->accepts_first_mouse(view, view_convert_from_root(view, location))) return true;
		if (custom) continue;
		if (get_touch_began(view, button) || has_gesture(view, GESTURE_TAP, button) || has_gesture(view, GESTURE_PAN, button) || has_gesture(view, GESTURE_PRESS, button)) return false;
	}
	return false;
}

static bool SDLCALL accepts_first_mouse(SDL_Window *window, SDL_FPoint location) {
	View *root = view_get_root(window);
	return root && view_accepts_first_mouse(root, location);
}

// 记在 SDL 的窗口上，系统的拖放不经过 SDL 的事件。
void view_attach_window(View *root, SDL_Window *window) {
	View *old = view_get_root(window);
	SDL_WindowID id = SDL_GetWindowID(window);
	SDL_PropertiesID properties = SDL_GetWindowProperties(window);
	if (old == root && root->internal.window == id) return;
	if (old) old->internal.window = 0;
	view_forget_window(root); // 之前在另一个窗口中
	root->internal.window = id;
	root->internal.needs_display |= needs_display;
	SDL_SetPointerProperty(properties, ROOT_PROPERTY, root);
	if (SDL_GetBooleanProperty(properties, ATTACHED_PROPERTY, false)) return;
	SDL_SetBooleanProperty(properties, ATTACHED_PROPERTY, true);
	view_attach_dragging(window);
	accessibility_attach(window);
	system_mouse_attach(window, accepts_first_mouse);
	system_menu_attach_key(window);
}

static void track_window(View *root, SDL_Window *window) {
	event_window = window ? SDL_GetWindowID(window) : 0;
	if (window) view_attach_window(root, window);
}

static SDL_FPoint get_translation(void) {
	return (SDL_FPoint){current.touch.location.x - current.start.x, current.touch.location.y - current.start.y};
}

// 鼠标松开时再计算一次，手指离开时不计算，与 NSPanGestureRecognizer 相同。
static void update_velocity(SDL_FPoint moved, Uint64 time) {
	bool lifted = current.touch.type == TOUCH_DIRECT && moved.x == 0 && moved.y == 0;
	if (lifted && time <= current.x.time + FINGER_REST_TIME) return;
	if (lifted) current.x = current.y = (Velocity){0};
	view_track_velocity(&current.x, moved.x, time);
	view_track_velocity(&current.y, moved.y, time);
}

static void update_touch(SDL_FPoint location, Uint64 time) {
	update_velocity((SDL_FPoint){location.x - current.touch.location.x, location.y - current.touch.location.y}, time);
	current.touch.previous_location = current.touch.location;
	current.touch.location = location;
	current.touch.timestamp = time;
	SDL_FPoint moved = get_translation();
	float distance = SDL_max(SDL_fabsf(moved.x), SDL_fabsf(moved.y));
	bool direct = current.touch.type == TOUCH_DIRECT;
	current.moved |= distance >= (direct ? FINGER_PAN_DISTANCE : TAP_DISTANCE);
	current.strayed |= distance >= (direct ? FINGER_TAP_DISTANCE : TAP_DISTANCE);
	if (direct && current.strayed) current.touch.tap_count = 0;
}

void view_move_touch(SDL_FPoint location, Uint64 time) {
	if (!check_touch()) return;
	update_touch(location, time);
	if (current.strayed && waiting.held) fail_taps(); // 第二次是拖动
	View *view = current.touch.view;
	if (view && view->responder->touch_moved) view->responder->touch_moved(view, &current.touch);
	if (current.pressing) {
		if (current.presser) recognize(current.presser, GESTURE_PRESS, GESTURE_CHANGED, location, get_translation());
		return;
	}
	const GestureRecognizer *press = current.presser ? find_gesture(current.presser, GESTURE_PRESS, current.touch.button) : NULL;
	SDL_FPoint distance = get_translation();
	if (press && SDL_sqrtf(distance.x * distance.x + distance.y * distance.y) > press->allowable_movement) current.presser = NULL;
	if (!current.owner || !current.moved) return;
	GestureState state = current.panning ? GESTURE_CHANGED : GESTURE_BEGAN;
	current.panning = has_gesture(current.owner, GESTURE_PAN, current.touch.button);
	if (current.panning) recognize(current.owner, GESTURE_PAN, state, location, get_translation());
}

void view_finish_touch(SDL_FPoint location, Uint64 time) {
	if (!check_touch()) return;
	update_touch(location, time);
	View *owner = current.owner;
	bool tapped = owner && !current.pressing && !current.panning && !current.strayed && time <= current.start_time + TAP_TIME;
	if (tapped) {
		if (recognize(owner, GESTURE_TAP, GESTURE_ENDED, location, (SDL_FPoint){0})) wait_for_taps(owner);
	} else if (current.pressing) {
		View *presser = current.presser;
		current.pressing = false;
		if (presser) recognize(presser, GESTURE_PRESS, GESTURE_ENDED, location, get_translation());
	} else if (owner && current.panning) {
		recognize(owner, GESTURE_PAN, GESTURE_ENDED, location, get_translation());
	}
	if (current.active) end_touch(false);
	if (!tapped) fail_taps(); // 第二次按得太久
}

// 按住没有移动，达到时间时开始长按。时间从按下之后的第一次更新算起，慢放时也相应变长。
static void update_press(const View *root, Uint64 now, Uint64 *next) {
	if (!current.active || current.root != root || !current.presser || current.pressing || !check_touch() || !current.presser) return;
	const GestureRecognizer *press = find_gesture(current.presser, GESTURE_PRESS, current.touch.button);
	if (!press) return; // 按住时关闭了手势
	if (!current.press_time) current.press_time = now;
	float standard = current.touch.type == TOUCH_DIRECT ? FINGER_PRESS_DURATION : PRESS_DURATION;
	Uint64 time = current.press_time + (Uint64)((press->minimum_press_duration > 0 ? press->minimum_press_duration : standard) * (float)SDL_NS_PER_SECOND);
	if (now < time) {
		view_request_update(next, time);
		return;
	}
	if (waiting.held) fail_taps();
	if (!current.presser) return; // 回调中已经销毁
	current.pressing = true;
	current.owner = NULL; // 不再算点击或拖动
	recognize(current.presser, GESTURE_PRESS, GESTURE_BEGAN, current.touch.location, get_translation());
}

void view_update_gestures(const View *root, Uint64 now, Uint64 *next) {
	update_waiting(root, now, next);
	update_press(root, now, next);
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
		if (gesture->type != TOUCHPAD_SMART_MAGNIFY && has_gesture(view, gesture->type == TOUCHPAD_ROTATE ? GESTURE_ROTATION : GESTURE_MAGNIFICATION, 0)) return view;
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
		if (!view_root_is_alive()) return;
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

static void update_hover(View *root) {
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
	update_hover(root);
	View *target;
	if (!view_root_is_alive() || !find_hovered(root, &target)) return;
	while (target && send_hover(target, GESTURE_CHANGED)) target = target->parent;
}

// MARK: ---指针的形状---
// 由最里面设置了形状的视图决定。按住时为响应的视图。
static SDL_SystemCursor find_cursor(View *root) {
	bool held = current.active && current.touch.type == TOUCH_MOUSE && current.touch.view;
	View *view = held ? current.touch.view : view_hit_test(root, pointer.location);
	SDL_SystemCursor shape = SDL_SYSTEM_CURSOR_DEFAULT;
	for (; view && !shape; view = view->parent) {
		bool custom = view->responder && view->responder->cursor_for_location;
		shape = custom ? view->responder->cursor_for_location(view, view_convert_from_root(view, pointer.location)) : view->cursor;
	}
	return shape;
}

static void update_cursor(View *root) {
	if (view_is_dragging()) cursor_show_drag(view_get_dragging_operation());
	else cursor_show(find_cursor(root));
}

// MARK: ---内容在指针下面移动---
// 指针没有动，但是滚动、布局或动画之后下面换了视图，或者松开时在别的视图上。
static bool is_cursor_stale(View *root) {
	return pointer.root == root && !nested && !view_is_dragging() && !cursor_is_shown(find_cursor(root));
}

bool view_needs_pointer_update(View *root) {
	View *target;
	return (find_hovered(root, &target) && is_hover_stale(target)) || is_cursor_stale(root);
}

bool view_get_pointed(View *root, View **target, SDL_FPoint *location) {
	*target = NULL;
	*location = pointer.location;
	if (pointer.root != root) return true; // 指针在别的窗口中
	return !nested && !view_is_dragging() && find_hovered(root, target);
}

void view_update_pointer(View *root) {
	update_hover(root);
	if (is_cursor_stale(root)) update_cursor(root);
}

// MARK: ---主循环以外---
void view_refresh_window(SDL_Window *window) {
	View *root = view_find_window_root(SDL_GetWindowID(window));
	Renderer *renderer = renderer_find(window);
	if (!root || !renderer) return;
	Uint64 next;
	nested = true;
	bool changed = view_update(root, SDL_GetTicksNS(), &next);
	changed |= view_layout_if_needed(root);
	bool drawn = !changed || view_draw(root, renderer);
	if (!drawn) {
		view_layout(root); // 应用只用自己的变量记录需要布局，现在还没有机会执行
		if (!view_draw(root, renderer)) SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "Draw in a nested loop: %s", SDL_GetError());
	}
	nested = false;
}

void view_refresh_windows(void) {
	SDL_Window **windows = SDL_GetWindows(NULL);
	for (int i = 0; windows && windows[i]; i++) view_refresh_window(windows[i]);
	SDL_free(windows);
}

// MARK: ---滚动---
bool view_is_scrolled_at(View *root, SDL_FPoint location) {
	return scrolling_view && is_inside(view_hit_test(root, location), scrolling_view);
}

bool view_can_magnify_scrolled(View *root, SDL_FPoint location) {
	View *view = view_hit_test(root, location);
	while (view && view != scrolling_view && !has_gesture(view, GESTURE_MAGNIFICATION, 0)) view = view->parent;
	return view && view == scrolling_view && view->responder && view->responder->magnify;
}

void view_cancel_scroll(View *view) {
	if (scrolling_view == view) scrolling_view = NULL;
}

// 返回 view 是否响应。回调中可能销毁 view，之后用 view_is_guarded 判断是否仍然存在。
static bool send_gesture(View *view, const ScrollGesture *gesture) {
	view_guard(view);
	return view->responder && view->responder->scroll_wheel && view->responder->scroll_wheel(view, gesture);
}

bool view_send_scroll(View *root, const ScrollGesture *gesture) {
	return view_send_scroll_until(root, gesture, NULL);
}

bool view_send_scroll_until(View *root, const ScrollGesture *gesture, const View *barrier) {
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
	for (View *view = view_hit_test(root, (SDL_FPoint){gesture->x, gesture->y}); view && view != barrier; view = view->parent) {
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
static bool send_to_monitors(View *root, MonitoredEvent event, SDL_FPoint location) {
	// 菜单打开和拖放时的事件由它们处理，与 AppKit 的跟踪循环相同。
	if (!event_has_monitor((Uint32)event.type) || view_find_modal(root) || view_is_dragging()) return true;
	event.root = root;
	event.location = location;
	return event_send_to_monitors(&event) && view_root_is_alive(); // 回调中可能已经销毁
}

bool view_send_to_monitors(View *root, MonitoredEvent event) {
	return send_to_monitors(root, event, pointer.location);
}

bool view_monitor_touch(View *root, const Touch *touch, EventMask type) {
	return send_to_monitors(root, (MonitoredEvent){
		.type = type, .touch_type = touch->type, .button = touch->button, .click_count = touch->tap_count, .modifiers = touch->modifiers, .timestamp = touch->timestamp
	}, touch->location);
}

static bool monitor_button(View *root, const Touch *touch, bool pressed) {
	static const EventMask types[3][2] = {
		{EVENT_MASK_LEFT_MOUSE_UP, EVENT_MASK_LEFT_MOUSE_DOWN}, {EVENT_MASK_RIGHT_MOUSE_UP, EVENT_MASK_RIGHT_MOUSE_DOWN},
		{EVENT_MASK_OTHER_MOUSE_UP, EVENT_MASK_OTHER_MOUSE_DOWN}
	};
	int index = touch->button == SDL_BUTTON_LEFT ? 0 : touch->button == SDL_BUTTON_RIGHT ? 1 : 2;
	return view_monitor_touch(root, touch, types[index][pressed]);
}

static bool monitor_motion(View *root, SDL_MouseButtonFlags held, Uint64 time) {
	Uint8 button = 0;
	for (Uint8 i = 1; i <= 32 && !button; i++) button = held & SDL_BUTTON_MASK(i) ? i : 0;
	return view_send_to_monitors(root, (MonitoredEvent){
		.type = button ? EVENT_MASK_MOUSE_DRAGGED : EVENT_MASK_MOUSE_MOVED, .button = button, .modifiers = SDL_GetModState(), .timestamp = time
	});
}

// 事件发生的时间，不是处理它的时间。连续处理几个移动时，才能算出正确的速度。
static Uint64 get_event_time(Uint64 timestamp) {
	return timestamp ? timestamp : SDL_GetTicksNS();
}

// 正在响应的键，没有时为左键。
static SDL_MouseButtonFlags get_held_mask(void) {
	return SDL_BUTTON_MASK(current.active ? current.touch.button : SDL_BUTTON_LEFT);
}

// flags 为按住的全部键。
static void handle_motion(View *root, SDL_FPoint location, SDL_MouseButtonFlags flags, Uint64 time) {
	bool held = flags & get_held_mask();
	if (location.x != pointer.location.x || location.y != pointer.location.y) cursor_set_hidden_until_mouse_moves(false);
	pointer.root = root;
	pointer.location = location;
	if (location.x > OUTSIDE && !monitor_motion(root, flags, time)) return;
	if (view_has_fingers()) return; // 手指按着时不响应鼠标
	pointer.held = held;
	if (view_is_dragging()) {
		if (held) view_move_dragging(location);
		else view_end_dragging(true); // 没有收到松开
	} else if (held) {
		view_move_touch(location, time);
	} else {
		view_abort_touch(); // 没有收到松开
		move_hover(root);
	}
	if (view_root_is_alive()) update_cursor(root);
}

// 右键先交给正在显示的菜单，返回它是否处理。
static bool send_right_button(View *modal, Touch *touch, bool pressed) {
	const ViewResponder *responder = modal->responder;
	touch->view = modal;
	if (!pressed && responder->touch_ended) responder->touch_ended(modal, touch);
	return !pressed || (responder->touch_began && responder->touch_began(modal, touch));
}

static void press_button(View *root, const Touch *touch) {
#ifdef SDL_PLATFORM_APPLE
	// 按住 Control 点击等于右键，那里没有菜单时仍是普通的点击。
	if (touch->button == SDL_BUTTON_LEFT && touch->modifiers & SDL_KMOD_CTRL && !view_find_modal(root) && open_menu(root, touch->location)) return;
#endif
	pointer.held = touch->button == SDL_BUTTON_LEFT;
	view_begin_touch(root, touch);
	if (touch->button == SDL_BUTTON_LEFT) return;
	pointer.held = is_captured();
	if (!pointer.held) current.active = false; // 没有视图响应，指针移动时仍然是悬停
}

static void handle_button(View *root, const SDL_MouseButtonEvent *button, SDL_FPoint location) {
	bool pressed = button->type == SDL_EVENT_MOUSE_BUTTON_DOWN;
	Touch touch = {
		.location = location, .previous_location = location, .tap_count = SDL_max(1, button->clicks), .button = button->button,
		.modifiers = SDL_GetModState(), .timestamp = get_event_time(button->timestamp)
	};
	pointer.root = root;
	pointer.location = location;
	if (view_has_fingers()) {
		monitor_button(root, &touch, pressed);
		return;
	}
	if (view_is_dragging()) {
		if (button->button != SDL_BUTTON_LEFT || pressed) return;
		pointer.held = false;
		view_move_dragging(location);
		view_end_dragging(false);
		if (view_root_is_alive()) update_cursor(root);
		return;
	}
	if (!monitor_button(root, &touch, pressed)) return;
	if (pressed) view_abort_tool_tip();
	if (is_captured() && current.touch.button != touch.button) return; // 按住一个键时不响应其他键
	View *modal = touch.button == SDL_BUTTON_LEFT ? NULL : view_find_modal(root);
	if (modal && (touch.button != SDL_BUTTON_RIGHT || send_right_button(modal, &touch, pressed) || !view_root_is_alive())) return;
	touch.view = NULL;
	if (pressed) {
		press_button(root, &touch);
		return;
	}
	bool responding = current.active && current.touch.button == touch.button;
	if (touch.button == SDL_BUTTON_LEFT || responding) pointer.held = false;
	if (responding) view_finish_touch(location, touch.timestamp); // 之后不能再使用 root，回调中可能已经销毁
	else if (touch.button == SDL_BUTTON_RIGHT && !opens_menu_when_pressed(root)) open_menu(root, location);
}

// 拖动时按键只用来取消，或者改变操作。
static bool handle_dragging_key(View *root, const SDL_Event *event) {
	if ((event->type != SDL_EVENT_KEY_DOWN && event->type != SDL_EVENT_KEY_UP) || !view_is_dragging()) return false;
	if (event->type == SDL_EVENT_KEY_DOWN && event->key.key == SDLK_ESCAPE) view_end_dragging(true);
	else view_move_dragging(pointer.location);
	if (view_root_is_alive()) update_cursor(root);
	return true;
}

// 触控板的手指由系统转换成了手势，触控笔由 SDL 转换成了鼠标，都不是触屏。
static bool is_touch_screen(SDL_TouchID device) {
	SDL_TouchDeviceType type = SDL_WasInit(SDL_INIT_VIDEO) ? SDL_GetTouchDeviceType(device) : SDL_TOUCH_DEVICE_INVALID; // 没有初始化时 SDL 会崩溃
	return device != SDL_MOUSE_TOUCHID && device != SDL_PEN_TOUCHID && type != SDL_TOUCH_DEVICE_INDIRECT_ABSOLUTE && type != SDL_TOUCH_DEVICE_INDIRECT_RELATIVE;
}

static bool handle_finger(View *root, SDL_Window *window, const SDL_TouchFingerEvent *finger) {
	SDL_TouchFingerEvent event = *finger;
	event.timestamp = get_event_time(finger->timestamp);
	int width = 0, height = 0;
	float unit = view_get_window_unit(window);
	if (!is_touch_screen(finger->touchID)) return false;
	bool known = window && SDL_GetWindowSize(window, &width, &height);
	SDL_FPoint size = known ? (SDL_FPoint){(float)width / unit, (float)height / unit} : (SDL_FPoint){root->width, root->height};
	return view_send_finger(root, &event, (SDL_FPoint){finger->x * size.x, finger->y * size.y});
}

static bool handle_event(View *root, const SDL_Event *event) {
	SDL_Window *window = SDL_GetWindowFromEvent(event);
	static Sint64 order;
	if (event->type == SDL_EVENT_WINDOW_FOCUS_GAINED && window) SDL_SetNumberProperty(SDL_GetWindowProperties(window), VIEW_WINDOW_ORDER_PROPERTY, ++order);
	float unit = view_get_window_unit(window);
	track_window(root, window);
	if (handle_dragging_key(root, event)) return false;
	if (view_send_menu_event(root, event)) return false;
	TouchpadGesture pinch;
	if (touchpad_gesture_from_event(event, &pinch)) {
		pinch.x /= unit;
		pinch.y /= unit;
		static const EventMask types[] = {[TOUCHPAD_MAGNIFY] = EVENT_MASK_MAGNIFY, [TOUCHPAD_ROTATE] = EVENT_MASK_ROTATE, [TOUCHPAD_SMART_MAGNIFY] = EVENT_MASK_SMART_MAGNIFY};
		MonitoredEvent monitored = {.type = types[pinch.type], .modifiers = SDL_GetModState(), .timestamp = get_event_time(event->common.timestamp), .touchpad = &pinch};
		if (view_send_to_monitors(root, monitored)) view_send_touchpad(root, &pinch);
		return false;
	}
	ScrollGesture gesture;
	if (scroll_gesture_from_event(event, &gesture)) {
		gesture.x /= unit;
		gesture.y /= unit;
		MonitoredEvent monitored = {.type = EVENT_MASK_SCROLL_WHEEL, .modifiers = SDL_GetModState(), .timestamp = get_event_time(event->common.timestamp), .scroll = &gesture};
		return view_send_to_monitors(root, monitored) && view_send_scroll(root, &gesture);
	}
	switch (event->type) {
		case SDL_EVENT_KEY_DOWN:
		case SDL_EVENT_KEY_UP: view_send_key(root, &event->key); break;
		case SDL_EVENT_TEXT_INPUT: view_send_text(root, event->text.text); break;
		case SDL_EVENT_TEXT_EDITING: view_send_marked_text(root, event->edit.text, event->edit.start, event->edit.length); break;
		case SDL_EVENT_FINGER_DOWN:
		case SDL_EVENT_FINGER_MOTION:
		case SDL_EVENT_FINGER_UP:
		case SDL_EVENT_FINGER_CANCELED: return handle_finger(root, window, &event->tfinger);
		case SDL_EVENT_MOUSE_MOTION:
			if (event->motion.which == SDL_TOUCH_MOUSEID) break; // SDL 由手指转换来的，手指由 TouchInput.c 处理
			handle_motion(root, (SDL_FPoint){event->motion.x / unit, event->motion.y / unit}, event->motion.state, get_event_time(event->motion.timestamp));
			break;
		case SDL_EVENT_MOUSE_BUTTON_DOWN:
		case SDL_EVENT_MOUSE_BUTTON_UP:
			if (event->button.which == SDL_TOUCH_MOUSEID) break;
			handle_button(root, &event->button, (SDL_FPoint){event->button.x / unit, event->button.y / unit});
			break;
		case SDL_EVENT_WINDOW_MOUSE_LEAVE: // 取消悬停。按住时仍由原来的视图响应
			if (!view_has_fingers() && !(SDL_GetMouseState(NULL, NULL) & get_held_mask())) handle_motion(root, (SDL_FPoint){OUTSIDE, OUTSIDE}, 0, SDL_GetTicksNS());
			break;
		case SDL_EVENT_WINDOW_RESIZED:
		case SDL_EVENT_WINDOW_FOCUS_LOST:
			if (event->type == SDL_EVENT_WINDOW_FOCUS_LOST) {
				view_end_dragging(true);
				view_cancel_fingers();
				cursor_set_hidden_until_mouse_moves(false);
			}
			if (present_menu && view_find_modal(root)) {
				present_menu(NULL, NULL, (SDL_FPoint){0}); // 关闭菜单
				return true;
			}
			if (event->type == SDL_EVENT_WINDOW_RESIZED) break;
			// fallthrough
		case SDL_EVENT_WINDOW_FOCUS_GAINED: { // 焦点框、控件的强调色和液态玻璃的高光随窗口激活显示，文字输入也在绘制时打开和关闭
			const Renderer *renderer = renderer_find(window);
			return view_get_first_responder(root) != NULL || root->internal.follows_window_state || (renderer && renderer->text_input.started);
		}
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
	if (!root) return false;
	RootGuard guard;
	view_guard_root(&guard, root);
	bool changed = handle_event(root, event);
	if (!view_unguard_root(&guard)) return true; // 回调中已经销毁
	return view_take_needs_display(root) || changed;
}
