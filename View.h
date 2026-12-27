#pragma once

#include <stdio.h>
#include <SDL3/SDL.h>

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
	Uint32 mask;    // 圆角裁剪，指向 RenderList.clips，0 表示没有
} ViewDrawContext;

typedef enum ViewType {
	VIEW_TYPE_VIEW,
	VIEW_TYPE_BUTTON,
	VIEW_TYPE_LABEL,
	VIEW_TYPE_IMAGE,
	VIEW_TYPE_SCROLL,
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
	CornerRadii corner_radius; // 左上、右上、左下、右下，传给 Metal 时按顺时针排列
	float opacity;          // 当前节点及全部子视图作为整体的透明度，view_init 默认设为 1
	bool clip_to_bounds;    // 将内容和子视图裁剪到边框以内（含圆角），默认 false
	Shadow shadow;
	Border border;

	Size SDLCALL (*fitting_size)(View* view, float width, float height);
	float SDLCALL (*get_min_width)(View *view);
	float SDLCALL (*get_min_height)(View *view);
	// 只绘制节点自己的内容。背景、边框、阴影和子视图由 View 统一处理。
	bool SDLCALL (*draw_content)(const View *view, ViewDrawContext *ctx);
	// 随时间变化的内容（如动图）在这里更新，now 为纳秒。画面有变化时返回 true。
	bool SDLCALL (*update)(View *view, Uint64 now);
	void SDLCALL (* deinit)(View *view);

} View;

// MARK: ---LifeCycle---
View *view_create(void);
void view_init(View *view);
void view_remove_subview(View *self, View *subview);
void view_add_subview(View *self, View *subview);
void view_insert_subview_left(View *self,  View *subview, View *target_view);
void view_insert_subview_right(View *self, View *subview, View* target_view);

// MARK: ---Layout---
void view_fit_width(View *view);
void view_grow_shrink_width(View *view);
void view_fit_height(View *view);
void view_grow_shrink_height(View *view);
void view_align_view(View *view);
void view_layout(View *view);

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
bool view_update(View *root, Uint64 now);

bool view_prepare_draw(const View *root, Renderer *renderer);
bool view_redraw(Renderer *renderer);

// 首帧或视图变化后绘制整棵树。未变化的帧可直接 view_redraw，复用之前的命令。
static inline bool view_draw(const View *root, Renderer *renderer) {
	return view_prepare_draw(root, renderer) && view_redraw(renderer);
}
