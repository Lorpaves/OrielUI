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
	SDL_Rect clip;  // 可见区域，单位为物理像素
	Uint32 mask;    // 圆角裁剪，指向 RenderList.clips，0 表示没有
} ViewDrawContext;

typedef enum ViewType {
	VIEW_TYPE_VIEW,
	VIEW_TYPE_BUTTON,
	VIEW_TYPE_LABEL,
	VIEW_TYPE_IMAGE,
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
	float opacity;          // 作用于当前节点及全部子视图，view_init 默认设为 1
	bool clip_to_bounds;    // 将内容和子视图裁剪到边框以内（含圆角），默认 false
	Shadow shadow;
	Border border;

	Size SDLCALL (*fitting_size)(View* view, float width, float height);
	float SDLCALL (*get_min_width)(View *view);
	float SDLCALL (*get_min_height)(View *view);
	// 只绘制节点自己的内容。背景、边框、阴影和子视图由 View 统一处理。
	bool SDLCALL (*draw_content)(const View *view, ViewDrawContext *ctx);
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
bool view_clip_to_bounds(const View *view, ViewDrawContext *ctx);

// 绘制顺序由 View 决定，所有坐标已经由 view_layout 转为窗口坐标。
static inline bool view_draw_tree(const View *view, ViewDrawContext *ctx) {
	// 透明度和裁剪向下传递，用副本避免影响兄弟节点。
	ViewDrawContext inner = *ctx;
	inner.opacity *= SDL_clamp(view->opacity, 0.0f, 1.0f);
	if (inner.opacity <= 0) return true;

	bool has_size = view->width > 0 && view->height > 0;
	if (has_size) {
		if (view->shadow.opacity > 0 && view->shadow.color.a > 0) {
			if (!view_draw_shadow(view, ctx)) return false;
		}
		if (view->background_color.a || (view->border.width > 0 && view->border.color.a)) {
			if (!view_draw_background(view, ctx)) return false;
		}
	}
	// 阴影和背景不受自身裁剪影响，只裁剪内容和子视图。
	if (view->clip_to_bounds) {
		if (!view_clip_to_bounds(view, &inner)) return false;
		if (SDL_RectEmpty(&inner.clip)) return true;
	}
	if (has_size && view->draw_content && !view->draw_content(view, &inner)) return false;

	// 没有背景或尺寸为零的布局容器也可能有可见的子视图。
	for (const View *child = view->first_child; child; child = child->next_sibling) {
		if (!view_draw_tree(child, &inner)) return false;
	}
	return true;
}

bool view_prepare_draw(const View *root, Renderer *renderer);
bool view_redraw(Renderer *renderer);

// 首帧或视图变化后绘制整棵树。未变化的帧可直接 view_redraw，复用之前的命令。
static inline bool view_draw(const View *root, Renderer *renderer) {
	return view_prepare_draw(root, renderer) && view_redraw(renderer);
}
