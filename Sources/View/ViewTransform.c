#include "ViewInternal.h"

static TransformParts get_parts(const View *v) {
	return (TransformParts){
		.scale_x = v->scale_x, .scale_y = v->scale_y, .rotation_x = v->rotation_x, .rotation_y = v->rotation_y, .rotation = v->rotation,
		.translation = v->translation, .perspective = v->perspective
	};
}

bool view_has_transform(const View *v) {
	return v->scale_x != 1 || v->scale_y != 1 || SDL_fmodf(v->rotation, 360) != 0 || SDL_fmodf(v->rotation_x, 360) != 0 || SDL_fmodf(v->rotation_y, 360) != 0;
}

Transform view_get_transform(const View *v) {
	TransformParts parts = get_parts(v);
	return transform_make(&parts);
}

SDL_FPoint view_get_anchor(const View *v) {
	return (SDL_FPoint){v->x + v->width * v->anchor_point.x, v->y + v->height * v->anchor_point.y};
}

bool view_shows_nothing(const View *v) {
	if (v->double_sided || !view_has_transform(v)) return false;
	TransformParts parts = get_parts(v);
	return transform_faces_away(&parts);
}

// MARK: ---坐标---
static const SDL_FPoint nowhere = {-1e9f, -1e9f}; // 不在任何视图中

SDL_FPoint view_to_local_delta(const View *view, SDL_FPoint delta) {
	View shown;
	const View *v = animation_get_shown(view, &shown);
	if (!view_has_transform(v)) return delta;
	// 有透视时各处不同，以锚点处为准。
	Transform transform = view_get_transform(v);
	SDL_FPoint moved = transform.translation, result;
	transform.x = (SDL_FPoint){transform.x.x - moved.x * transform.tilt_x, transform.x.y - moved.y * transform.tilt_x};
	transform.y = (SDL_FPoint){transform.y.x - moved.x * transform.tilt_y, transform.y.y - moved.y * transform.tilt_y};
	transform.translation = (SDL_FPoint){0};
	transform.tilt_x = transform.tilt_y = 0;
	return transform_invert(&transform, delta, &result) ? result : delta;
}

SDL_FPoint view_to_local(const View *view, SDL_FPoint point) {
	// 动画途中以看到的位置为准，再换算成视图中的坐标。
	View shown;
	const View *v = animation_get_shown(view, &shown);
	SDL_FPoint local = {point.x - v->translation.x, point.y - v->translation.y};
	if (view_has_transform(v)) {
		SDL_FPoint anchor = view_get_anchor(v);
		Transform transform = view_get_transform(v);
		if (!transform_invert(&transform, (SDL_FPoint){point.x - anchor.x, point.y - anchor.y}, &local)) return nowhere;
		local = (SDL_FPoint){anchor.x + local.x, anchor.y + local.y};
	}
	return (SDL_FPoint){local.x + view->x - v->x, local.y + view->y - v->y};
}

SDL_FPoint view_to_parent(const View *view, SDL_FPoint point) {
	if (!view_has_transform(view)) return (SDL_FPoint){point.x + view->translation.x, point.y + view->translation.y};
	SDL_FPoint anchor = view_get_anchor(view);
	Transform transform = view_get_transform(view);
	transform_apply(&transform, (SDL_FPoint){point.x - anchor.x, point.y - anchor.y}, &point);
	return (SDL_FPoint){anchor.x + point.x, anchor.y + point.y};
}

SDL_FPoint view_convert_to_root(const View *view, SDL_FPoint point) {
	for (; view; view = view->parent) {
		point = view_to_parent(view, point);
		point = (SDL_FPoint){point.x + view->shift.x, point.y + view->shift.y};
		if (!view->parent) continue;
		point.x -= view->parent->bounds_origin.x;
		point.y -= view->parent->bounds_origin.y;
	}
	return point;
}

SDL_FPoint view_convert_from_root(const View *view, SDL_FPoint point) {
	if (view->parent) {
		point = view_convert_from_root(view->parent, point);
		SDL_FPoint origin = view->parent->bounds_origin, shift = view->shift;
		point = (SDL_FPoint){point.x + origin.x - shift.x, point.y + origin.y - shift.y};
	}
	return view_to_local(view, point);
}
