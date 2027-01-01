#include "Image.h"
#include "Graphics/ImageLoader.h"
#include "Graphics/Renderer.h"
#include "Foundation/utils.h"
#include <float.h>

// 九宫格或平铺。
static bool is_resizable(const Image *image) {
	const EdgeInset *caps = &image->cap_insets;
	return image->resizing_mode == IMAGE_RESIZING_TILE || caps->top > 0 || caps->bottom > 0 || caps->left > 0 || caps->right > 0;
}

// 默认按 1 像素 = 1 逻辑单位显示，宽度确定后高度按比例计算。
static Size SDLCALL fitting_size(View *view, float width, float height) {
	(void)height;
	const Image *image = TO_VIEW(view, Image);
	if (is_resizable(image) && view->first_child) return (Size){-1, -1}; // 由子视图决定
	if (!image->surface) return (Size){0};
	int natural_width = image->natural_width ? image->natural_width : image->surface->w;
	int natural_height = image->natural_height ? image->natural_height : image->surface->h;
	if (natural_width <= 0 || natural_height <= 0) return (Size){0};
	if (width == FLT_MAX) width = (float)natural_width;
	if (is_resizable(image)) return (Size){.width = width, .height = (float)natural_height}; // 不需要保持比例
	return (Size){.width = width, .height = width * (float)natural_height / (float)natural_width};
}

// 图片可以缩到比原图更小，下限由 min_width / min_height 控制。
static float SDLCALL no_min_size(View *view) {
	return is_resizable(TO_VIEW(view, Image)) && view->first_child ? -1 : 0;
}

// MARK: ---Fade---
// 改为持有 surface，释放原来的。
static void hold_surface(SDL_Surface **slot, SDL_Surface *surface) {
	if (surface) surface->refcount++;
	SDL_DestroySurface(*slot);
	*slot = surface;
}

static void remove_old(ImageFade *fade, int index) {
	SDL_DestroySurface(fade->old[index].surface);
	fade->old_count--;
	for (int i = index; i < fade->old_count; i++) fade->old[i] = fade->old[i + 1];
}

static void clear_old(ImageFade *fade) {
	while (fade->old_count) remove_old(fade, fade->old_count - 1);
}

static void reset_fade(ImageFade *fade) {
	clear_old(fade);
	hold_surface(&fade->current, NULL);
	*fade = (ImageFade){0};
}

// surface 换成了另一张时，从当前的样子开始切换。
static void watch_surface(Image *image) {
	ImageFade *fade = &image->fade;
	if (!fade->tracked) {
		fade->tracked = true;
		fade->progress = 1;
		hold_surface(&fade->current, image->surface);
	}
	if (fade->current == image->surface) return;
	for (int i = 0; i < fade->old_count; i++) fade->old[i].weight *= 1 - fade->progress;
	if (fade->current && fade->progress > 0) {
		if (fade->old_count == IMAGE_FADE_COUNT) remove_old(fade, 0);
		fade->old[fade->old_count].surface = NULL;
		hold_surface(&fade->old[fade->old_count].surface, fade->current);
		fade->old[fade->old_count++].weight = fade->progress;
	}
	hold_surface(&fade->current, image->surface);
	fade->changes++;
	fade->distance = fade->progress = 0;
}

static void SDLCALL animatable(View *view, AnimatableList *list) {
	Image *image = TO_VIEW(view, Image);
	watch_surface(image);
	image->fade.shown = (float)image->fade.changes;
	animatable_add_number(list, &image->fade.shown);
	animatable_add_color(list, &image->tint_color);
}

// 绘制时更新 current 出现的比例，不需要的画面立即释放。
static float update_fade(Image *image) {
	ImageFade *fade = &image->fade;
	if (!animation_has_state(&image->base)) { // 没有动画时不会调用 animatable
		reset_fade(fade);
		return 1;
	}
	if (fade->progress < 1) {
		float left = fade->shown - (float)fade->changes;
		if (fade->distance == 0) fade->distance = left;
		fade->progress = left == 0 ? 1 : SDL_clamp(1 - left / fade->distance, 0.0f, 1.0f);
	}
	if (fade->progress >= 1) clear_old(fade);
	return fade->progress;
}

// MARK: ---Draw---
// 切换之后要绘制一次才会释放原来的图片，所以在屏幕以外也要绘制。
static bool SDLCALL get_drawn_bounds(const View *view, SDL_FRect *bounds) {
	(void)bounds;
	return !TO_VIEW(view, Image)->fade.tracked;
}

static bool is_same_axis(const ImageAxis *a, const ImageAxis *b) {
	return a->size == b->size && a->low == b->low && a->high == b->high;
}

