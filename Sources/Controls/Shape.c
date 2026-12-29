#include "Shape.h"
#include "View/ImageDraw.h"
#include "Graphics/Renderer.h"
#include "Foundation/utils.h"
#include <float.h>

// path 的坐标怎样换算到视图中：先乘以 scale，再加上 x、y。
typedef struct Placement {
	float scale, x, y;
} Placement;

static Placement get_placement(const Shape *shape) {
	const View *view = &shape->base;
	const SDL_FRect *box = &shape->view_box;
	Placement place = {.scale = 1, .x = view->padding.left, .y = view->padding.top};
	if (box->w <= 0 || box->h <= 0) return place;
	float width = view->width - view->padding.left - view->padding.right;
	float height = view->height - view->padding.top - view->padding.bottom;
	place.scale = SDL_max(0, SDL_min(width / box->w, height / box->h));
	place.x += (width - box->w * place.scale) / 2 - box->x * place.scale;
	place.y += (height - box->h * place.scale) / 2 - box->y * place.scale;
	return place;
}

static Size SDLCALL fitting_size(View *view, float width, float height) {
	(void)height;
	const Shape *shape = TO_VIEW(view, Shape);
	const SDL_FRect *box = &shape->view_box;
	if (box->w > 0 && box->h > 0) return (Size){width == FLT_MAX ? box->w : width, (width == FLT_MAX ? box->w : width) * box->h / box->w};
	SDL_FRect bounds = path_get_bounds(shape->path);
	return (Size){SDL_max(0, bounds.x + bounds.w), SDL_max(0, bounds.y + bounds.h)};
}

static float SDLCALL no_min_size(View *view) {
	(void)view;
	return 0;
}

SDL_FRect shape_get_drawn_bounds(const Shape *shape) {
	const View *view = &shape->base;
	Placement place = get_placement(shape);
	SDL_FRect bounds = path_get_bounds(shape->path);
	float outset = shape->stroke_color.a || shape->stroke_gradient ? SDL_max(0, shape->stroke.width) * place.scale * 2 : 0; // 尖角最多超出线宽的 2 倍
	return (SDL_FRect){
		view->x + place.x + bounds.x * place.scale - outset, view->y + place.y + bounds.y * place.scale - outset,
		bounds.w * place.scale + outset * 2, bounds.h * place.scale + outset * 2
	};
}

static bool SDLCALL get_drawn_bounds(const View *view, SDL_FRect *bounds) {
	SDL_FRect drawn = shape_get_drawn_bounds(TO_VIEW(view, Shape));
	SDL_GetRectUnionFloat(bounds, &drawn, bounds);
	return true;
}

// MARK: ---Draw---
enum { MAX_MASK_AREA = 4096 * 4096 };

