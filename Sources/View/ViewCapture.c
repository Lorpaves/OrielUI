#include "ViewInternal.h"
#include "Graphics/RenderCapture.h"

static bool capturing;

bool view_is_drawing_to_screen(void) {
	return !capturing;
}

// 图片中只需要 view 的内容，与它在窗口中的样子无关。改变之前的数值保存在 saved。
static void isolate(View *view, View *saved) {
	*saved = *view;
	view->parent = NULL; // 与外层无关，如合并的液态玻璃
	view->hidden = view->omitted = false;
	view->opacity = 1;
	view->blend_mode = BLEND_MODE_NORMAL;
	view->transform = TRANSFORM_IDENTITY;
	view->shift = (SDL_FPoint){0};
}

static void restore(View *view, const View *saved) {
	view->parent = saved->parent;
	view->hidden = saved->hidden;
	view->omitted = saved->omitted;
	view->opacity = saved->opacity;
	view->blend_mode = saved->blend_mode;
	view->transform = saved->transform;
	view->shift = saved->shift;
}

SDL_Surface *view_cache_display_in_rect(View *view, SDL_FRect rect, Renderer *renderer, float scale) {
	if (!view || !renderer || capturing) {
		SDL_SetError(capturing ? "Can not save an image while drawing another one" : "Missing view or renderer");
		return NULL;
	}
	if (scale <= 0) scale = renderer_get_scale(renderer);
	// 不因为很小的误差多出一个像素。
	double width = SDL_ceil((double)rect.w * (double)scale - 0.01), height = SDL_ceil((double)rect.h * (double)scale - 0.01);
	Renderer *offscreen = renderer_begin_capture(renderer, (int)SDL_clamp(width, 0.0, 1e6), (int)SDL_clamp(height, 0.0, 1e6), scale);
	if (!offscreen) return NULL;

	bool dark = view_is_dark(view);
	SDL_FPoint origin = {rect.x - view->x, rect.y - view->y};
	capturing = true;
	renderer_reset_list(offscreen);
	bool animated = view_prepare_tree(view);
	animation_present(view, animated); // 动画途中为现在看到的样子，不推进动画
	View saved;
	isolate(view, &saved);
	bool ok = view_build_list(view, offscreen, (SDL_FPoint){view->x + origin.x, view->y + origin.y}, dark);
	restore(view, &saved);
	animation_restore(view, animated);
	renderer_finish_list(offscreen, ok);
	capturing = false;
	return ok ? renderer_finish_capture(offscreen) : NULL;
}

SDL_Surface *view_cache_display(View *view, Renderer *renderer, float scale) {
	return view_cache_display_in_rect(view, view ? (SDL_FRect){view->x, view->y, view->width, view->height} : (SDL_FRect){0}, renderer, scale);
}
