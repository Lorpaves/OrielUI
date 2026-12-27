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

static bool SDLCALL image_draw(const View *v, ViewDrawContext *ctx) {
	const Image *image = (const Image *)v;
	SDL_Surface *surface = image->surface;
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
	x0 = SDL_roundf(x0 * ctx->scale) / ctx->scale;
	x1 = SDL_roundf(x1 * ctx->scale) / ctx->scale;
	y0 = SDL_roundf(y0 * ctx->scale) / ctx->scale;
	y1 = SDL_roundf(y1 * ctx->scale) / ctx->scale;

	SDL_FRect bounds = {x0 * ctx->scale, y0 * ctx->scale, (x1 - x0) * ctx->scale, (y1 - y0) * ctx->scale};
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
		.kind = DRAW_IMAGE, .first = first, .count = 6,
		.texture = texture.texture, .headroom = texture.headroom, .clip = ctx->clip, .mask = ctx->mask
	}, bounds);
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
	SDL_DestroySurface(image->surface);
	image->surface = NULL;
}
