#pragma once
#include "Platform/SystemDrag.h"
#include "Platform/TouchpadGesture.h"
#include "Cursor.h"
#include "EventMonitor.h"
#include "View.h"

// View.c、ViewLayout.c、ViewEvent.c、ViewState.c、ViewDraw.c、Responder.c 和 Animation.c 共用的部分，其他文件不要使用。

const ViewClass *view_get_class(const View *view); // 没有设置 view_class 时，返回没有任何方法的，不会是 NULL

// MARK: ---变换---
bool view_has_transform(const View *view);          // 旋转或缩放过，不包括平移
TransformMatrix view_get_matrix(const View *view);     // 包括平移，相对于 view_get_anchor
SDL_FPoint view_get_anchor(const View *view);       // 与 view 的 x、y 使用同一坐标
bool view_shows_nothing(const View *view);          // 背对着观看者，不显示也不响应点击
SDL_FPoint view_to_parent(const View *view, SDL_FPoint point); // 与 view_to_local 相反
ContentMagnification view_get_content_magnification(const View *view);
// 子视图的坐标与 view 的坐标互相换算，包括滚动和放大。
SDL_FPoint view_from_content(const View *view, SDL_FPoint point);
SDL_FPoint view_to_content(const View *view, SDL_FPoint point);

// content_filters 和 blur_radius 合在一起的效果。
bool view_has_filters(const View *view);
FilterEffect view_get_filter_effect(const View *view, bool dark);

// MARK: ---事件---
bool view_take_needs_display(View *root); // 窗口中的视图是否调用过 view_set_needs_display，并重新开始记录
// 处理事件和更新时，最外层的视图可能在回调中销毁。可以嵌套，如一个窗口的回调中更新另一个窗口。
typedef struct RootGuard {
	const View *root;
	struct RootGuard *outer;
} RootGuard;
void view_guard_root(RootGuard *guard, const View *root);
bool view_unguard_root(RootGuard *guard); // 返回 root 是否仍然存在
bool view_root_is_alive(void);            // 最里面的一层，没有时为 true
bool view_is_tracking_touch(void);  // 正在处理按下，这时不滚动
void accessibility_attach(SDL_Window *window);   // 让读屏软件读取窗口中的内容，见 AccessibilityTree.c
const struct SystemAccessibilitySource *accessibility_get_source(void); // 供测试使用
void accessibility_forget(const View *view);    // view 即将销毁
void accessibility_update(View *root, Uint64 now, Uint64 *next); // 有读屏软件时，通知它变化
void view_forget_events(View *view); // view 即将销毁，不再向它发送事件，并释放它的手势
// 依次调用 method 时，view 可能在回调中销毁。返回 view 是否仍然存在，用法见 Responder.c。
void view_guard(View *view);
bool view_is_guarded(void);

// SDL 的窗口的属性，每次激活时增加，数值最大的在最上面。
#define VIEW_WINDOW_ORDER_PROPERTY "orielui.order"
void view_attach_window(View *root, SDL_Window *window); // root 成为窗口最外层的视图，代替原来的
void view_forget_window(const View *view); // view 不再是窗口最外层的视图

// 指针没有动，但下面的视图与上次不同，需要更新 hovered 和指针的形状。
bool view_needs_pointer_update(View *root);
void view_update_pointer(View *root);
// 指针下面最里面的视图，没有时为 NULL。现在不应该改变时返回 false，如按住鼠标或打开了菜单。
bool view_get_pointed(View *root, View **target, SDL_FPoint *location);
// 窗口没有激活时，在 location 处点击是否也交给视图，见 accepts_first_mouse。
bool view_accepts_first_mouse(View *root, SDL_FPoint location);

// MARK: ---指针---
void cursor_show(SDL_SystemCursor shape);   // 只在需要改变时设置，不影响应用自己设置的指针
void cursor_show_drag(DragOperation operation); // 拖动时表示松开后会做什么
bool cursor_is_shown(SDL_SystemCursor shape); // 还不能设置指针时也返回 true

// MARK: ---悬停提示---
void view_update_tool_tip(View *root, Uint64 now, Uint64 *next);
void view_abort_tool_tip(void); // 按下鼠标、按键或打开菜单时立即消失，指针再次进入时才重新开始
void view_forget_tool_tip(const View *view);
bool view_draw_tool_tip(const View *root, Renderer *renderer, bool dark); // 画在最上面
const View *view_get_tool_tip(const char **text); // 现在显示的提示，包括正在淡出的，没有时返回 NULL

// MARK: ---事件拦截---
bool event_has_monitor(Uint32 mask);
bool event_send_to_monitors(const MonitoredEvent *event);
// 填写 root 和 location 后交给应用添加的 EventMonitor。返回 false 时不再处理，root 可能已经销毁。
bool view_send_to_monitors(View *root, MonitoredEvent event);
bool view_monitor_touch(View *root, const Touch *touch, EventMask type); // 手指等于鼠标的左键

// 盖在最上面、接收全部事件的视图，如菜单。没有时返回 NULL。
View *view_find_modal(const View *root);

