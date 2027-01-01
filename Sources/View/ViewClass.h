#pragma once
#include "Accessibility.h"
#include "Graphics/Gradient.h"
#include <SDL3/SDL.h>

// 一种视图怎样排列、绘制和更新，相当于 NSView 的子类重写的方法。同一种视图共用一份，不需要的方法省略。
// 怎样响应点击和按键见 Responder.h。
//
//	static bool SDLCALL draw_content(const View *view, ViewDrawContext *ctx) { … }
//	static const ViewClass knob_class = {.draw_content = draw_content, .fitting_size = fitting_size};
//
//	void knob_init(Knob *knob) {
//		view_init(&knob->base);
//		knob->base.view_class = &knob_class;
//	}
//
// 在已有控件的基础上修改时，用 view_class_inherit 得到它的全部方法再替换其中几项，需要时调用原来的，相当于 super。
typedef struct View View;
typedef struct ViewClass ViewClass;
typedef struct ViewDrawContext ViewDrawContext;
typedef struct AnimatableList AnimatableList;
typedef struct EdgeInset EdgeInset;

typedef struct Size {
	float width, height;
} Size ;

// 布局的步骤，按这个顺序进行。
typedef enum LayoutStep {
	LAYOUT_PREPARE, // 布局开始，可以增删子视图
	LAYOUT_WIDTH,   // 自己的宽度已经确定，分配子视图的宽度
	LAYOUT_HEIGHT,  // 自己的高度已经确定，分配子视图的高度
	LAYOUT_POSITION // 设置子视图的 x 和 y
} LayoutStep;

// 子视图整体放大之后的样子，见 get_content_magnification。
typedef struct ContentMagnification {
	float scale;   // 1 为不放大
	bool changing; // 倍数正在改变，这时略微模糊，以免每一帧都重新生成文字
} ContentMagnification;

struct ViewClass {
	const ViewClass *superclass; // 由 view_class_inherit 设置，用 view_is_kind_of 判断

	// MARK: ---布局---
	// 内容的大小，不包括 padding。返回负数时按子视图计算，与省略时相同。get_min_width 和 get_min_height 也一样。
	// 自己的高度为 SIZING_RULE_FIXED 时不会按最终的宽度调用，需要换行的内容在 LAYOUT_HEIGHT 中处理。
	Size (SDLCALL *fitting_size)(View *view, float width, float height);
	float (SDLCALL *get_min_width)(View *view);
	float (SDLCALL *get_min_height)(View *view);
	// 自己决定子视图的大小和位置，返回 true 时不再按 axis 排列。之前子视图已经算好了适合内容的大小。
	// 只想在排列之后再做些什么时，调用 view_default_layout_subviews 再返回 true，相当于 [super layout]。
	bool (SDLCALL *layout_subviews)(View *view, LayoutStep step);
	// 自己占用的边，如始终显示的滚动条。子视图不会排列到那里，也不会画到那里，draw_above 不受影响。改变后需要 view_set_needs_layout。
	EdgeInset (SDLCALL *get_occupied_edges)(const View *view);

	// MARK: ---绘制---
	// 每次绘制之前调用，可以增删子视图，但需要自己用 view_attach_subview 和 view_layout_in 完成布局。
	void (SDLCALL *prepare_draw)(View *view);
	// 只绘制自己的内容。背景、边框、阴影和子视图由 View 统一处理。整个视图在屏幕以外时可能不会调用。
	bool (SDLCALL *draw_content)(const View *view, ViewDrawContext *ctx);
	bool (SDLCALL *draw_above)(const View *view, ViewDrawContext *ctx); // 画在子视图上面的内容，如滚动条，不随子视图滚动
	float (SDLCALL *get_opacity)(const View *view); // 显示时再乘上的透明度，如禁用的按钮
	// 让 draw_content 和子视图按渐变淡出，不影响背景和 draw_above，如滚动到边缘时。与 View 的 mask_gradient 相同，但超出视图的部分仍然显示。
	// 填写 masks 并返回个数，两个时先后都起作用。现在不需要时返回 0，不会增加开销。
	int (SDLCALL *get_content_masks)(const View *view, Gradient masks[2]);

	// 焦点框围绕的范围和圆角，与 focusRingMaskBounds 相同，如复选框只围绕方框，不包括标题。省略或者返回 false 时为整个视图。
	bool (SDLCALL *focus_ring_mask_bounds)(const View *view, SDL_FRect *bounds, float *corner_radius);

