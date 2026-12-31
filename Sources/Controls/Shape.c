#include "Shape.h"
#include "View/ImageDraw.h"
#include "Graphics/Renderer.h"
#include "Foundation/utils.h"
#include <float.h>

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
	PathPlacement place = path_get_placement(view, shape->view_box);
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
// style 为 NULL 时填充。
static bool draw_mask(Shape *shape, PathCache *cache, const StrokeStyle *style, SDL_Color color, const Gradient *gradient, ViewDrawContext *ctx) {
	if (!color.a && !gradient) return true;
	const View *view = &shape->base;
	SDL_FRect rect;
	if (!path_cache_update(cache, shape->path, view, shape->view_box, style, shape->even_odd, ctx, &rect)) return false;
	const PathMask *mask = &cache->mask;
	if (!mask->surface) return true;
	if (!gradient) return image_draw_mask(ctx, mask->surface, rect, color);
	SDL_FRect area = {view->x + ctx->offset_x, view->y + ctx->offset_y, view->width, view->height};
	float weights[GRADIENT_TYPE_COUNT];
	const Gradient *gradients = animation_get_gradients(view, gradient, weights);
	if (!gradients) return image_draw_mask_gradient(ctx, mask->surface, rect, gradient, area, false);

	// 从一种类型变为另一种的途中，都画出来，乘以各自的比例后相加。
	RenderList *list = &ctx->renderer->list;
	RenderGroup group = {.opacity = ctx->opacity, .scale = ctx->scale, .in_transform = ctx->transformed};
	if (!render_list_begin_group(list, group, ctx->clip, ctx->mask)) return false;
	ViewDrawContext inner = *ctx;
	inner.mask = 0;
	for (int i = 0; i < GRADIENT_TYPE_COUNT; i++) {
		inner.opacity = weights[i];
		if (weights[i] > 0 && !image_draw_mask_gradient(&inner, mask->surface, rect, &gradients[i], area, true)) return false;
	}
	render_list_end_group(list, NULL);
	return true;
}

static bool SDLCALL draw_content(const View *view, ViewDrawContext *ctx) {
	Shape *shape = TO_VIEW(view, Shape);
	if (!shape->path) return true;
	return draw_mask(shape, &shape->fill_mask, NULL, shape->fill_color, shape->fill_gradient, ctx) &&
		draw_mask(shape, &shape->stroke_mask, &shape->stroke, shape->stroke_color, shape->stroke_gradient, ctx);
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

void shape_set_view_box(Shape *shape, SDL_FRect view_box) {
	shape->view_box = view_box;
	view_set_needs_layout(&shape->base);
}

void shape_set_fill_color(Shape *shape, SDL_Color fill_color) {
	shape->fill_color = fill_color;
	view_set_needs_display(&shape->base);
}

void shape_set_even_odd(Shape *shape, bool even_odd) {
	shape->even_odd = even_odd;
	view_set_needs_display(&shape->base);
}

void shape_set_stroke_color(Shape *shape, SDL_Color stroke_color) {
	shape->stroke_color = stroke_color;
	view_set_needs_display(&shape->base);
}

void shape_set_stroke(Shape *shape, StrokeStyle stroke) {
	shape->stroke = stroke;
	view_set_needs_display(&shape->base);
}

static void SDLCALL release_path(void *path) {
	path_destroy(path);
}

void shape_set_path(Shape *shape, Path *path) {
	shape->path = view_set_associated_object(&shape->base, &shape->path, path_retain(path), release_path) ? path : NULL;
	view_set_needs_layout(&shape->base);
}

void shape_set_fill_gradient(Shape *shape, const Gradient *gradient) {
	shape->fill_gradient = view_copy_associated_value(&shape->base, &shape->fill_gradient, gradient, sizeof *gradient);
	view_set_needs_display(&shape->base);
}

void shape_set_stroke_gradient(Shape *shape, const Gradient *gradient) {
	shape->stroke_gradient = view_copy_associated_value(&shape->base, &shape->stroke_gradient, gradient, sizeof *gradient);
	view_set_needs_display(&shape->base);
}

// MARK: ---LifeCycle---
void shape_deinit(Shape *shape) {
	if (!shape) return;
	const void *keys[] = {&shape->path, &shape->fill_gradient, &shape->stroke_gradient};
	for (size_t i = 0; i < SDL_arraysize(keys); i++) view_set_associated_object(&shape->base, keys[i], NULL, NULL);
	shape->path = NULL;
	shape->fill_gradient = shape->stroke_gradient = NULL;
	path_cache_clear(&shape->fill_mask);
	path_cache_clear(&shape->stroke_mask);
}

static void SDLCALL deinit_view(View *view) {
	shape_deinit(TO_VIEW(view, Shape));
}

static const ViewClass shape_class = {
	.fitting_size = fitting_size, .get_min_width = no_min_size, .get_min_height = no_min_size,
	.draw_content = draw_content, .get_drawn_bounds = get_drawn_bounds, .animatable = animatable, .deinit = deinit_view
};

void shape_init(Shape *shape, Path *path) {
	SDL_zerop(shape);
	view_init(&shape->base);
	shape->base.view_class = &shape_class;
	shape_set_path(shape, path);
	shape->fill_color = COLOR_TEXT;
	shape->stroke = (StrokeStyle){.width = 1, .trim_end = 1};
}

Shape *shape_create(Path *path) {
	Shape *shape = calloc(1, sizeof(Shape));
	if (!shape) return NULL;
	shape_init(shape, path);
	view_manage_allocation(&shape->base);
	return shape;
}
