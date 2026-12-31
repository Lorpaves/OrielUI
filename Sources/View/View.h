#pragma once

#include <stdio.h>
#include <SDL3/SDL.h>
#include "Animation.h"
#include "Graphics/Background.h"
#include "Graphics/BlendMode.h"
#include "Graphics/Filter.h"
#include "Responder.h"
#include "Graphics/SystemColor.h"
#include "Graphics/Transform.h"
#include "ViewClass.h"
#include <stddef.h>

// 控件转为 View 用各自的 *_as_view 函数。反向转换只在已知具体类型时使用。
#define TO_VIEW(ptr, Type) \
	((Type *)((char *)(ptr) - offsetof(Type, base)))

typedef struct View View;
typedef struct Renderer Renderer;
typedef struct Path Path;

// 同一棵树的所有节点共用本次绘制的资源和屏幕缩放比例。
struct ViewDrawContext {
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
	// 代替 COLOR_LABEL 和 COLOR_TEXT 的颜色，a 为 0 时不代替，与 NSCell 的 backgroundStyle 相同。
	// 控件在 draw_content 中设置，只影响自己的内容和子视图，如选中的一段变成强调色之后，里面的文字和图标变成白色。
	SDL_Color label_color;
	const View *punched; // 这个视图已经在外层透出桌面，见 ViewDraw.c
	TransformMatrix to_window; // 现在的坐标怎样换算到窗口中的物理像素。旋转和缩放过的视图中，毛玻璃按它取景
};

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

typedef struct Shadow {
	SDL_Color color;
	float radius;
	float offset_x, offset_y;
	float opacity;
	// 按画出的内容的形状，包括子视图，如图标、文字和透明的图片。默认为视图的圆角矩形，
	// 不需要先画到离屏纹理，有背景的卡片和按钮用默认的更快。
	bool follows_content;
} Shadow;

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

// 上次布局的结果，由 View 管理。
typedef struct LayoutCache {
	bool valid;                  // 自己和子视图之后都没有标记过，结果仍然有效
	float x, y, width, height;   // 最终的位置和大小
	float fit_width, fit_height; // 适合内容的大小，父视图分配空间之前
} LayoutCache;

// 由 View 管理的状态，应用和控件不要使用。
typedef struct ViewInternal {
	ViewAnimator *animator;       // 正在进行的动画，见 Animation.c
	struct PathCache *clip_cache; // clip_path 的形状，见 ViewDraw.c
	LayoutCache layout;
	SDL_FRect drawn_bounds;       // 最近一次绘制时，自己连同子视图画出的范围，用来跳过屏幕以外的部分
	bool displayed;               // 已经绘制过。第一次显示时位置和大小直接到位，不带动画
	bool hover_pending;           // 见 ViewEvent.c
	Uint8 state;                  // 已经告诉过视图的状态，见 ViewState.c
	bool needs_display;           // 只用于最外层的视图，所在的窗口需要重新绘制，见 ViewEvent.c
	bool follows_window_state;    // 只用于最外层的视图，窗口激活或者不再激活时需要重新绘制，见 view_window_is_active
	bool destroying;
	SDL_WindowID window;          // 只用于最外层的视图，属于哪个窗口，没有时为 0
	struct View *next_removed;
	size_t references; // 堆对象的强引用数；栈上和嵌入的视图为 0
	void *context;
	void (SDLCALL *destroy_context)(void *);
	struct ViewAssociation *associations; // 见 view_set_associated_object
} ViewInternal;

