#include "ViewInternal.h"

bool view_has_transform(const View *v) {
	const Transform *t = &v->transform;
	return t->scale_x != 1 || t->scale_y != 1 || SDL_fmodf(t->rotation, 360) != 0 || SDL_fmodf(t->rotation_x, 360) != 0 || SDL_fmodf(t->rotation_y, 360) != 0;
}

TransformMatrix view_get_matrix(const View *v) {
	return transform_get_matrix(&v->transform);
}

SDL_FPoint view_get_anchor(const View *v) {
	return (SDL_FPoint){v->x + v->width * v->anchor_point.x, v->y + v->height * v->anchor_point.y};
}

bool view_shows_nothing(const View *v) {
	return !v->double_sided && view_has_transform(v) && transform_faces_away(&v->transform);
}

// MARK: ---放大的内容---
ContentMagnification view_get_content_magnification(const View *view) {
	ContentMagnification result = {.scale = 1};
	const ViewClass *view_class = view_get_class(view);
	if (view_class->get_content_magnification) view_class->get_content_magnification(view, &result);
	return result;
}

SDL_FPoint view_from_content(const View *view, SDL_FPoint point) {
	float scale = view_get_content_magnification(view).scale;
	point = (SDL_FPoint){point.x - view->bounds_origin.x, point.y - view->bounds_origin.y};
	if (scale == 1) return point;
	return (SDL_FPoint){view->x + (point.x - view->x) * scale, view->y + (point.y - view->y) * scale};
}

SDL_FPoint view_to_content(const View *view, SDL_FPoint point) {
	float scale = view_get_content_magnification(view).scale;
	if (scale != 1) point = (SDL_FPoint){view->x + (point.x - view->x) / scale, view->y + (point.y - view->y) / scale};
	return (SDL_FPoint){point.x + view->bounds_origin.x, point.y + view->bounds_origin.y};
}

// MARK: ---坐标---
static const SDL_FPoint nowhere = {-1e9f, -1e9f}; // 不在任何视图中

SDL_FPoint view_to_local_delta(const View *view, SDL_FPoint delta) {
	View shown;
	const View *v = animation_get_shown(view, &shown);
	if (!view_has_transform(v)) return delta;
	// 有透视时各处不同，以锚点处为准。
	TransformMatrix matrix = view_get_matrix(v);
	SDL_FPoint moved = matrix.translation, result;
	matrix.x = (SDL_FPoint){matrix.x.x - moved.x * matrix.tilt_x, matrix.x.y - moved.y * matrix.tilt_x};
	matrix.y = (SDL_FPoint){matrix.y.x - moved.x * matrix.tilt_y, matrix.y.y - moved.y * matrix.tilt_y};
	matrix.translation = (SDL_FPoint){0};
	matrix.tilt_x = matrix.tilt_y = 0;
	return transform_invert(&matrix, delta, &result) ? result : delta;
}

SDL_FPoint view_to_local(const View *view, SDL_FPoint point) {
	// 动画途中以看到的位置为准，再换算成视图中的坐标。
	View shown;
	const View *v = animation_get_shown(view, &shown);
	SDL_FPoint local = {point.x - v->transform.translation.x, point.y - v->transform.translation.y};
	if (view_has_transform(v)) {
		SDL_FPoint anchor = view_get_anchor(v);
		TransformMatrix matrix = view_get_matrix(v);
		if (!transform_invert(&matrix, (SDL_FPoint){point.x - anchor.x, point.y - anchor.y}, &local)) return nowhere;
		local = (SDL_FPoint){anchor.x + local.x, anchor.y + local.y};
	}
	return (SDL_FPoint){local.x + view->x - v->x, local.y + view->y - v->y};
}

SDL_FPoint view_to_parent(const View *view, SDL_FPoint point) {
	if (!view_has_transform(view)) return (SDL_FPoint){point.x + view->transform.translation.x, point.y + view->transform.translation.y};
	SDL_FPoint anchor = view_get_anchor(view);
	TransformMatrix matrix = view_get_matrix(view);
	transform_apply(&matrix, (SDL_FPoint){point.x - anchor.x, point.y - anchor.y}, &point);
	return (SDL_FPoint){anchor.x + point.x, anchor.y + point.y};
}

SDL_FPoint view_convert_to_root(const View *view, SDL_FPoint point) {
	for (; view; view = view->parent) {
		point = view_to_parent(view, point);
		point = (SDL_FPoint){point.x + view->shift.x, point.y + view->shift.y};
		if (view->parent) point = view_from_content(view->parent, point);
	}
	return point;
}

SDL_FPoint view_convert_from_root(const View *view, SDL_FPoint point) {
	if (view->parent) {
		point = view_to_content(view->parent, view_convert_from_root(view->parent, point));
		point = (SDL_FPoint){point.x - view->shift.x, point.y - view->shift.y};
	}
	return view_to_local(view, point);
}
