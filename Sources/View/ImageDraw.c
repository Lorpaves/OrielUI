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

static bool append(ViewDrawContext *ctx, RenderTexture texture, SDL_FRect bounds, Uint32 first, DrawKind kind) {
	RenderList *list = &ctx->renderer->list;
	return render_list_append(list, (DrawCommand){
		.kind = kind, .first = first, .count = list->vertex_count - first,
		.texture = texture.texture, .headroom = texture.headroom, .clip = ctx->clip, .mask = ctx->mask
	}, bounds);
}

static SDL_FColor get_color(const ViewDrawContext *ctx, const SDL_Color *tint) {
	if (!tint) return (SDL_FColor){1, 1, 1, ctx->opacity};
	SDL_FColor color = view_resolve_color(ctx, *tint);
	color.a *= ctx->opacity;
	return color;
}

static void set_quad(TextVertex vertices[6], SDL_FRect rect, SDL_FRect source, SDL_FColor color) {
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
}

static bool draw_quad(ViewDrawContext *ctx, SDL_Surface *surface, SDL_FRect rect, SDL_FRect source, DrawKind kind, const SDL_Color *tint) {
	RenderTexture texture;
	SDL_FRect bounds;
	if (!prepare(ctx, surface, &rect, tint != NULL, &texture, &bounds)) return false;
	if (!texture.texture) return true;
	RenderList *list = &ctx->renderer->list;
	Uint32 first = list->vertex_count;
	TextVertex *vertices = render_list_add_vertices(list, 6);
	if (!vertices) return false;
	set_quad(vertices, rect, source, get_color(ctx, tint));
	return append(ctx, texture, bounds, first, kind);
}

bool image_draw_part(ViewDrawContext *ctx, SDL_Surface *surface, SDL_FRect rect, SDL_FRect source, bool adds, const SDL_Color *tint) {
	return draw_quad(ctx, surface, rect, source, adds ? DRAW_IMAGE_ADD : DRAW_IMAGE, tint);
}

bool image_draw_slices(ViewDrawContext *ctx, SDL_Surface *surface, SDL_FPoint origin, const ImageSpan *columns, int column_count,
		const ImageSpan *rows, int row_count, bool adds, const SDL_Color *tint) {
	if (column_count <= 0 || row_count <= 0) return true;
	SDL_FRect rect = {origin.x, origin.y, columns[column_count - 1].end, rows[row_count - 1].end}, bounds;
	RenderTexture texture;
	if (!prepare(ctx, surface, &rect, tint != NULL, &texture, &bounds)) return false;
	if (!texture.texture) return true;
	RenderList *list = &ctx->renderer->list;
	Uint32 first = list->vertex_count;
	SDL_FColor color = get_color(ctx, tint);
	for (int y = 0; y < row_count; y++) {
		SDL_FRect part = {.y = rect.y + rows[y].start, .h = rows[y].end - rows[y].start};
		if (!view_is_visible(ctx, (SDL_FRect){bounds.x, part.y * ctx->scale, bounds.w, part.h * ctx->scale})) continue; // 很大的背景只画看得见的部分
		for (int x = 0; x < column_count; x++) {
			TextVertex *vertices = render_list_add_vertices(list, 6);
			if (!vertices) return false;
			part.x = rect.x + columns[x].start;
			part.w = columns[x].end - columns[x].start;
			set_quad(vertices, part, (SDL_FRect){columns[x].from, rows[y].from, columns[x].to - columns[x].from, rows[y].to - rows[y].from}, color);
		}
	}
	return list->vertex_count == first || append(ctx, texture, bounds, first, adds ? DRAW_IMAGE_ADD : DRAW_IMAGE);
}

bool image_apply_mask(ViewDrawContext *ctx, SDL_Surface *mask, SDL_FRect rect) {
	const SDL_Color white = {255, 255, 255, 255};
	return draw_quad(ctx, mask, rect, (SDL_FRect){0, 0, 1, 1}, DRAW_IMAGE_MASK, &white);
}

static bool draw_gradient(ViewDrawContext *ctx, SDL_Surface *mask, SDL_FRect rect, const Gradient *gradient, SDL_FRect area, DrawKind kind) {
	RenderTexture texture;
	SDL_FRect bounds;
	if (!gradient_validate(gradient) || !prepare(ctx, mask, &rect, true, &texture, &bounds)) return false;
	if (!texture.texture) return true;
	Gradient resolved;
	gradient = gradient_resolve(gradient, ctx->dark, &resolved);
	if (kind != DRAW_IMAGE_MASK && gradient_is_wide(gradient, false)) ctx->renderer->list.has_deep_color = true;
	GradientMesh mesh = {0};
	if (!gradient_add_mesh(&mesh, gradient, rect, area, ctx->scale)) {
		SDL_free(mesh.vertices);
		return false;
	}
	// 完全不透明的部分保持原样，不需要画。
	int count = 0;
	for (int i = 0; i < mesh.count; i += 3) {
		const GradientVertex *corners = &mesh.vertices[i];
		if (kind == DRAW_IMAGE_MASK && corners[0].color.a >= 1 && corners[1].color.a >= 1 && corners[2].color.a >= 1) continue;
		SDL_memmove(&mesh.vertices[count], corners, 3 * sizeof *corners);
		count += 3;
	}
	mesh.count = count;
	RenderList *list = &ctx->renderer->list;
	Uint32 first = list->vertex_count;
	TextVertex *vertices = render_list_add_vertices(list, (Uint32)mesh.count);
	for (int i = 0; vertices && i < mesh.count; i++) {
		vertices[i] = (TextVertex){
			.pos = mesh.vertices[i].pos, .color = mesh.vertices[i].color,
			.uv = {(mesh.vertices[i].pos.x - rect.x) / rect.w, (mesh.vertices[i].pos.y - rect.y) / rect.h}
		};
		vertices[i].color.a *= ctx->opacity;
	}
	SDL_free(mesh.vertices);
	return vertices && (!count || append(ctx, texture, bounds, first, kind));
}

bool image_draw_mask_gradient(ViewDrawContext *ctx, SDL_Surface *mask, SDL_FRect rect, const Gradient *gradient, SDL_FRect area, bool adds) {
	return draw_gradient(ctx, mask, rect, gradient, area, adds ? DRAW_IMAGE_ADD : DRAW_IMAGE);
}

bool image_apply_gradient_mask(ViewDrawContext *ctx, const Gradient *gradient, SDL_FRect area) {
	const RenderList *list = &ctx->renderer->list;
	SDL_Surface *white = renderer_get_white(ctx->renderer);
	SDL_Rect drawn; // 只需要处理已经画过的地方
	if (!white || !gradient_validate(gradient)) return false;
	if (!SDL_GetRectIntersection(&list->groups[list->current_group - 1].bounds, &ctx->clip, &drawn)) return true;
	return draw_gradient(ctx, white, (SDL_FRect){
		(float)drawn.x / ctx->scale, (float)drawn.y / ctx->scale, (float)drawn.w / ctx->scale, (float)drawn.h / ctx->scale
	}, gradient, area, DRAW_IMAGE_MASK);
}

bool image_draw_surface(ViewDrawContext *ctx, SDL_Surface *surface, SDL_FRect rect, SDL_FRect source) {
	return image_draw_part(ctx, surface, rect, source, false, NULL);
}

bool image_draw_mask(ViewDrawContext *ctx, SDL_Surface *mask, SDL_FRect rect, SDL_Color color) {
	return image_draw_part(ctx, mask, rect, (SDL_FRect){0, 0, 1, 1}, false, &color);
}
