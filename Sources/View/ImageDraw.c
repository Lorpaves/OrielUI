#include "ImageDraw.h"
#include "Graphics/Renderer.h"

// 对齐到像素，并取得纹理。看不见时 texture 为空。
static bool prepare(ViewDrawContext *ctx, SDL_Surface *surface, SDL_FRect *rect, bool mask, RenderTexture *texture, SDL_FRect *bounds) {
	float scale = ctx->scale;
	float x0 = SDL_roundf(rect->x * scale) / scale, x1 = SDL_roundf((rect->x + rect->w) * scale) / scale;
	float y0 = SDL_roundf(rect->y * scale) / scale, y1 = SDL_roundf((rect->y + rect->h) * scale) / scale;
	*rect = (SDL_FRect){x0, y0, x1 - x0, y1 - y0};
	*bounds = (SDL_FRect){x0 * scale, y0 * scale, (x1 - x0) * scale, (y1 - y0) * scale};
	*texture = (RenderTexture){0};
	if (view_is_visible(ctx, *bounds)) return renderer_get_texture(ctx->renderer, surface, mask, texture);
	renderer_keep_texture(ctx->renderer, surface); // 滚动回来时不必重新上传
	return true;
}

static bool append(ViewDrawContext *ctx, RenderTexture texture, SDL_FRect bounds, Uint32 first, bool adds) {
	RenderList *list = &ctx->renderer->list;
	return render_list_append(list, (DrawCommand){
		.kind = adds ? DRAW_IMAGE_ADD : DRAW_IMAGE, .first = first, .count = list->vertex_count - first,
		.texture = texture.texture, .headroom = texture.headroom, .clip = ctx->clip, .mask = ctx->mask
	}, bounds);
}

bool image_draw_part(ViewDrawContext *ctx, SDL_Surface *surface, SDL_FRect rect, SDL_FRect source, bool adds, const SDL_Color *tint) {
	RenderTexture texture;
	SDL_FRect bounds;
	if (!prepare(ctx, surface, &rect, tint != NULL, &texture, &bounds)) return false;
	if (!texture.texture) return true;
	RenderList *list = &ctx->renderer->list;
	Uint32 first = list->vertex_count;
	TextVertex *vertices = render_list_add_vertices(list, 6);
	if (!vertices) return false;
	SDL_FColor color = {1, 1, 1, ctx->opacity};
	if (tint) color = (SDL_FColor){tint->r / 255.0f, tint->g / 255.0f, tint->b / 255.0f, tint->a / 255.0f * ctx->opacity};
	float x0 = rect.x, x1 = rect.x + rect.w, y0 = rect.y, y1 = rect.y + rect.h;
	float u0 = source.x, u1 = source.x + source.w, v0 = source.y, v1 = source.y + source.h;
	const TextVertex corners[4] = {
		{.pos = {x0, y0}, .uv = {u0, v0}, .color = color},
		{.pos = {x1, y0}, .uv = {u1, v0}, .color = color},
		{.pos = {x1, y1}, .uv = {u1, v1}, .color = color},
		{.pos = {x0, y1}, .uv = {u0, v1}, .color = color}
	};
	const int order[6] = {0, 1, 2, 2, 3, 0};
	for (int i = 0; i < 6; i++) vertices[i] = corners[order[i]];
	return append(ctx, texture, bounds, first, adds);
}

bool image_draw_mask_gradient(ViewDrawContext *ctx, SDL_Surface *mask, SDL_FRect rect, const Gradient *gradient, SDL_FRect area, bool adds) {
	RenderTexture texture;
	SDL_FRect bounds;
	if (!gradient_validate(gradient) || !prepare(ctx, mask, &rect, true, &texture, &bounds)) return false;
	if (!texture.texture) return true;
	int count;
	GradientVertex *mesh = gradient_create_mesh(gradient, rect, area, ctx->scale, &count);
	if (!mesh) return false;
	RenderList *list = &ctx->renderer->list;
	Uint32 first = list->vertex_count;
	TextVertex *vertices = render_list_add_vertices(list, (Uint32)count);
	for (int i = 0; vertices && i < count; i++) {
		vertices[i] = (TextVertex){
			.pos = mesh[i].pos, .color = mesh[i].color,
			.uv = {(mesh[i].pos.x - rect.x) / rect.w, (mesh[i].pos.y - rect.y) / rect.h}
		};
		vertices[i].color.a *= ctx->opacity;
	}
	SDL_free(mesh);
	return vertices && append(ctx, texture, bounds, first, adds);
}

bool image_draw_surface(ViewDrawContext *ctx, SDL_Surface *surface, SDL_FRect rect, SDL_FRect source) {
	return image_draw_part(ctx, surface, rect, source, false, NULL);
}

bool image_draw_mask(ViewDrawContext *ctx, SDL_Surface *mask, SDL_FRect rect, SDL_Color color) {
	return image_draw_part(ctx, mask, rect, (SDL_FRect){0, 0, 1, 1}, false, &color);
}