// 相同的图片和设置只排列一次。失败时返回 NULL。
static SDL_Surface *get_tiles(Image *image, SDL_Surface *surface, const ImageAxis *columns, const ImageAxis *rows) {
	SDL_PropertiesID source = SDL_GetSurfaceProperties(surface);
	ImageTiles *empty = NULL;
	for (size_t i = 0; i < SDL_arraysize(image->tiles); i++) {
		ImageTiles *tiles = &image->tiles[i];
		if (tiles->surface && tiles->source == source && is_same_axis(&tiles->columns, columns) && is_same_axis(&tiles->rows, rows)) {
			tiles->used = true;
			return tiles->surface;
		}
		if (!tiles->used) empty = tiles;
	}
	if (!empty) return NULL;
	SDL_DestroySurface(empty->surface);
	*empty = (ImageTiles){.surface = image_create_tiles(surface, columns, rows), .source = source, .columns = *columns, .rows = *rows, .used = true};
	return empty->surface;
}

// 释放上一次绘制之后没有再用到的。
static void clean_tiles(Image *image, bool all) {
	for (size_t i = 0; i < SDL_arraysize(image->tiles); i++) {
		ImageTiles *tiles = &image->tiles[i];
		if (tiles->surface && (all || !tiles->used)) {
			SDL_DestroySurface(tiles->surface);
			*tiles = (ImageTiles){0};
		}
		tiles->used = false;
	}
}

// 分成许多小块，铺满 area。
static bool draw_slices(Image *image, SDL_Surface *surface, ViewDrawContext *ctx, SDL_FRect area, bool adds) {
	bool tiles = image->resizing_mode == IMAGE_RESIZING_TILE;
	const EdgeInset *caps = &image->cap_insets;
	ImageAxis columns = image_axis_create(surface->w, (float)image->natural_width, caps->left, caps->right, tiles);
	ImageAxis rows = image_axis_create(surface->h, (float)image->natural_height, caps->top, caps->bottom, tiles);
	if (tiles && !(surface = get_tiles(image, surface, &columns, &rows))) return false;
	int limit = image_axis_split(&columns, area.w, NULL);
	ImageSpan *spans = SDL_malloc((size_t)(limit + image_axis_split(&rows, area.h, NULL)) * sizeof *spans);
	if (!spans) return false;
	int column_count = image_axis_split(&columns, area.w, spans), row_count = image_axis_split(&rows, area.h, spans + limit);
	bool ok = image_draw_slices(ctx, surface, (SDL_FPoint){area.x, area.y}, spans, column_count, spans + limit, row_count, adds,
		image->tinted ? &image->tint_color : NULL);
	SDL_free(spans);
	return ok;
}

static bool draw_fitted(Image *image, SDL_Surface *surface, ViewDrawContext *ctx, bool adds) {
	const View *v = &image->base;
	if (!surface || surface->w <= 0 || surface->h <= 0) return true;

	// 1. 按 fit 计算整张图片的位置，可能大于内容区。
	float left = v->x + ctx->offset_x + v->padding.left, top = v->y + ctx->offset_y + v->padding.top;
	float width = v->width - v->padding.left - v->padding.right;
	float height = v->height - v->padding.top - v->padding.bottom;
	if (is_resizable(image)) {
		// 有子视图时，padding 是子视图的边距，图片仍然铺满整个视图。
		SDL_FRect area = v->first_child ? (SDL_FRect){v->x + ctx->offset_x, v->y + ctx->offset_y, v->width, v->height} : (SDL_FRect){left, top, width, height};
		return area.w <= 0 || area.h <= 0 || draw_slices(image, surface, ctx, area, adds);
	}
	if (width <= 0 || height <= 0) return true;
	float sx = width / (float)surface->w, sy = height / (float)surface->h;
	if (image->fit == IMAGE_FIT_CONTAIN) sx = sy = SDL_min(sx, sy);
	else if (image->fit == IMAGE_FIT_COVER) sx = sy = SDL_max(sx, sy);
	float w = (float)surface->w * sx, h = (float)surface->h * sy;
	float x = left + (width - w) * v->alignment_x;
	float y = top + (height - h) * v->alignment_y;

	// 2. 只保留内容区以内的部分，用 UV 裁切，边缘对齐到物理像素。
	float x0 = SDL_max(x, left), x1 = SDL_min(x + w, left + width);
	float y0 = SDL_max(y, top), y1 = SDL_min(y + h, top + height);
	if (x1 <= x0 || y1 <= y0) return true;
	float u0 = (x0 - x) / w, u1 = (x1 - x) / w;
	float v0 = (y0 - y) / h, v1 = (y1 - y) / h;
	return image_draw_part(ctx, surface, (SDL_FRect){x0, y0, x1 - x0, y1 - y0}, (SDL_FRect){u0, v0, u1 - u0, v1 - v0}, adds,
		image->tinted ? &image->tint_color : NULL);
}

