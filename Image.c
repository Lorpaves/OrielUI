#include "Image.h"
#include "Renderer.h"
#include "utils.h"
#include <float.h>

// 默认按 1 像素 = 1 逻辑单位显示，宽度确定后高度按比例计算。
static Size SDLCALL fitting_size(View *view, float width, float height) {
	(void)height;
	const SDL_Surface *surface = TO_VIEW(view, Image)->surface;
	if (!surface || surface->w <= 0 || surface->h <= 0) return (Size){0};
	if (width == FLT_MAX) width = (float)surface->w;
	return (Size){.width = width, .height = width * (float)surface->h / (float)surface->w};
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
	float left = v->x + v->padding.left, top = v->y + v->padding.top;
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

	SDL_GPUTexture *texture = renderer_get_texture(ctx->renderer, surface);
	if (!texture) return false;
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
		.texture = texture, .clip = ctx->clip, .mask = ctx->mask
	});
}

static void SDLCALL deinit_view(View *view) {
	image_deinit(TO_VIEW(view, Image));
}

bool image_init(Image *image, const char *path) {
	*image = (Image){0};
	view_init(&image->base);
	image->base.type = VIEW_TYPE_IMAGE;
	image->base.alignment_x = image->base.alignment_y = 0.5f;
	image->base.clip_to_bounds = true; // 图片不盖住边框，并跟随圆角
	image->base.fitting_size = fitting_size;
	image->base.get_min_width = no_min_size;
	image->base.get_min_height = no_min_size;
	image->base.draw_content = image_draw;
	image->base.deinit = deinit_view;
	if (!path) return true;
	image->surface = SDL_LoadSurface(path);
	return image->surface != NULL;
}

Image *image_create(const char *path) {
	Image *image = calloc(1, sizeof(Image));
	if (!image) return NULL;
	if (!image_init(image, path)) {
		free(image);
		return NULL;
	}
	return image;
}

void image_deinit(Image *image) {
	if (!image) return;
	SDL_DestroySurface(image->surface);
	image->surface = NULL;
}