// MARK: ---按下---
// 鼠标和手指共用，同时只有一个。
void view_begin_touch(View *root, const Touch *touch);
void view_move_touch(SDL_FPoint location, Uint64 time);
void view_finish_touch(SDL_FPoint location, Uint64 time);
void view_abort_touch(void);            // 告诉手势和视图已经取消
bool view_touch_is_recognized(void);    // 拖动或长按已经开始
bool view_touch_has_press(void);        // 正在等长按，或者已经开始
bool view_touch_keeps_tracking(bool vertical, Uint64 time); // 正在按住的视图不能改为滚动，见 can_cancel_tracking
// 手指移动时，从哪个视图开始不能滚动，没有时为 NULL。分别用于正在按住一个视图，以及正在缩放和旋转时。
const View *view_find_scroll_barrier(bool vertical, Uint64 time);
const View *view_find_pinch_barrier(void);
bool view_is_scrolled_at(View *root, SDL_FPoint location); // location 处的内容正在滚动，或者还有惯性
bool view_can_magnify_scrolled(View *root, SDL_FPoint location); // 正在滚动的内容可以同时缩放
// 从 location 处的视图开始，由第一个有菜单的视图弹出，之前取消正在进行的按下。
bool view_open_touch_menu(View *root, SDL_FPoint location);

// 一个方向上的速度，每秒移动多远。
typedef struct Velocity {
	float value;
	Uint64 time; // 上次移动的时间，0 表示还没有
	bool known;
} Velocity;

void view_track_velocity(Velocity *velocity, float delta, Uint64 time);
// 手指停住时 SDL 不发送事件，离开之前超过这个时间没有移动，速度就是 0。
#define FINGER_REST_TIME SDL_MS_TO_NS(40)

// MARK: ---触屏---
// 由 TouchInput.c 提供。
bool view_has_fingers(void); // 有手指在屏幕上，这时不响应鼠标
bool view_send_finger(View *root, const SDL_TouchFingerEvent *event, SDL_FPoint location); // 返回画面是否有变化
void view_cancel_fingers(void);
bool view_update_momentum(View *root, Uint64 now, Uint64 *next); // 手指离开后的惯性，返回 root 是否仍然存在
void view_update_fingers(View *root, Uint64 now, Uint64 *next);  // 按住达到时间时弹出菜单
void view_forget_fingers(const View *view);

// 由 view_handle_event 调用。
void view_send_key(View *root, const SDL_KeyboardEvent *key); // 按下或松开
bool view_send_menu_event(View *root, const SDL_Event *event); // 在系统的菜单栏中选择了一项。不是这种事件时返回 false
void view_send_text(View *root, const char *text);
void view_update_gestures(const View *root, Uint64 now, Uint64 *next); // 按住达到时间时开始长按，或者没有等到双击
void view_send_touchpad(View *root, const TouchpadGesture *gesture);
bool view_send_scroll(View *root, const ScrollGesture *gesture); // 返回是否有视图响应
bool view_send_scroll_until(View *root, const ScrollGesture *gesture, const View *barrier); // 不询问 barrier 和它外层的视图
void view_send_marked_text(View *root, const char *text, int start, int length);
// MARK: ---拖放---
// 正在按住时返回 true。start 为按下的位置。
bool view_get_touch(Touch *touch, SDL_FPoint *start, const View **root, SDL_WindowID *window);
void view_cancel_touch(void);
View *view_find_window_root(SDL_WindowID window);
void view_attach_dragging(SDL_Window *window); // 接收从其他应用拖进来的内容
bool view_is_dragging(void); // 从自己的视图中拖出，还没有松开
DragOperation view_get_dragging_operation(void);
void view_move_dragging(SDL_FPoint location);
void view_end_dragging(bool cancelled);
void view_forget_dragging(const View *view); // view 即将销毁
void view_handle_drop(View *root, const SDL_DropEvent *event, SDL_FPoint location);
bool view_update_dragging(const View *root, Uint64 now, Uint64 *next);
bool view_draw_dragging(const View *root, ViewDrawContext *ctx); // 预览图，画在最上面

void view_forget_performs(const View *view); // view 即将销毁，见 view_perform_after_update

// MARK: ---状态---
void view_note_removed(View *view);          // 刚刚离开父视图，可能马上又添加回来
bool view_needs_state_update(View *root);    // 是否有需要告诉视图的变化
bool view_update_states(View *root);         // 调用 did_move_to_window 等方法，返回 root 是否仍然存在
void view_leave_window(View *view);          // view 即将销毁，立即告诉它和子视图
void view_forget_states(View *view);

bool view_draw_focus_ring(const View *view, ViewDrawContext *ctx);
bool view_prepare_tree(View *view); // 依次调用 prepare_draw，返回是否有视图使用了动画
// 生成 view 的绘制命令，origin 处画在左上角。之前需要 renderer_reset_list，之后需要 renderer_finish_list。
bool view_build_list(View *view, Renderer *renderer, SDL_FPoint origin, bool dark);

// 更新 displayed，父视图需要先更新。隐藏时视为没有显示过，再次显示时直接出现在新的位置。
void view_update_displayed(View *view);