static bool SDLCALL image_draw(const View *v, ViewDrawContext *ctx) {
	Image *image = TO_VIEW(v, Image);
	float progress = update_fade(image);
	clean_tiles(image, !is_resizable(image) || image->resizing_mode != IMAGE_RESIZING_TILE);
	if (progress >= 1) return draw_fitted(image, image->surface, ctx, false);

	// 切换途中，每张图片乘以各自的比例后相加，透明的部分和大小不同的图片也不会突然变化。
	RenderList *list = &ctx->renderer->list;
	RenderGroup group = {.opacity = ctx->opacity, .scale = ctx->scale, .in_transform = ctx->transformed};
	if (!render_list_begin_group(list, group, ctx->clip, ctx->mask)) return false;
	ViewDrawContext inner = *ctx;
	inner.mask = 0;
	for (int i = 0; i < image->fade.old_count; i++) {
		inner.opacity = image->fade.old[i].weight * (1 - progress);
		if (!draw_fitted(image, image->fade.old[i].surface, &inner, true)) return false;
	}
	inner.opacity = progress;
	if (!draw_fitted(image, image->surface, &inner, true)) return false;
	render_list_end_group(list, NULL);
	return true;
}

static void SDLCALL deinit_view(View *view) {
	image_deinit(TO_VIEW(view, Image));
}

static bool SDLCALL image_update(View *view, Uint64 now, Uint64 *next) {
	Image *image = TO_VIEW(view, Image);
	now /= SDL_NS_PER_MS; // 动图的时长以毫秒为单位
	if (!image->animation || image->paused) {
		image->next_frame_time = 0; // 恢复播放时重新计时
		return false;
	}
	if (!image->next_frame_time) image->next_frame_time = now + image->frame_duration;
	if (now < image->next_frame_time) {
		view_request_update(next, SDL_MS_TO_NS(image->next_frame_time));
		return false;
	}

	Uint32 duration;
	SDL_Surface *frame = image_animation_next(image->animation, &duration);
	if (!frame) {
		// 播放完毕，停在最后一帧。
		image_animation_destroy(image->animation);
		image->animation = NULL;
		return false;
	}
	if (image->fade.current == image->surface) hold_surface(&image->fade.current, frame); // 不是切换图片
	SDL_DestroySurface(image->surface);
	image->surface = frame;
	image->frame_duration = duration;
	image->next_frame_time += duration;
	if (image->next_frame_time <= now) image->next_frame_time = now + duration; // 落后太多时不追赶
	view_request_update(next, SDL_MS_TO_NS(image->next_frame_time));
	return true;
}

void image_set_surface(Image *image, SDL_Surface *surface) {
	if (surface) surface->refcount++;
	SDL_DestroySurface(image->surface);
	image->surface = surface;
	image_animation_destroy(image->animation);
	image->animation = NULL;
	image_set_natural_size(image, 0, 0);
}

void image_set_natural_size(Image *image, int width, int height) {
	image->natural_width = width;
	image->natural_height = height;
	view_set_needs_layout(&image->base);
}

void image_set_tint_color(Image *image, SDL_Color color) {
	image->tinted = color.a != 0;
	if (image->tinted) image->tint_color = color;
	view_set_needs_display(&image->base);
}

void image_set_fit(Image *image, ImageFit fit) {
	image->fit = fit;
	view_set_needs_display(&image->base);
}

void image_set_cap_insets(Image *image, EdgeInset cap_insets) {
	image->cap_insets = cap_insets;
	view_set_needs_layout(&image->base);
}

void image_set_resizing_mode(Image *image, ImageResizingMode resizing_mode) {
	image->resizing_mode = resizing_mode;
	view_set_needs_layout(&image->base);
}

bool image_init(Image *image, const char *path) {
	return image_init_scaled(image, path, 0);
}

static void SDLCALL get_accessibility(const View *view, AccessibilityElement *element) {
	element->role = ACCESSIBILITY_ROLE_IMAGE; // 用 view_set_accessibility_label 说明内容
	element->label = view->tool_tip;
}

static const ViewClass image_class = {
	.get_accessibility = get_accessibility,
	.fitting_size = fitting_size, .get_min_width = no_min_size, .get_min_height = no_min_size,
	.draw_content = image_draw, .draws_single_layer = true, .get_drawn_bounds = get_drawn_bounds,
	.update = image_update, .animatable = animatable, .deinit = deinit_view
};

bool image_init_scaled(Image *image, const char *path, int max_size) {
	*image = (Image){0};
	view_init(&image->base);
	image->base.view_class = &image_class;
	image->tint_color = COLOR_TEXT;
	image->base.alignment_x = image->base.alignment_y = 0.5f;
	image->base.clip_to_bounds = true; // 图片不盖住边框，并跟随圆角
	if (!path) return true;
	LoadedImage loaded;
	if (!image_load_file(path, max_size, &loaded)) return false;
	image->surface = loaded.surface;
	image->natural_width = loaded.width;
	image->natural_height = loaded.height;
	image->animation = loaded.animation;
	image->frame_duration = loaded.duration;
	return true;
}

Image *image_create(const char *path) {
	Image *image = calloc(1, sizeof(Image));
	if (!image) return NULL;
	if (!image_init(image, path)) {
		free(image);
		return NULL;
	}
	view_manage_allocation(&image->base);
	return image;
}

void image_deinit(Image *image) {
	if (!image) return;
	image_animation_destroy(image->animation);
	image->animation = NULL;
	reset_fade(&image->fade);
	clean_tiles(image, true);
	SDL_DestroySurface(image->surface);
	image->surface = NULL;
}