typedef struct View {
	View *parent;
	View *first_child;
	View *last_child;
	View *prev_sibling;
	View *next_sibling;

	const ViewClass *view_class; // 怎样排列、绘制和更新，由控件设置，可以由多个视图共用。省略时为普通的视图，见 ViewClass.h

	// MARK: ---布局---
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
	// 与 NSView 的 hidden 相同，包括全部子视图：不显示，不响应点击和键盘，排列子视图时也不占位置（与 NSStackView 相同）。
	// 改变后需要 view_set_needs_layout。不能带动画，需要淡出时先改变 opacity，在 animation_on_complete 中隐藏。
	bool hidden;
	// 不参与父视图的排列，占满父视图，里面的位置由自己的 layout_subviews 决定，相当于 NSStackView 中不在 arrangedSubviews 的子视图。
	// 添加到最外层时，最先收到按键。用于菜单等盖在上面的内容。
	bool floating;
	// 全部子视图向左上移动的距离，与 NSView 的 bounds.origin 相同，ScrollView 用它滚动。单位与子视图相同，不受 ScrollView 的放大影响。
	// 只影响显示和点击的位置，不影响布局。改变时直接到位，之后调用 view_set_needs_display。
	SDL_FPoint bounds_origin;

	// MARK: ---外观---
	// 包括全部子视图。动态颜色（见 SystemColor.h）、动态材质和液态玻璃随它变化，系统切换后立即重新绘制。
	// 颜色都写死为浅色的程序，把最外层的视图设为 APPEARANCE_LIGHT。
	Appearance appearance;
	Background background; // 纯色、渐变、毛玻璃或液态玻璃，见 Background.h
	CornerRadii corner_radius; // 左上、右上、左下、右下，传给 Metal 时按顺时针排列
	Border border;
	Shadow shadow;
	// 内阴影，画在背景上面、边框以内，让视图看起来凹下去，与 SwiftUI 的 .shadow(.inner(…)) 相同。
	// offset_y 为正时上边更深。按圆角矩形计算，不使用 follows_content。
	Shadow inner_shadow;
	float opacity;          // 当前节点及全部子视图作为整体的透明度，view_init 默认设为 1。为 0 时仍然响应点击和键盘
	// 与后面的画面混合，包括全部子视图和阴影，与 SwiftUI 的 blendMode 相同。只包括同一个窗口中的内容。
	// 每一个都需要单独取出后面的画面，不要在列表的每一行中使用。改变时直接切换，没有动画。
	BlendMode blend_mode;
	bool clip_to_bounds;    // 将内容和子视图裁剪到边框以内（含圆角），默认 false
	// 按任意形状裁剪整个视图，包括背景、边框和子视图，也不响应形状以外的点击。阴影按裁剪后的形状。
	// 借用，可以由多个视图共用。clip_view_box 和 clip_even_odd 与 Shape 的 view_box 和 even_odd 相同。
	const Path *clip_path;
	SDL_FRect clip_view_box;
	bool clip_even_odd;
	// 按渐变的不透明度淡出整个视图，包括背景、边框和子视图，颜色不起作用，与 CALayer 的 mask 设为 CAGradientLayer 相同。
	// 借用，start 和 end 相对于视图的大小。超出视图的部分不显示，阴影按淡出之后的样子，淡出的地方仍然响应点击。
	// 每一个都需要先画到离屏纹理，不要在列表的每一行中使用。滚动到边缘时淡出使用 ScrollView 的 edge_fade。
	const Gradient *mask_gradient;
	// 滤镜，如模糊和变灰，处理整个视图画完之后的样子，与 NSView 的 contentFilters 相同，用法见 Filter.h。
	// 之后再按 clip_to_bounds、clip_path 和 mask_gradient 裁剪，所以打开 clip_to_bounds 时（Image 默认打开）模糊不会超出视图。
	// 阴影按处理之后的样子，不影响点击。需要多画几次，不要在列表的每一行中使用。
	FilterList content_filters;
	// 模糊整个视图，标准差，逻辑单位，默认为 0。相当于在 content_filters 中加上 FILTER_BLUR，可以同时使用。
	// 只模糊后面的画面时使用 background_material。
	float blur_radius;

	// MARK: ---变换---
	// 旋转、缩放、平移和透视，与 CALayer 的 transform 相同，见 Transform.h，如 card->transform.rotation = 45。
	// 包括全部子视图，只影响显示和点击的位置，不影响布局。里面的视图不会超出这个平面，也不会互相穿过。
	Transform transform;
	SDL_FPoint anchor_point; // 变换的原点，相对于视图的大小，(0, 0) 为左上角，view_init 默认设为中心 (0.5, 0.5)。改变它不会移动视图
	bool double_sided;       // 背对着观看者时是否显示，view_init 默认开启。做成有两面的卡片时，两面都关闭

	// MARK: ---动画---
	// 设置后，自己和子视图的每次变化都带动画，不需要 animation_begin。窗口大小改变时直接跟随。
	Animation animation;
	Uint32 transition;      // 在动画中添加和移除时的效果，ViewTransition 的组合，默认淡入淡出
	bool leaves_below;      // 正在消失的子视图画在其他子视图下面，默认画在最上面

	// MARK: ---事件---
	const ViewResponder *responder;   // 响应事件的方法，由控件设置，可以由多个视图共用，见 Responder.h
	GestureRecognizer *gestures;      // 用 view_add_tap_gesture 等添加
	bool user_interaction_enabled;    // 与 UIView 相同，关闭后自己和子视图都不响应点击，由下面的视图响应。view_init 默认开启
	FocusRule focus_rule;             // 能否成为第一响应者，默认不能
	bool shows_focus_ring;            // 为第一响应者时在边缘外显示焦点框，view_init 默认开启
	Menu *menu;                       // 在自己或子视图上点右键时弹出，macOS 上包括按住 Control 点击。用 menu_create 创建，借用
	SDL_SystemCursor cursor;          // 指针在上面时的形状，如 SDL_SYSTEM_CURSOR_POINTER，自己的图片见 Cursor.h。里面的视图优先
	// 指针停一会儿之后显示的提示，与 NSView 的 toolTip 相同，借用，需要复制时用 view_set_tool_tip 设置。里面的视图优先，内容会变化时使用 string_for_tool_tip。
	// 画在窗口以内，在指针的下面，放不下时在上面。很长时自动换行。
	const char *tool_tip;
	bool is_first_responder;          // 只读，正在接收键盘，用 view_become_first_responder 修改
	bool hovered;                     // 只读，指针在自己或子视图上

	// MARK: ---由父视图填写---
	// 自己安排子视图的父视图使用，如列表和富文本，移除时恢复为默认值。
	bool omitted;        // 现在不显示，如列表中等待重复使用的行。需要隐藏时使用上面的 hidden
	bool follows_parent; // 位置改变时直接到位，自己的 x 和 y 不带动画
	SDL_FPoint shift;    // 显示的位置与布局的位置相差多少，如停在列表顶部的标题

	ViewInternal internal;
} View;

