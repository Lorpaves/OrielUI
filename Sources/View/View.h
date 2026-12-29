#pragma once

#include <stdio.h>
#include <SDL3/SDL.h>
#include "Animation.h"
#include "Graphics/BlendMode.h"
#include "Graphics/Glass.h"
#include "Graphics/Gradient.h"
#include "Graphics/Material.h"
#include "Graphics/SystemColor.h"
#include <stddef.h>

// 控件和 View 之间的转换：AS_VIEW(button) 得到其中的 View，TO_VIEW(view, Button) 反过来。
#if defined(_MSC_VER) && !defined(__clang__)
// MSVC 没有下面的扩展，base 总是第一个成员，可以直接转换。
#define AS_VIEW(ptr) ((View *)(ptr))
#else
#define AS_VIEW(ptr) __builtin_choose_expr( \
		__builtin_types_compatible_p(__typeof__(ptr), View*), \
		(ptr), \
		(&(ptr)->base) \
		)
#endif

#define TO_VIEW(ptr, Type) \
	((Type *)((char *)(ptr) - offsetof(Type, base)))

typedef struct View View;
typedef struct Renderer Renderer;
typedef struct Path Path;
typedef struct Menu Menu;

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
	bool dark;        // 当前视图为深色外观，用 color_resolve 换算动态颜色。view_draw_* 会自动处理
	Uint32 mask;    // 圆角裁剪，指向 RenderList.clips，0 表示没有
	// 现在的坐标怎样换算到窗口中的物理像素，依次为 x、y 方向的单位向量和原点。旋转和缩放过的视图中，毛玻璃按它取景。
	SDL_FPoint to_window[3];
} ViewDrawContext;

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
	// 按画出的内容的形状，包括子视图，如图标、文字和透明的图片。默认为视图的圆角矩形，
	// 不需要先画到离屏纹理，有背景的卡片和按钮用默认的更快。
	bool follows_content;
} Shadow;

// 按下液态玻璃时的变化，由 view_press_glass 填写。
typedef struct GlassPress {
	float scale;      // 放大的比例，0 为没有放大
	float glow;       // 手指处的光
	float shade;      // 整体变亮多少，负数为变暗
	SDL_FPoint point; // 手指的位置，相对于视图的中心
} GlassPress;

typedef struct Border {
	float width;
	SDL_Color color;
} Border;

typedef struct {
	float top_left, top_right, bottom_left, bottom_right;
} CornerRadii;

// 与 NSView 的 appearance 相同。
typedef enum Appearance {
	APPEARANCE_INHERIT, // 与父视图相同，最外层的视图跟随系统
	APPEARANCE_LIGHT,
	APPEARANCE_DARK
} Appearance;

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
	bool right;   // 右键。只发送给 right_mouse_down、menu_for_event 和正在显示的菜单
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

// 布局的步骤，按这个顺序进行。
typedef enum LayoutStep {
	LAYOUT_PREPARE, // 布局开始，可以增删子视图
	LAYOUT_WIDTH,   // 自己的宽度已经确定，分配子视图的宽度
	LAYOUT_HEIGHT,  // 自己的高度已经确定，分配子视图的高度
	LAYOUT_POSITION // 设置子视图的 x 和 y
} LayoutStep;

// 视图作为富文本的附件时，由 AttributedLabel 填写。
typedef struct AttachmentState {
	bool active;      // 位置由文字决定，动画途中跟随文字，自己不带动画
	bool listed;      // 仍在文字中，布局时使用
	bool omitted;     // 没有显示，如所在的文字超出了 max_lines，或者是列表中等待重复使用的行
	float alignment;  // 所在的一行怎样对齐，0 为左侧，1 为右侧
	SDL_FPoint shift; // 显示的位置与布局位置的距离，如动画途中的附件、停在列表顶部的标题
} AttachmentState;

// 上次布局的结果，由 View 管理。
typedef struct LayoutCache {
	bool valid;                  // 自己和子视图之后都没有标记过，结果仍然有效
	float x, y, width, height;   // 最终的位置和大小
	float fit_width, fit_height; // 适合内容的大小，父视图分配空间之前
} LayoutCache;

typedef struct ScrollGesture ScrollGesture;

