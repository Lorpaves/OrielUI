#include "Image.h"
#include "ImageLoader.h"
#include "Renderer.h"
#include "utils.h"
#include <float.h>

// 默认按 1 像素 = 1 逻辑单位显示，宽度确定后高度按比例计算。
static Size SDLCALL fitting_size(View *view, float width, float height) {
	(void)height;
	const Image *image = TO_VIEW(view, Image);
	if (!image->surface) return (Size){0};
	int natural_width = image->natural_width ? image->natural_width : image->surface->w;
	int natural_height = image->natural_height ? image->natural_height : image->surface->h;
	if (natural_width <= 0 || natural_height <= 0) return (Size){0};
	if (width == FLT_MAX) width = (float)natural_width;
	return (Size){.width = width, .height = width * (float)natural_height / (float)natural_width};
}

// 图片可以缩到比原图更小，下限由 min_width / min_height 控制。
static float SDLCALL no_min_size(View *view) {
	(void)view;
	return 0;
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
}

// 绘制时更新 current 出现的比例，不需要的画面立即释放。
static float update_fade(Image *image) {
	ImageFade *fade = &image->fade;
	if (!image->base.animator) { // 没有动画时不会调用 animatable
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
static bool draw_surface(ViewDrawContext *ctx, SDL_Surface *surface, SDL_FRect rect, SDL_FRect source, DrawKind kind) {
	float scale = ctx->scale;
	float x0 = SDL_roundf(rect.x * scale) / scale, x1 = SDL_roundf((rect.x + rect.w) * scale) / scale;
	float y0 = SDL_roundf(rect.y * scale) / scale, y1 = SDL_roundf((rect.y + rect.h) * scale) / scale;
	float u0 = source.x, u1 = source.x + source.w, v0 = source.y, v1 = source.y + source.h;
	SDL_FRect bounds = {x0 * scale, y0 * scale, (x1 - x0) * scale, (y1 - y0) * scale};
	if (!view_is_visible(ctx, bounds)) {
		renderer_keep_texture(ctx->renderer, surface); // 滚动回来时不必重新上传
		return true;
	}

	RenderTexture texture;
	if (!renderer_get_texture(ctx->renderer, surface, &texture)) return false;
	RenderList *list = &ctx->renderer->list;
	Uint32 first = list->vertex_count;
	TextVertex *vertices = render_list_add_vertices(list, 6);
	if (!vertices) return false;
	SDL_FColor color = {1, 1, 1, ctx->opacity};
	const TextVertex corners[4] = {
		{.pos = {x0, y0}, .uv = {u0, v0}, .color = color},
		{.pos = {x1, y0}, .uv = {u1, v0}, .color = color},
		{.pos = {x1, y1}, .uv = {u1, v1}, .color = color},
		{.pos = {x0, y1}, .uv = {u0, v1}, .color = color}
	};
	const int order[6] = {0, 1, 2, 2, 3, 0};
	for (int i = 0; i < 6; i++) vertices[i] = corners[order[i]];
	return render_list_append(list, (DrawCommand){
		.kind = kind, .first = first, .count = 6,
		.texture = texture.texture, .headroom = texture.headroom, .clip = ctx->clip, .mask = ctx->mask
	}, bounds);
}

bool image_draw_surface(ViewDrawContext *ctx, SDL_Surface *surface, SDL_FRect rect, SDL_FRect source) {
	return draw_surface(ctx, surface, rect, source, DRAW_IMAGE);
}

static bool draw_fitted(const Image *image, SDL_Surface *surface, ViewDrawContext *ctx, DrawKind kind) {
	const View *v = &image->base;
	if (!surface || surface->w <= 0 || surface->h <= 0) return true;

	// 1. 按 fit 计算整张图片的位置，可能大于内容区。
	float left = v->x + ctx->offset_x + v->padding.left, top = v->y + ctx->offset_y + v->padding.top;
	float width = v->width - v->padding.left - v->padding.right;
	float height = v->height - v->padding.top - v->padding.bottom;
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
	return draw_surface(ctx, surface, (SDL_FRect){x0, y0, x1 - x0, y1 - y0}, (SDL_FRect){u0, v0, u1 - u0, v1 - v0}, kind);
}

static bool SDLCALL image_draw(const View *v, ViewDrawContext *ctx) {
	Image *image = TO_VIEW(v, Image);
	float progress = update_fade(image);
	if (progress >= 1) return draw_fitted(image, image->surface, ctx, DRAW_IMAGE);

	// 切换途中，每张图片乘以各自的比例后相加，透明的部分和大小不同的图片也不会突然变化。
	RenderList *list = &ctx->renderer->list;
	RenderGroup group = {.opacity = ctx->opacity, .scale = ctx->scale, .in_transform = ctx->transformed};
	if (!render_list_begin_group(list, group, ctx->clip, ctx->mask)) return false;
	ViewDrawContext inner = *ctx;
	inner.mask = 0;
	for (int i = 0; i < image->fade.old_count; i++) {
		inner.opacity = image->fade.old[i].weight * (1 - progress);
		if (!draw_fitted(image, image->fade.old[i].surface, &inner, DRAW_IMAGE_ADD)) return false;
	}
	inner.opacity = progress;
	if (!draw_fitted(image, image->surface, &inner, DRAW_IMAGE_ADD)) return false;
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

bool image_init(Image *image, const char *path) {
	return image_init_scaled(image, path, 0);
}

bool image_init_scaled(Image *image, const char *path, int max_size) {
	*image = (Image){0};
	view_init(&image->base);
	image->base.type = VIEW_TYPE_IMAGE;
	image->base.alignment_x = image->base.alignment_y = 0.5f;
	image->base.clip_to_bounds = true; // 图片不盖住边框，并跟随圆角
	image->base.fitting_size = fitting_size;
	image->base.get_min_width = no_min_size;
	image->base.get_min_height = no_min_size;
	image->base.draw_content = image_draw;
	image->base.update = image_update;
	image->base.animatable = animatable;
	image->base.deinit = deinit_view;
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
	image->base.allocated = true;
	return image;
}

void image_deinit(Image *image) {
	if (!image) return;
	image_animation_destroy(image->animation);
	image->animation = NULL;
	reset_fade(&image->fade);
	SDL_DestroySurface(image->surface);
	image->surface = NULL;
}
