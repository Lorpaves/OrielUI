#include "PathDraw.h"

enum { MAX_MASK_AREA = 4096 * 4096 };

PathPlacement path_get_placement(const View *view, SDL_FRect view_box) {
	PathPlacement place = {.scale = 1, .x = view->padding.left, .y = view->padding.top};
	if (view_box.w <= 0 || view_box.h <= 0) return place;
	float width = view->width - view->padding.left - view->padding.right;
	float height = view->height - view->padding.top - view->padding.bottom;
	place.scale = SDL_max(0, SDL_min(width / view_box.w, height / view_box.h));
	place.x += (width - view_box.w * place.scale) / 2 - view_box.x * place.scale;
	place.y += (height - view_box.h * place.scale) / 2 - view_box.y * place.scale;
	return place;
}

bool path_cache_update(PathCache *cache, const Path *path, const View *view, SDL_FRect view_box, const StrokeStyle *style,
		bool even_odd, const ViewDrawContext *ctx, SDL_FRect *rect) {
	*rect = (SDL_FRect){0};
	PathPlacement place = path_get_placement(view, view_box);
	float scale = place.scale * ctx->scale;
	int left = (int)SDL_lroundf((view->x + ctx->offset_x) * ctx->scale), top = (int)SDL_lroundf((view->y + ctx->offset_y) * ctx->scale);
	PathCache next;
	SDL_zero(next);
	next.key.version = path_get_version(path);
	next.key.even_odd = !style && even_odd;
	next.key.scale = scale;
	next.key.x = place.x * ctx->scale;
	next.key.y = place.y * ctx->scale;
	if (style) {
		next.key.style = *style;
		float *lengths[] = {&next.key.style.width, &next.key.style.dash, &next.key.style.gap, &next.key.style.dash_phase};
		for (size_t i = 0; i < SDL_arraysize(lengths); i++) *lengths[i] *= scale;
	}
	// 特别大时只生成看得见的部分。
	SDL_FRect bounds = path_get_bounds(path);
	const SDL_Rect *region = NULL;
	bool visible = scale > 0;
	if (bounds.w * scale * bounds.h * scale > (float)MAX_MASK_AREA) {
		visible = visible && SDL_GetRectIntersection(&ctx->clip, &ctx->limit, &next.key.region);
		next.key.region.x -= left;
		next.key.region.y -= top;
		region = &next.key.region;
	}
	if (!visible) {
		path_cache_clear(cache);
		return true;
	}
	if (SDL_memcmp(&cache->key, &next.key, sizeof next.key) != 0) {
		SDL_FPoint offset = {next.key.x, next.key.y};
		bool ok = style ? path_stroke_mask(path, scale, offset, &next.key.style, region, &next.mask)
			: path_fill_mask(path, scale, offset, even_odd, region, &next.mask);
		if (!ok) return false;
		SDL_DestroySurface(cache->mask.surface);
		*cache = next;
	}
	const PathMask *mask = &cache->mask;
	*rect = (SDL_FRect){
		(float)(left + mask->rect.x) / ctx->scale, (float)(top + mask->rect.y) / ctx->scale,
		(float)mask->rect.w / ctx->scale, (float)mask->rect.h / ctx->scale
	};
	return true;
}

void path_cache_clear(PathCache *cache) {
	SDL_DestroySurface(cache->mask.surface);
	SDL_zerop(cache);
}