// MARK: ---LifeCycle---
View *view_create(void);
void view_init(View *view);
// *_create 返回一份强引用。父视图和窗口各自持有内容，不接管调用者的引用。
// 不再使用时 view_release；最后一份引用释放后递归释放子视图。所有操作在 UI 线程进行。
// *_init 的栈上或嵌入视图不可单独持有，retain 返回 NULL，release 不做操作。
View *view_retain(View *view);
void view_release(View *view);
// 自定义控件用 malloc/calloc 分配、初始化后调用一次。View 必须是分配块的第一个成员。
void view_manage_allocation(View *view);

// 每个视图可关联一份上下文，供事件回调找回外部对象，不占用控件自己的 userdata。
// 替换、清除或最终销毁时调用 destroy_context 一次。传 NULL 只借用，不负责释放。
// 使用上下文的栈上控件也应调用 view_destroy，不能只调用控件的 *_deinit。
void view_set_context(View *view, void *context, void (SDLCALL *destroy_context)(void *));
static inline void *view_get_context(const View *view) { return view ? view->internal.context : NULL; }
// 让 view 持有一个对象，与 objc_setAssociatedObject 相同，用于控件复制的数据和需要保活的对象。key 只比较地址，一般用所在字段的地址。
// 替换时立即用 destroy 释放旧的，最终销毁时释放全部。value 为 NULL 时只释放旧的。内存不足，或者 view 正在销毁时，释放 value 并返回 false。
bool view_set_associated_object(View *view, const void *key, void *value, void (SDLCALL *destroy)(void *value));
void *view_get_associated_object(const View *view, const void *key); // 没有时为 NULL
// 复制 value 的 size 个字节并持有，返回副本。大小相同时覆盖原来的副本，地址不变。value 为 NULL 或者内存不足时返回 NULL，不再持有。
void *view_copy_associated_value(View *view, const void *key, const void *value, size_t size);
// 立即从树中移除并释放树持有的引用；独立的堆对象释放一份引用。外部引用请使用 view_release。
// 用 *_init 初始化的只释放内容，之后需要重新 init 才能使用。
void view_destroy(View *view);
// 播放移除的动画后再释放，动画由 animation_begin 或父视图的 animation 决定，没有动画时立即释放。
void view_destroy_animated(View *view);
// 移除时释放父视图的引用（有动画时在结束后释放）。重新添加时在父视图之间转移引用。
void view_remove_from_superview(View *view);
void view_add_subview(View *self, View *subview);
// 遍历时返回借用的视图，不修改引用计数。
static inline View *view_get_superview(const View *view) { return view ? view->parent : NULL; }
static inline View *view_get_first_subview(const View *view) { return view ? view->first_child : NULL; }
static inline View *view_get_next_sibling(const View *view) { return view ? view->next_sibling : NULL; }
void view_insert_subview_left(View *self,  View *subview, View *target_view);
void view_insert_subview_right(View *self, View *subview, View* target_view);