	// 以下两项只影响速度，不确定时省略。
	// draw_content 画出的内容互相不重叠，半透明时不必先合成。
	bool draws_single_layer;
	// draw_content 画出的范围，用来跳过屏幕以外的视图。bounds 已经填写为视图和它的四周，超出时再扩大。
	// 返回 false 表示在屏幕以外也要绘制。省略时，只有设置了 clip_to_bounds 才会跳过。
	// 内容只画在视图以内或边缘附近时，使用 view_draws_nearby。
	bool (SDLCALL *get_drawn_bounds)(const View *view, SDL_FRect *bounds);

	// MARK: ---更新---
	// 随时间变化的内容（如动图）在这里更新，now 为纳秒。画面有变化时返回 true。
	// 之后还需要更新时，用 view_request_update 把时间记到 next，否则主循环会一直休眠到有输入为止。
	bool (SDLCALL *update)(View *view, Uint64 now, Uint64 *next);
	void (SDLCALL *animatable)(View *view, AnimatableList *list); // 登记自己的数值和颜色，让它们也能带动画

	// MARK: ---状态---
	// 状态改变之后，在下一次 view_update 中调用，可以增删视图。之前又恢复原状的不会调用。销毁还在窗口中的视图时立即调用，这时不能再销毁它。
	// 添加到窗口中，或者从窗口中移除，与 viewDidMoveToWindow 相同，适合开始和停止计时、监听等。用 view_get_window 读取，移除之后为 NULL。
	// 在窗口中换到另一个父视图时也会调用。子视图比父视图先调用，以下其他方法是父视图先调用。
	void (SDLCALL *did_move_to_window)(View *view);
	// 自己或外层的 hidden 改变之后，与 viewDidHide 和 viewDidUnhide 相同。列表中等待重复使用的行也算隐藏。
	void (SDLCALL *did_hide)(View *view);
	void (SDLCALL *did_unhide)(View *view);
	// 浅色和深色改变之后，与 viewDidChangeEffectiveAppearance 相同，用 view_is_dark 读取。第一次显示之前也会调用。动态颜色会自动更新，不需要处理。
	void (SDLCALL *did_change_effective_appearance)(View *view);
	// 窗口开始或不再接收键盘，与 NSWindowDelegate 的 windowDidBecomeKey: 和 windowDidResignKey: 相同。添加到这样的窗口中，或者从中移除时也会调用。
	void (SDLCALL *window_did_become_key)(View *view);
	void (SDLCALL *window_did_resign_key)(View *view);

	// 是哪一种控件，以及名称和数值，与 NSAccessibility 的 accessibilityRole 等相同。element 已经清零，省略时读屏软件会跳过。
	void (SDLCALL *get_accessibility)(const View *view, AccessibilityElement *element);
	// 描述没有自己的角色的直接子视图，如列表的一行，element 已经清零。返回 false 时没有。
	bool (SDLCALL *get_accessibility_row)(const View *view, const View *row, AccessibilityElement *element);
	bool (SDLCALL *perform_accessibility_action)(View *view, AccessibilityAction action); // 返回 false 时没有处理
	const AccessibilityText *accessibility_text; // 输入框才有

	// MARK: ---滚动---
	// 移动自己的 bounds_origin，让子视图中的 rect 显示出来，返回滚动结束后的 bounds_origin。
	// rect 与子视图的 x、y 使用同一坐标。由 view_scroll_rect_to_visible 调用。
	SDL_FPoint (SDLCALL *scroll_rect_to_visible)(View *view, SDL_FRect rect);
	// 把子视图整体放大，不改变布局，与 NSView 的 bounds 和 frame 大小不同时一样。先减去 bounds_origin，再以 view 的左上角为中心放大。
	// 点击、悬停和坐标换算会相应地改变。省略时不放大。
	void (SDLCALL *get_content_magnification)(const View *view, ContentMagnification *magnification);

	void (SDLCALL *deinit)(View *view); // 释放内容，不包括子视图和 view 本身
};

// superclass 的全部方法，再替换其中几项就得到一种新的视图，相当于声明子类。结果需要一直有效，一般保存在 static 变量中。
ViewClass view_class_inherit(const ViewClass *superclass);
// 是否为这一种视图，或者在它的基础上修改的，与 isKindOfClass: 相同。
bool view_is_kind_of(const View *view, const ViewClass *view_class);
