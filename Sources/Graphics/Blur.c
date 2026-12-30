#include "RendererInternal.h"

bool blur_init(Blur *blur, RenderList *list, float variance, int levels, bool exact) {
	*blur = (Blur){.levels = levels};
	float size = (float)(1 << levels);
	// 缩小和放大本身也会模糊一点，需要减去。
	variance = SDL_max(0, variance / (size * size) - (levels ? 0.25f : 0));
	float reach = SDL_sqrtf(exact ? 8 * variance : 7 * variance);
	float weights[BLUR_MAX_TAPS + 1] = {1}, total = 1;
	int count = 0;
	for (int i = 1; i < BLUR_MAX_TAPS && (float)i < reach; i++) {
		float x = (float)i / reach;
		weights[i] = exact ? SDL_expf(-(float)(i * i) / (2 * variance)) : (1 - x * x) * (1 - x * x);
		total += weights[i] * 2;
		count = i;
	}
	// 在两个像素之间取样，一次就能得到两个像素按比例相加的结果。
	float shares[BLUR_MAX_TAPS] = {weights[0] / total};
	blur->tap_count = 1;
	for (int i = 1; i <= count; i += 2) {
		float both = weights[i] + weights[i + 1], distance = (float)i + weights[i + 1] / both;
		for (int side = -1; side <= 1; side += 2) {
			shares[blur->tap_count] = both / total;
			blur->taps[blur->tap_count++] = distance * (float)side;
		}
	}
	blur->margin = (int)SDL_ceilf((reach + 2) * size);
	blur->first_vertex = list->vertex_count;
	TextVertex *vertices = render_list_add_vertices(list, (Uint32)(1 + blur->tap_count) * 6);
	if (!vertices) return false;
	render_set_unit_quad(vertices, (SDL_FColor){1, 1, 1, 1});
	for (int i = 0; i < blur->tap_count; i++) render_set_unit_quad(vertices + 6 + i * 6, (SDL_FColor){1, 1, 1, shares[i]});
	return true;
}

int blur_get_levels(float sigma) {
	int levels = 0;
	while (sigma / (float)(1 << levels) > 4.2f && levels < BLUR_MAX_LEVELS) levels++;
	return levels;
}

bool blur_prepare(const Blur *blur, Renderer *r, int width, int height, SDL_GPUTexture **steps) {
	if (!renderer_prepare_float_pipelines(r)) return false;
	for (int i = 0; i < SDL_max(blur->levels, 1) + 2; i++) {
		int level = SDL_min(i + 1, blur->levels);
		steps[i] = renderer_acquire_target(r, RENDER_FLOAT_FORMAT, width >> level, height >> level);
		if (!steps[i]) return false;
	}
	return true;
}

bool blur_draw_step(const Blur *blur, Renderer *r, RenderFrame *frame, SDL_GPUTexture *source, SDL_GPUTexture *target,
		int width, int height, const float *taps, bool vertical) {
	SDL_FRect whole = {0, 0, (float)width, (float)height};
	if (!renderer_begin_pass(frame, target, (SDL_Rect){0, 0, width, height}, 1, (SDL_FColor){0})) return false;
	for (int i = 0; i < (taps ? blur->tap_count : 1); i++) {
		SDL_FRect moved = whole;
		if (taps) *(vertical ? &moved.y : &moved.x) += taps[i];
		renderer_draw_quad(r, frame, r->shared->pipelines[1][DRAW_IMAGE_ADD], source, blur->first_vertex + (taps ? 6 + (Uint32)i * 6 : 0), moved, 0);
	}
	renderer_end_pass(frame);
	return true;
}

SDL_GPUTexture *blur_shrink(const Blur *blur, Renderer *r, RenderFrame *frame, SDL_GPUTexture *const *steps, int width, int height) {
	int last = SDL_max(blur->levels, 1) - 1;
	for (int i = 1; i <= last; i++) {
		if (!blur_draw_step(blur, r, frame, steps[i - 1], steps[i], width >> (i + 1), height >> (i + 1), NULL, false)) return NULL;
	}
	return steps[last];
}

SDL_GPUTexture *blur_render(const Blur *blur, Renderer *r, RenderFrame *frame, SDL_GPUTexture *source, SDL_GPUTexture *const *steps, int width, int height) {
	SDL_GPUTexture *const *last = steps + SDL_max(blur->levels, 1);
	width >>= blur->levels;
	height >>= blur->levels;
	bool ok = blur_draw_step(blur, r, frame, source, last[0], width, height, blur->taps, false) &&
		blur_draw_step(blur, r, frame, last[0], last[1], width, height, blur->taps, true);
	return ok ? last[1] : NULL;
}