// 能滚动子视图的视图（如 ScrollView）提供的功能。布局、事件和焦点通过它滚动，不需要知道是哪一种视图。
typedef struct ViewScrolling {
	// 能否沿 axis 滚动。能滚动的方向上不压缩子视图，自己则可以缩小到 min_width、min_height。
	bool SDLCALL (*scrolls)(const View *view, Direction axis);
	SDL_FPoint SDLCALL (*get_offset)(const View *view); // 子视图向左上移动的距离
	// 布局后告知内容的大小。layout_subviews 返回 true 时不调用，由视图自己决定。
	void SDLCALL (*set_content)(View *view, float width, float height);
	// 滚动到能看见 rect 为止，返回滚动结束后的位置。rect 与子视图的 x、y 使用同一坐标。
	SDL_FPoint SDLCALL (*reveal)(View *view, SDL_FRect rect);
	// 处理整棵树的滚轮和触控板手势，返回 true 时需要重新绘制。
	bool SDLCALL (*handle_gesture)(View *root, const ScrollGesture *gesture);
} ViewScrolling;

typedef struct View {
  View *parent;
	View *first_child;
	View *last_child;
	View *prev_sibling;
	View *next_sibling;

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

	// 外观，包括全部子视图。动态颜色（见 SystemColor.h）、动态材质和液态玻璃随它变化，系统切换后立即重新绘制。
	// 颜色都写死为浅色的程序，把最外层的视图设为 APPEARANCE_LIGHT。
	Appearance appearance;
	SDL_Color background_color;
	const Gradient *background_gradient; // 借用，可以由多个视图共用。设置后代替 background_color
	// 毛玻璃：模糊后面已经画好的内容，画在 background_color 和渐变的下面，它们一般留空。借用，一般用 material_get 得到。
	// 只能模糊同一个窗口中的内容，不包括窗口后面的桌面。每一块都需要单独模糊，不要在列表的每一行中使用。
	const Material *background_material;
	bool merges_glass;   // 把里面的液态玻璃画成一个整体，靠近时连在一起，由 GlassEffectContainerView 设置
	float glass_spacing; // 相距多少时开始互相靠拢，一半时连上
	const GlassEffect *background_glass; // 液态玻璃，由 GlassEffectView 设置，不能与 background_material 同时使用
	GlassPress glass_press;
	CornerRadii corner_radius; // 左上、右上、左下、右下，传给 Metal 时按顺时针排列
	// 与 NSView 的 hidden 相同，包括全部子视图：不显示，不响应点击和键盘，排列子视图时也不占位置（与 NSStackView 相同）。
	// 改变后需要 view_set_needs_layout。不能带动画，需要淡出时先改变 opacity，在 animation_on_complete 中隐藏。
	bool hidden;
	// 不参与父视图的排列，占满父视图，里面的位置由自己的 layout_subviews 决定，相当于 NSStackView 中不在 arrangedSubviews 的子视图。
	// 添加到最外层时，最先收到按键。用于菜单等盖在上面的内容。
	bool floating;
	float opacity;          // 当前节点及全部子视图作为整体的透明度，view_init 默认设为 1。为 0 时仍然响应点击和键盘
	bool clip_to_bounds;    // 将内容和子视图裁剪到边框以内（含圆角），默认 false
	// 按任意形状裁剪整个视图，包括背景、边框和子视图，也不响应形状以外的点击。阴影按裁剪后的形状。
	// 借用，可以由多个视图共用。clip_view_box 和 clip_even_odd 与 Shape 的 view_box 和 even_odd 相同。
	const Path *clip_path;
	SDL_FRect clip_view_box;
	bool clip_even_odd;
	struct PathCache *clip_cache; // 由 ViewDraw.c 管理
	// 以中心为原点旋转和缩放，包括全部子视图。只影响显示，不影响布局。
	float rotation;         // 顺时针角度
	float scale_x, scale_y; // view_init 默认设为 1，负数为镜像
	// 设置后，自己和子视图的每次变化都带动画，不需要 animation_begin。窗口大小改变时直接跟随。
	Animation animation;
	Uint32 transition;      // 在动画中添加和移除时的效果，ViewTransition 的组合，默认淡入淡出
	bool leaves_below;      // 正在消失的子视图画在其他子视图下面，默认画在最上面
	ViewAnimator *animator; // 正在进行的动画，由 Animation.c 管理
	bool displayed;         // 已经绘制过。第一次显示时位置和大小直接到位，不带动画
	LayoutCache layout;
	SDL_FRect drawn_bounds; // 最近一次绘制时，自己连同子视图画出的范围，用来跳过屏幕以外的部分
	Shadow shadow;
	// 内阴影，画在背景上面、边框以内，让视图看起来凹下去，与 SwiftUI 的 .shadow(.inner(…)) 相同。
	// offset_y 为正时上边更深。按圆角矩形计算，不使用 follows_content。
	Shadow inner_shadow;
	// 与后面的画面混合，包括全部子视图和阴影，与 SwiftUI 的 blendMode 相同。只包括同一个窗口中的内容。
	// 每一个都需要单独取出后面的画面，不要在列表的每一行中使用。改变时直接切换，没有动画。
	BlendMode blend_mode;
	Border border;
	FocusRule focus_rule;   // 默认不接收键盘
	bool focused;           // 正在接收键盘，用 focus_set 修改
	bool shows_focus_ring;  // 有焦点时在边缘外显示焦点框，view_init 默认开启。关闭后仍然可以获得焦点
	AttachmentState attachment;

	// 内容的大小。返回负数时按子视图计算，与没有设置时相同。get_min_width 和 get_min_height 也一样。
	Size SDLCALL (*fitting_size)(View* view, float width, float height);
	float SDLCALL (*get_min_width)(View *view);
	float SDLCALL (*get_min_height)(View *view);
	// 自己决定子视图的大小和位置，返回 true 时不再按 axis 排列。之前子视图已经算好了适合内容的大小。
	// ScrollView 返回 true 时，在 LAYOUT_POSITION 中用 scroll_view_set_content 设置内容的大小。
	bool SDLCALL (*layout_subviews)(View *view, LayoutStep step);
	// 每次绘制之前调用，可以增删子视图，但需要自己用 view_attach_subview 和 view_layout_in 完成布局。
	void SDLCALL (*prepare_draw)(View *view);
	// 只绘制节点自己的内容。背景、边框、阴影和子视图由 View 统一处理。
	// 设置了 clip_to_bounds 时，整个视图在屏幕以外就不会调用。
	bool SDLCALL (*draw_content)(const View *view, ViewDrawContext *ctx);
	// 随时间变化的内容（如动图）在这里更新，now 为纳秒。画面有变化时返回 true。
	// 之后还需要更新时，用 view_request_update 把时间记到 next，否则主循环会一直休眠到有输入为止。
	bool SDLCALL (*update)(View *view, Uint64 now, Uint64 *next);
	// 与 NSView 的 hitTest: 相同：返回 point 处响应点击和滚动的视图，可以是自己或子视图，返回 NULL 时由下面的视图响应。
	// 没有设置时为 view_default_hit_test。point 与 view 的 x、y 使用同一坐标，已经换算过旋转和缩放。
	// 占满窗口的空容器也会挡住下面的视图，用来放置弹窗时，可以让空白处不响应：
	//
	//	View *hit = view_default_hit_test(view, point);
	//	return hit == view ? NULL : hit;
	View *SDLCALL (*hit_test)(View *view, SDL_FPoint point);
	// 与 NSView 的 menu 相同，在自己或子视图上点右键时弹出，macOS 上包括按住 Control 点击。里面的视图没有菜单时使用外层的。
	// 用 menu_create 创建，见 Menu.h。借用，可以由多个视图共用。
	Menu *menu;
	// 与 menuForEvent: 相同，设置后代替 menu，可以根据点击的位置返回不同的菜单，返回 NULL 时使用外层的。
	Menu *SDLCALL (*menu_for_event)(View *view, PointerEvent *event);
	// 与 rightMouseDown: 相同，自己处理右键时设置 event->handled，就不会弹出菜单。
	void SDLCALL (*right_mouse_down)(View *view, PointerEvent *event);
	// 每次指针事件都会调用，包括指针不在 view 上时，这样才能结束之前的按下或悬停。
	void SDLCALL (*handle_pointer)(View *view, PointerEvent *event);
	void SDLCALL (*handle_key)(View *view, KeyEvent *event);
	void SDLCALL (*handle_text)(View *view, TextEvent *event); // 只发送给有焦点的视图
	void SDLCALL (*focus_changed)(View *view); // focused 改变之后调用
	void SDLCALL (*animatable)(View *view, AnimatableList *list); // 登记自己的数值和颜色，让它们也能带动画

	// 以下由控件按需要设置，都可以省略。View 不知道有哪些控件，只通过它们了解控件的特点。
	const ViewScrolling *scrolling; // 能滚动子视图时设置
	bool wraps_content;             // 内容会按宽度换行，高度固定时也要调用 fitting_size
	bool draws_single_layer;        // draw_content 画出的内容互相不重叠，半透明时不必先合成
	float SDLCALL (*get_opacity)(const View *view); // 显示时再乘上的透明度，如禁用的按钮
	bool SDLCALL (*can_focus)(const View *view);    // 现在能否获得焦点，如禁用时不能。先满足 focus_rule 才会调用
	bool SDLCALL (*draw_above)(const View *view, ViewDrawContext *ctx); // 画在子视图上面的内容，如滚动条
	// draw_content 画出的范围，用来跳过屏幕以外的视图。bounds 已经填写为视图和它的四周，超出时再扩大。
	// 返回 false 表示在屏幕以外也要绘制。没有设置时，只有设置了 clip_to_bounds 才会跳过。
	bool SDLCALL (*get_drawn_bounds)(const View *view, SDL_FRect *bounds);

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
// 重新布局整棵树，不需要标记。
void view_layout(View *view);

// 只重新布局改变了的部分，适合视图很多的时候：修改之后标记，绘制之前调用一次 view_layout_if_needed。
//
//	label->text = "新的文字";
//	view_set_needs_layout(&label->base);
//	...
//	if (view_layout_if_needed(root)) view_draw(root, renderer);
//
// 修改了文字、字体、大小、边距、对齐等影响布局的内容时都要标记，漏掉时画面不会更新。
// 增删子视图、label_set_font 和 view_fit_window 会自动标记。只改变颜色、透明度、旋转等不需要。
void view_set_needs_layout(View *view);
// root 为最外层的视图。没有标记时什么也不做，返回 false。
bool view_layout_if_needed(View *root);
// 查找漏掉的标记，用于调试：在 view_layout_if_needed 之后调用，重新布局整棵树，返回一个结果不同的视图，没有时返回 NULL。
View *view_find_stale_layout(View *root);
// 按指定的位置和大小布局 view 和它的子视图，不影响父视图。高度小于 0 时使用适合内容的高度。
void view_layout_in(View *view, SDL_FRect frame);
// 与 view_add_subview 和 view_remove_subview 相同，但不标记布局，也没有动画，由调用者自己布局。
void view_attach_subview(View *self, View *subview);
void view_detach_subview(View *subview);
// 播放消失的动画后销毁 subview。现在没有动画时返回 false，subview 仍然是子视图。
bool view_dismiss_subview(View *subview);

// MARK: ---Transform---
// 把父视图中的位置或位移，换算到 view 没有旋转和缩放时的坐标，用于判断点击位置。
SDL_FPoint view_to_local(const View *view, SDL_FPoint point);
SDL_FPoint view_to_local_delta(const View *view, SDL_FPoint delta);

// view 中的位置换算到最外层的视图，也就是窗口中的位置，以及反过来。包括滚动、旋转和缩放，与 convertPoint:toView: 相同。
SDL_FPoint view_convert_to_root(const View *view, SDL_FPoint point);
SDL_FPoint view_convert_from_root(const View *view, SDL_FPoint point);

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
bool view_is_dark(const View *view); // 与 NSView 的 effectiveAppearance 相同，是否为深色
bool view_is_hidden(const View *view); // 自己隐藏、缩放为 0 或所在的文字没有显示，不响应任何事件
// point 处响应点击和滚动的视图，没有时返回 NULL。point 使用 view 的父视图的坐标，view 为最外层时就是窗口中的位置。
View *view_hit_test(View *view, SDL_FPoint point);
// 由 Menu.c 设置，View 不需要知道菜单怎样显示。point 为最外层视图中的位置，menu 为 NULL 时关闭正在显示的菜单。
void view_set_menu_presenter(void SDLCALL (*present)(Menu *menu, View *view, SDL_FPoint point));
// 没有设置 hit_test 时的做法，相当于 [super hitTest:]：最上面的子视图优先，都没有时为自己。
// 只响应 view 的范围以内，子视图超出的部分即使显示出来也点不到。
View *SDLCALL view_default_hit_test(View *view, SDL_FPoint point);

// MARK: ---Draw---
bool view_draw_shadow(const View *view, ViewDrawContext *ctx);
bool view_draw_background(const View *view, ViewDrawContext *ctx);
// 按下或松开液态玻璃：带弹簧动画略微放大，手指处有淡淡的光，数值与 macOS 一致。由控件在按下和松开时各调用一次。
// point 为手指的位置，与 view 的 x、y 使用同一坐标。shade 为按住时整体变亮多少。
void view_press_glass(View *view, bool pressed, SDL_FPoint point, float shade);
// 物理像素范围 bounds 是否与可见区域相交，用来跳过看不见的内容。
bool view_is_visible(const ViewDrawContext *ctx, SDL_FRect bounds);
bool view_clip_to_bounds(const View *view, ViewDrawContext *ctx);
// 内容只画在视图以内或边缘附近时，用作 get_drawn_bounds。
bool SDLCALL view_draws_nearby(const View *view, SDL_FRect *bounds);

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
