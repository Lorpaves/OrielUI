#pragma once

#include <stdio.h>
#include <SDL3/SDL.h>
#include "Animation.h"

typedef struct View View;
typedef struct Renderer Renderer;

// 同一棵树的所有节点共用本次绘制的资源和屏幕缩放比例。
typedef struct ViewDrawContext {
	Renderer *renderer;
	float scale;
	float opacity;  // 祖先透明度的乘积。进入 draw_content 时已包含当前节点
	// 祖先滚动造成的位移，绘制位置 = 布局位置 + 位移。view_draw_* 会自动处理，自行计算坐标时需要加上。
	float offset_x, offset_y;
	SDL_Rect clip;  // 可见区域，单位为物理像素
	SDL_Rect limit; // 当前画布的范围，clip 可能比它大
	bool transformed; // 位于旋转或缩放过的视图之内
	Uint32 mask;    // 圆角裁剪，指向 RenderList.clips，0 表示没有
} ViewDrawContext;

typedef enum ViewType {
	VIEW_TYPE_VIEW,
	VIEW_TYPE_BUTTON,
	VIEW_TYPE_LABEL,
	VIEW_TYPE_IMAGE,
	VIEW_TYPE_SCROLL,
	VIEW_TYPE_TEXT_FIELD,
	VIEW_TYPE_CUSTOM
} ViewType;
typedef enum SizingRule {
	SIZING_RULE_FIT,
	SIZING_RULE_FIXED,
	SIZING_RULE_GROW
} SizingRule;

typedef struct EdgeInset {
	float top, bottom, left, right;
} EdgeInset;

typedef enum Axis {
	AXIS_VERTICAL,
	AXIS_HORIZONTAL
} Direction ;

typedef struct Size {
	float width, height;
} Size ;

typedef struct Shadow {
	SDL_Color color;
	float radius;
	float offset_x, offset_y;
	float opacity;
} Shadow;

typedef struct Border {
	float width;
	SDL_Color color;
} Border;

typedef struct {
	float top_left, top_right, bottom_left, bottom_right;
} CornerRadii;

typedef enum GradientType {
	GRADIENT_LINEAR, // 从 start 到 end
	GRADIENT_RADIAL  // 以 start 为中心，end 决定横向和纵向的半径，视图不是正方形时为椭圆
} GradientType;

enum { GRADIENT_MAX_STOPS = 8 };

typedef struct GradientStop {
	SDL_Color color;
	float position; // 0–1，从小到大。全部省略时均匀分布
} GradientStop;

// start 和 end 相对于视图大小，(0, 0) 为左上角，(1, 1) 为右下角。混色方式与 CAGradientLayer 一致。
typedef struct Gradient {
	GradientType type;
	SDL_FPoint start, end;
	int stop_count; // 至少 2 个
	GradientStop stops[GRADIENT_MAX_STOPS];
} Gradient;

typedef enum PointerPhase {
	POINTER_MOVED,
	POINTER_DOWN,
	POINTER_UP
} PointerPhase;

// 指针移动，或者按下、松开左键。
typedef struct PointerEvent {
	PointerPhase phase;
	float x, y;   // 与 view 的 x、y 使用同一坐标，已经换算过滚动、旋转和缩放
	bool held;    // 左键仍然按住
	bool over;    // 落在 view 或它的子视图上，没有被裁剪或挡住，也没有被子视图处理
	int clicks;   // 按下时，在同一位置连续点击的次数
	SDL_Keymod mod;
	Uint64 time;  // 纳秒，与 view_update 的 now 同一时间轴

	// 以下由 handle_pointer 填写。
	bool handled; // 由这个视图响应，外层视图的 over 将为 false
	bool changed; // 画面有变化
	bool focus;   // 按下后获得键盘焦点，同时填写 target
	SDL_SystemCursor cursor; // 指针的形状
	// 整棵树都处理完之后再调用，所以里面可以增删视图。
	void SDLCALL (*action)(View *target);
	View *target;
} PointerEvent;