// 修改属性时自动标记布局或重绘。get_hidden 只读自己的 hidden，不同于命中测试用的 view_is_hidden。
static inline bool view_get_hidden(const View *view) { return view->hidden; }
static inline float view_get_opacity(const View *view) { return view->opacity; }
static inline EdgeInset view_get_padding(const View *view) { return view->padding; }
static inline float view_get_spacing(const View *view) { return view->spacing; }
static inline enum Axis view_get_axis(const View *view) { return view->axis; }
static inline CornerRadii view_get_corner_radii(const View *view) { return view->corner_radius; }
void view_set_hidden(View *view, bool hidden);
void view_set_opacity(View *view, float opacity);
void view_set_padding(View *view, EdgeInset padding);
void view_set_spacing(View *view, float spacing);
void view_set_axis(View *view, enum Axis axis);
void view_set_corner_radii(View *view, CornerRadii radii);
void view_set_size(View *view, float width, float height); // 这个方向为 SIZING_RULE_FIXED 时才起作用
void view_set_min_size(View *view, float width, float height);
void view_set_max_size(View *view, float width, float height); // 0 表示不限制
void view_set_sizing_rules(View *view, SizingRule horizontal, SizingRule vertical);
void view_set_alignment(View *view, float x, float y); // 子视图的位置，0–1
void view_set_border(View *view, Border border);
void view_set_shadow(View *view, Shadow shadow);
void view_set_inner_shadow(View *view, Shadow shadow);
void view_set_clip_to_bounds(View *view, bool clips);
void view_set_appearance(View *view, Appearance appearance);
void view_set_blend_mode(View *view, BlendMode mode);
void view_set_blur_radius(View *view, float radius);
void view_set_transform(View *view, Transform transform);
void view_set_anchor_point(View *view, SDL_FPoint point);
// 以下几项中的渐变、材质、玻璃、滤镜和文字都会复制，path 会多持有一份引用，返回之后调用者可以立即释放自己的。
// 直接修改 View 中同名的字段时仍然是借用，适合 static 的数据。view->menu 用 Menu.h 中的 view_set_menu 设置。
void view_set_background(View *view, Background background);
void view_set_mask_gradient(View *view, const Gradient *gradient); // NULL 表示没有，以下相同
void view_set_content_filters(View *view, const Filter *filters, int count);
void view_set_clip_path(View *view, Path *path, SDL_FRect view_box, bool even_odd);
bool view_set_tool_tip(View *view, const char *text); // 内存不足时返回 false，保留原来的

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
//	label_set_text(label, "新的文字");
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
// 没有设置 layout_subviews 时的做法，相当于 [super layout]：按 axis 依次排列子视图。返回内容的大小，包括 padding，只在 LAYOUT_POSITION 时有效。
// overflows_x 和 overflows_y 为 true 时，这个方向上不压缩子视图，内容可以比自己大，用于滚动。
Size view_default_layout_subviews(View *view, LayoutStep step, bool overflows_x, bool overflows_y);
// 子视图与四边的距离：padding 加上自己占用的边（见 get_occupied_edges）。自己排列子视图时用它代替 padding。
EdgeInset view_get_content_insets(const View *view);
// 按指定的位置和大小布局 view 和它的子视图，不影响父视图。高度小于 0 时使用适合内容的高度。
void view_layout_in(View *view, SDL_FRect frame);