// style 为 NULL 时填充。left 和 top 为视图左上角所在的像素。
static bool draw_mask(Shape *shape, struct ShapeMask *cache, const StrokeStyle *style, SDL_Color color, const Gradient *gradient,
		ViewDrawContext *ctx, int left, int top) {
	Placement place = get_placement(shape);
	float scale = place.scale * ctx->scale;
	if ((!color.a && !gradient) || !(scale > 0)) return true;
	struct ShapeMask next;
	SDL_zero(next);
	next.key.version = path_get_version(shape->path);
	next.key.even_odd = !style && shape->even_odd;
	next.key.scale = scale;
	next.key.x = place.x * ctx->scale;
	next.key.y = place.y * ctx->scale;
	if (style) {
		next.key.style = *style;
		float *lengths[] = {&next.key.style.width, &next.key.style.dash, &next.key.style.gap, &next.key.style.dash_phase};
		for (size_t i = 0; i < SDL_arraysize(lengths); i++) *lengths[i] *= scale;
	}
	// 特别大时只生成看得见的部分。
	SDL_FRect bounds = path_get_bounds(shape->path);
	const SDL_Rect *region = NULL;
	if (bounds.w * scale * bounds.h * scale > (float)MAX_MASK_AREA) {
		if (!SDL_GetRectIntersection(&ctx->clip, &ctx->limit, &next.key.region)) return true;
		next.key.region.x -= left;
		next.key.region.y -= top;
		region = &next.key.region;
	}
	if (SDL_memcmp(&cache->key, &next.key, sizeof next.key) != 0) {
		SDL_FPoint offset = {next.key.x, next.key.y};
		bool ok = style ? path_stroke_mask(shape->path, scale, offset, &next.key.style, region, &next.mask)
			: path_fill_mask(shape->path, scale, offset, shape->even_odd, region, &next.mask);
		if (!ok) return false;
		SDL_DestroySurface(cache->mask.surface);
		*cache = next;
	}
	const PathMask *mask = &cache->mask;
	if (!mask->surface) return true;
	// 正好对齐到像素。
	SDL_FRect rect = {
		(float)(left + mask->rect.x) / ctx->scale, (float)(top + mask->rect.y) / ctx->scale,
		(float)mask->rect.w / ctx->scale, (float)mask->rect.h / ctx->scale
	};
	if (!gradient) return image_draw_mask(ctx, mask->surface, rect, color);
	const View *view = &shape->base;
	SDL_FRect area = {view->x + ctx->offset_x, view->y + ctx->offset_y, view->width, view->height};
	float radial;
	const Gradient *gradients = animation_get_gradients(view, gradient, &radial);
	if (!gradients || radial <= 0 || radial >= 1) return image_draw_mask_gradient(ctx, mask->surface, rect, gradient, area, false);

	// 线性和径向互相变化的途中，两种都画出来，乘以各自的比例后相加。
	RenderList *list = &ctx->renderer->list;
	RenderGroup group = {.opacity = ctx->opacity, .scale = ctx->scale, .in_transform = ctx->transformed};
	if (!render_list_begin_group(list, group, ctx->clip, ctx->mask)) return false;
	ViewDrawContext inner = *ctx;
	inner.mask = 0;
	for (int i = 0; i < 2; i++) {
		inner.opacity = i ? radial : 1 - radial;
		if (!image_draw_mask_gradient(&inner, mask->surface, rect, &gradients[i], area, true)) return false;
	}
	render_list_end_group(list, NULL);
	return true;
}

static bool SDLCALL draw_content(const View *view, ViewDrawContext *ctx) {
	Shape *shape = TO_VIEW(view, Shape);
	if (!shape->path) return true;
	int left = (int)SDL_lroundf((view->x + ctx->offset_x) * ctx->scale), top = (int)SDL_lroundf((view->y + ctx->offset_y) * ctx->scale);
	return draw_mask(shape, &shape->fill_mask, NULL, shape->fill_color, shape->fill_gradient, ctx, left, top) &&
		draw_mask(shape, &shape->stroke_mask, &shape->stroke, shape->stroke_color, shape->stroke_gradient, ctx, left, top);
}

static void SDLCALL animatable(View *view, AnimatableList *list) {
	Shape *shape = TO_VIEW(view, Shape);
	animatable_add_color(list, &shape->fill_color);
	animatable_add_color(list, &shape->stroke_color);
	animatable_add_number(list, &shape->stroke.width);
	animatable_add_number(list, &shape->stroke.trim_start);
	animatable_add_number(list, &shape->stroke.trim_end);
	animatable_add_number(list, &shape->stroke.dash_phase);
	animatable_add_gradient(list, &shape->fill_gradient, shape->fill_color);
	animatable_add_gradient(list, &shape->stroke_gradient, shape->stroke_color);
}

// MARK: ---LifeCycle---
void shape_deinit(Shape *shape) {
	if (!shape) return;
	SDL_DestroySurface(shape->fill_mask.mask.surface);
	SDL_DestroySurface(shape->stroke_mask.mask.surface);
	SDL_zero(shape->fill_mask);
	SDL_zero(shape->stroke_mask);
}

static void SDLCALL deinit_view(View *view) {
	shape_deinit(TO_VIEW(view, Shape));
}

void shape_init(Shape *shape, Path *path) {
	SDL_zerop(shape);
	view_init(&shape->base);
	shape->path = path;
	shape->fill_color = (SDL_Color){0, 0, 0, 255};
	shape->stroke = (StrokeStyle){.width = 1, .trim_end = 1};
	shape->base.get_drawn_bounds = get_drawn_bounds;
	shape->base.fitting_size = fitting_size;
	shape->base.get_min_width = no_min_size;
	shape->base.get_min_height = no_min_size;
	shape->base.draw_content = draw_content;
	shape->base.animatable = animatable;
	shape->base.deinit = deinit_view;
}

Shape *shape_create(Path *path) {
	Shape *shape = calloc(1, sizeof(Shape));
	if (!shape) return NULL;
	shape_init(shape, path);
	shape->base.allocated = true;
	return shape;
}