// 按下按键，按住不放时会重复发送。
typedef struct KeyEvent {
	SDL_Keycode key;
	SDL_Keymod mod;
	bool repeat;
	bool focused; // view 有焦点。否则是在寻找响应快捷键的视图
	Uint64 time;  // 纳秒

	// 以下由 handle_key 填写，含义与 PointerEvent 相同。
	bool handled;
	bool changed;
	void SDLCALL (*action)(View *target);
	View *target;
} KeyEvent;

// 输入的文字。用输入法时先收到组字中的内容，每次都是全部内容，为空表示取消，最后收到确定的文字。
typedef struct TextEvent {
	const char *text;
	bool composing;
	int start, length; // 组字时正在选字的范围，以字符为单位，没有时为 -1

	// 以下由 handle_text 填写，含义与 PointerEvent 相同。
	bool changed;
	void SDLCALL (*action)(View *target);
	View *target;
} TextEvent;

// 能否用键盘切换到这个视图。
typedef enum FocusRule {
	FOCUS_NONE,
	FOCUS_SYSTEM, // 系统打开“键盘导航”时可以，适合按钮
	FOCUS_ALWAYS  // 总是可以，适合输入框
} FocusRule;

typedef struct View {
  View *parent;
	View *first_child;
	View *last_child;
	View *prev_sibling;
	View *next_sibling;

	ViewType type;

	float x, y;
	float width, height;
	float min_width, max_width;
	float min_height, max_height;
	float actual_min_width, actual_min_height;
	float spacing;
	EdgeInset padding;
	float alignment_x;
	float alignment_y;
	SizingRule sizing_rule_horizontal, sizing_rule_vertical;
	enum Axis axis;

	SDL_Color background_color;
	const Gradient *background_gradient; // 借用，可以由多个视图共用。设置后代替 background_color
	CornerRadii corner_radius; // 左上、右上、左下、右下，传给 Metal 时按顺时针排列
	float opacity;          // 当前节点及全部子视图作为整体的透明度，view_init 默认设为 1
	bool clip_to_bounds;    // 将内容和子视图裁剪到边框以内（含圆角），默认 false
	// 以中心为原点旋转和缩放，包括全部子视图。只影响显示，不影响布局。
	float rotation;         // 顺时针角度
	float scale_x, scale_y; // view_init 默认设为 1，负数为镜像
	// 设置后，自己和子视图的每次变化都带动画，不需要 animation_begin。窗口大小改变时直接跟随。
	Animation animation;
	Uint32 transition;      // 在动画中添加和移除时的效果，ViewTransition 的组合，默认淡入淡出
	ViewAnimator *animator; // 正在进行的动画，由 Animation.c 管理
	bool displayed;         // 已经绘制过。第一次显示时位置和大小直接到位，不带动画
	Shadow shadow;
	Border border;
	FocusRule focus_rule;   // 默认不接收键盘
	bool focused;           // 正在接收键盘，用 focus_set 修改
	bool shows_focus_ring;  // 有焦点时在边缘外显示焦点框，view_init 默认开启。关闭后仍然可以获得焦点

	Size SDLCALL (*fitting_size)(View* view, float width, float height);
	float SDLCALL (*get_min_width)(View *view);
	float SDLCALL (*get_min_height)(View *view);
	// 只绘制节点自己的内容。背景、边框、阴影和子视图由 View 统一处理。
	bool SDLCALL (*draw_content)(const View *view, ViewDrawContext *ctx);
	// 随时间变化的内容（如动图）在这里更新，now 为纳秒。画面有变化时返回 true。
	// 之后还需要更新时，用 view_request_update 把时间记到 next，否则主循环会一直休眠到有输入为止。
	bool SDLCALL (*update)(View *view, Uint64 now, Uint64 *next);
	// 每次指针事件都会调用，包括指针不在 view 上时，这样才能结束之前的按下或悬停。
	void SDLCALL (*handle_pointer)(View *view, PointerEvent *event);
	void SDLCALL (*handle_key)(View *view, KeyEvent *event);
	void SDLCALL (*handle_text)(View *view, TextEvent *event); // 只发送给有焦点的视图
	void SDLCALL (*focus_changed)(View *view); // focused 改变之后调用
	void SDLCALL (*animatable)(View *view, AnimatableList *list); // 登记自己的数值和颜色，让它们也能带动画
	void SDLCALL (* deinit)(View *view); // 释放内容，不包括子视图和 view 本身
	bool allocated; // 由 *_create 创建，view_destroy 会释放它的内存

} View;