// MARK: ---Transform---
// 把父视图中的位置或位移，换算到 view 没有旋转和缩放时的坐标，用于判断点击位置。
SDL_FPoint view_to_local(const View *view, SDL_FPoint point);
SDL_FPoint view_to_local_delta(const View *view, SDL_FPoint delta);

// view 中的位置换算到最外层的视图，也就是窗口中的位置，以及反过来。包括滚动、旋转和缩放，与 convertPoint:toView: 相同。
SDL_FPoint view_convert_to_root(const View *view, SDL_FPoint point);
SDL_FPoint view_convert_from_root(const View *view, SDL_FPoint point);

// 滚动外层的视图，让 view 中的 rect 显示出来，与 scrollRectToVisible: 相同。rect 与 view 的 x、y 使用同一坐标。
void view_scroll_rect_to_visible(const View *view, SDL_FRect rect);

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
// 与 hitTest:withEvent: 相同，point 处响应点击和滚动的视图，没有时返回 NULL。
// point 使用 view 的父视图的坐标，view 为最外层时就是窗口中的位置。
View *view_hit_test(View *view, SDL_FPoint point);
// 由 Menu.c 设置，View 不需要知道菜单怎样显示。point 为最外层视图中的位置，menu 为 NULL 时关闭正在显示的菜单。
void view_set_menu_presenter(void (SDLCALL *present)(Menu *menu, View *view, SDL_FPoint point));
// 由 MainMenu.c 设置。view 为第一响应者，没有时为最外层的视图。
// 窗口中没有视图响应快捷键时，最后调用 perform_key_equivalent。每个事件先交给 handle_event，返回 true 时已经处理。
void view_set_main_menu_handler(bool (SDLCALL *perform_key_equivalent)(View *view, const KeyPress *press), bool (SDLCALL *handle_event)(View *view, const SDL_Event *event));
// 所在的窗口，与 NSView 的 window 相同，没有添加到窗口中时为 NULL。自己创建 SDL 的窗口时，处理第一个事件之前也为 NULL。
SDL_Window *view_get_window(const View *view);
View *view_get_root(SDL_Window *window); // 窗口中最外层的视图，与 NSWindow 的 contentView 相同，已经销毁时为 NULL
// 主循环停在 SDL_PumpEvents 中时更新并绘制窗口，如打开了系统的菜单、正在拖到其他应用。
void view_refresh_window(SDL_Window *window);
void view_refresh_windows(void); // 全部窗口
// 没有设置 hit_test 时的做法，相当于 [super hitTest:]：最上面的子视图优先，都没有时为自己。
// 只响应 view 的范围以内，子视图超出的部分即使显示出来也点不到。
View *SDLCALL view_default_hit_test(View *view, SDL_FPoint point);

// MARK: ---Draw---
bool view_draw_shadow(const View *view, ViewDrawContext *ctx);
bool view_draw_background(const View *view, ViewDrawContext *ctx);
// 现在的外观中实际的颜色，见 color_get_components。需要广色域时，让这一帧改为浮点输出。
SDL_FColor view_resolve_color(const ViewDrawContext *ctx, SDL_Color color);
// 按下或松开作为背景的液态玻璃：带弹簧动画略微放大，手指处有淡淡的光，数值与 macOS 一致。由控件在按下和松开时各调用一次。
// glass 为背景使用的 GlassEffect，需要在 animatable 中用 animatable_add_glass 登记。
// point 为手指的位置，与 view 的 x、y 使用同一坐标。shade 为按住时整体变亮多少。
void view_press_glass(View *view, GlassEffect *glass, bool pressed, SDL_FPoint point, float shade);
// 所在的窗口是否激活，在 draw_content 中使用。没有激活时，控件用灰色代替强调色。改变之后会自动重新绘制。
bool view_window_is_active(const ViewDrawContext *ctx);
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

#define VIEW_UPDATE_NEVER 0xFFFFFFFFFFFFFFFFull

// 请求在 time 时再次更新。传入 now 表示下一次屏幕刷新就要更新。
static inline void view_request_update(Uint64 *next, Uint64 time) {
	if (time < *next) *next = time;
}

// 在 update 中调用：遍历全部视图之后再执行 method，里面可以增删视图，也可以销毁 view 自己。之前 view 已经销毁时不执行。
// update 途中不能改变视图的父子关系，所以由时间触发的回调都要这样调用，如按住步进器时连续改变数值。
void view_perform_after_update(View *view, void (SDLCALL *method)(View *view));

// MARK: ---存成图片---
// 把 view 连同子视图重新画成一张图片，与 NSView 的 cacheDisplayInRect:toBitmapImageRep: 相同。不需要正在显示，也不影响窗口中的画面。
// scale 为每个逻辑单位的像素数，如 2 为高分屏的清晰度，0 表示与窗口相同。用完后用 SDL_DestroySurface 释放，失败时返回 NULL。
//
//	SDL_Surface *surface = view_cache_display(card, renderer, 2);
//	IMG_SavePNG(surface, "card.png");
//
// 只包括 view 的范围，没有内容的地方是透明的；有阴影时，圆角外面会留下一点阴影。view 自己的 hidden、opacity、transform 和 blend_mode 不起作用，子视图的照常。
// 不包括焦点框和输入框的光标。毛玻璃只能透出 view 里面的内容。有 HDR 或广色域的内容时为浮点图片，可以直接用于 Image。
// 与 view_draw 相同，之前需要布局：没有添加到窗口中的视图先调用一次 view_layout。
// 需要等待显卡画完，不适合每帧调用，也不能在 draw_content 等绘制的途中调用。边长最大为 16384 像素。
SDL_Surface *view_cache_display(View *view, Renderer *renderer, float scale);
// 只画其中的一部分，或者比 view 大，如包括阴影。rect 与 view 的 x、y 使用同一坐标。
SDL_Surface *view_cache_display_in_rect(View *view, SDL_FRect rect, Renderer *renderer, float scale);
// 正在画到窗口，还是存成图片，与 NSGraphicsContext 的 currentContextDrawingToScreen 相同。
// 在自定义视图的 prepare_draw 和 draw_content 中使用：存成图片时不要改变视图的状态，也不要画光标等临时的内容。
bool view_is_drawing_to_screen(void);

bool view_prepare_draw(View *root, Renderer *renderer);
bool view_redraw(Renderer *renderer);

// 首帧或视图变化后绘制整棵树。未变化的帧可直接 view_redraw，复用之前的命令。
static inline bool view_draw(View *root, Renderer *renderer) {
	return view_prepare_draw(root, renderer) && view_redraw(renderer);
}