// MARK: ---LifeCycle---
View *view_create(void);
void view_init(View *view);
// 释放 view 和它的全部子视图，并从父视图中移除。用 *_create 创建的连同内存一起释放，
// 用 *_init 初始化的只释放内容，之后需要重新 init 才能使用。
void view_destroy(View *view);
// 播放移除的动画后再释放，动画由 animation_begin 或父视图的 animation 决定，没有动画时立即释放。
void view_destroy_animated(View *view);
void view_remove_subview(View *self, View *subview);
void view_add_subview(View *self, View *subview); // 已经在其他视图中时会先移除
void view_insert_subview_left(View *self,  View *subview, View *target_view);
void view_insert_subview_right(View *self, View *subview, View* target_view);

// MARK: ---Layout---
void view_fit_width(View *view);
void view_grow_shrink_width(View *view);
void view_fit_height(View *view);
void view_grow_shrink_height(View *view);
void view_align_view(View *view);
void view_layout(View *view);

// MARK: ---Transform---
// 把父视图中的位置或位移，换算到 view 没有旋转和缩放时的坐标，用于判断点击位置。
SDL_FPoint view_to_local(const View *view, SDL_FPoint point);
SDL_FPoint view_to_local_delta(const View *view, SDL_FPoint delta);

// MARK: ---Window---
// 1 个逻辑单位等于多少窗口坐标。macOS 和 Wayland 的窗口坐标就是逻辑坐标，总是 1。
// Windows 和 X11 的窗口坐标是物理像素，等于系统的缩放比例，如 150% 时为 1.5。
// View 的坐标都是逻辑单位，view_handle_event 会自动换算，只有自己读写窗口坐标时才需要它。
float view_get_window_unit(SDL_Window *window);
// 让 root 铺满窗口。窗口的大小或缩放比例变化后调用，之后需要重新 view_layout。
bool view_fit_window(View *root, SDL_Window *window);

// MARK: ---Event---
// 把窗口的所有事件交给它，处理滚动、滚动条、按钮点击、键盘和文字输入。返回 true 时需要重新 view_draw。
// 不会重新布局，点击回调里改变了文字或大小时，由调用方执行 view_layout。
bool view_handle_event(View *root, const SDL_Event *event);
bool view_contains(const View *view, SDL_FPoint point); // point 与 view 的 x、y 使用同一坐标
bool view_is_hidden(const View *view); // 完全透明或缩放为 0，不响应任何事件

// MARK: ---Draw---
bool view_draw_shadow(const View *view, ViewDrawContext *ctx);
bool view_draw_background(const View *view, ViewDrawContext *ctx);
// 物理像素范围 bounds 是否与可见区域相交，用来跳过看不见的内容。
bool view_is_visible(const ViewDrawContext *ctx, SDL_FRect bounds);
bool view_clip_to_bounds(const View *view, ViewDrawContext *ctx);

// 绘制顺序由 View 决定，所有坐标已经由 view_layout 转为窗口坐标。
bool view_draw_tree(const View *view, ViewDrawContext *ctx);

// 更新整棵树的动态内容，每帧调用一次。返回 true 时需要重新 view_draw，不需要重新布局。
// now 使用 renderer_wait_frame 的返回值，单位为纳秒，与 SDL_GetTicksNS 同一时间轴。
// next 返回下次需要更新的时间，传给 renderer_wait_frame。没有动画时为 VIEW_UPDATE_NEVER。
bool view_update(View *root, Uint64 now, Uint64 *next);

#define VIEW_UPDATE_NEVER SDL_MAX_UINT64

// 请求在 time 时再次更新。传入 now 表示下一次屏幕刷新就要更新。
static inline void view_request_update(Uint64 *next, Uint64 time) {
	if (time < *next) *next = time;
}

bool view_prepare_draw(View *root, Renderer *renderer);
bool view_redraw(Renderer *renderer);

// 首帧或视图变化后绘制整棵树。未变化的帧可直接 view_redraw，复用之前的命令。
static inline bool view_draw(View *root, Renderer *renderer) {
	return view_prepare_draw(root, renderer) && view_redraw(renderer);
}
