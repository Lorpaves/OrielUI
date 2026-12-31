#include "View.h"
#include "View/SubviewInternal.h"
#include "PathDraw.h"
#include "ViewInternal.h"
#include <stdlib.h>

// MARK: ---Class---
const ViewClass *view_get_class(const View *view) {
	static const ViewClass plain = {0};
	return view->view_class ? view->view_class : &plain;
}

ViewClass view_class_inherit(const ViewClass *superclass) {
    ViewClass result = *superclass;
    result.superclass = superclass;
    return result;
}

bool view_is_kind_of(const View *view, const ViewClass *view_class) {
    const ViewClass *current = view->view_class;
    while (current && current != view_class) current = current->superclass;
	return current != NULL;
}

// MARK: ---LifeCycle---

View *view_create(void) {
	View *view = calloc(1, sizeof(View));
	if (!view) { return NULL; }
	view_init(view);
	view_manage_allocation(view);
	return view;
}

void view_init(View *view) {
	if (!view) { return; }
	*view = (View){
		.opacity = 1.0f,
		.transform = TRANSFORM_IDENTITY, .anchor_point = {0.5f, 0.5f}, .double_sided = true,
		.shows_focus_ring = true, .user_interaction_enabled = true,
		.transition = TRANSITION_OPACITY
	};
}

void view_set_hidden(View *view, bool hidden) {
	if (view->hidden == hidden) return;
	view->hidden = hidden;
	view_set_needs_layout(view);
}

void view_set_padding(View *view, EdgeInset padding) {
	view->padding = padding;
	view_set_needs_layout(view);
}

void view_set_spacing(View *view, float spacing) {
	if (view->spacing == spacing) return;
	view->spacing = spacing;
	view_set_needs_layout(view);
}

void view_set_axis(View *view, enum Axis axis) {
	if (view->axis == axis) return;
	view->axis = axis;
	view_set_needs_layout(view);
}

void view_set_opacity(View *view, float opacity) {
	if (view->opacity == opacity) return;
	view->opacity = opacity;
	view_set_needs_display(view);
}

void view_set_corner_radii(View *view, CornerRadii radii) {
	view->corner_radius = radii;
	view_set_needs_display(view);
}

bool view_is_dark(const View *view) {
	while (view && view->appearance == APPEARANCE_INHERIT) view = view->parent;
	return view ? view->appearance == APPEARANCE_DARK : SDL_GetSystemTheme() == SDL_SYSTEM_THEME_DARK;
}

// 子视图链表不负责增减引用。重排、换父视图、进入和离开动画都只转移同一份引用。
static void unlink_view(View *child) {
	View *parent = child->parent;
	if (!parent) return;
	if (child->prev_sibling) child->prev_sibling->next_sibling = child->next_sibling;
	else parent->first_child = child->next_sibling;
	if (child->next_sibling) child->next_sibling->prev_sibling = child->prev_sibling;
	else parent->last_child = child->prev_sibling;
	child->parent = child->prev_sibling = child->next_sibling = NULL;
	child->omitted = child->follows_parent = false;
	child->shift = (SDL_FPoint){0};
	view_note_removed(child);
}

void view_remove_from_superview(View *view) {
	View *parent = view_get_superview(view);
	if (!parent) return;
	view_set_needs_layout(view);
	unlink_view(view);
	if (animation_leave(parent, view, view->internal.references != 0)) return;
	animation_reset(view);
	view_release(view);
}

static bool prepare_insertion(View *parent, View *child) {
	if (!parent || !child || parent->internal.destroying || child->internal.destroying) return false;
	for (View *ancestor = parent; ancestor; ancestor = ancestor->parent) {
		if (ancestor == child) return false;
	}
	if (!child->parent && !animation_is_leaving(child)) {
		if (child->internal.window && view_get_window(child)) return false;
		view_retain(child);
	}
	view_set_needs_layout(child);
	unlink_view(child);
	animation_return(child, parent);
	view_set_needs_layout(parent);
	return true;
}

static void link_last(View *self, View *subview) {
	if (self->last_child) {
		self->last_child->next_sibling = subview;
	} else {
		self->first_child = subview;
	}
	subview->prev_sibling = self->last_child;
	self->last_child = subview;
	subview->parent = self;
	subview->next_sibling = NULL;
}

void view_add_subview(View *parent, View *child) {
	if (prepare_insertion(parent, child)) link_last(parent, child);
}

void view_insert_subview_left(View *parent, View *child, View *before) {
	if (!before || before == child || before->parent != parent || !prepare_insertion(parent, child)) return;
	child->parent = parent;
	child->prev_sibling = before->prev_sibling;
	child->next_sibling = before;
	if (before->prev_sibling) before->prev_sibling->next_sibling = child;
	else parent->first_child = child;
	before->prev_sibling = child;
}

void view_insert_subview_right(View *parent, View *child, View *after) {
	if (!after || after == child || after->parent != parent || !prepare_insertion(parent, child)) return;
	child->parent = parent;
	child->next_sibling = after->next_sibling;
	child->prev_sibling = after;
	if (after->next_sibling) after->next_sibling->prev_sibling = child;
	else parent->last_child = child;
	after->next_sibling = child;
}

void view_attach_subview(View *self, View *subview) {
	unlink_view(subview);
	link_last(self, subview);
}

void view_detach_subview(View *subview) {
	unlink_view(subview);
	animation_reset(subview);
}

bool view_dismiss_subview(View *subview) {
	View *parent = subview->parent;
	unlink_view(subview);
	if (animation_leave(parent, subview, true)) { return true; }
	link_last(parent, subview);
	return false;
}

void view_set_context(View *view, void *context, void (SDLCALL *destroy_context)(void *)) {
	if (!view || view->internal.destroying) {
		if (destroy_context) destroy_context(context);
		return;
	}
	void *old = view->internal.context;
	void (SDLCALL *destroy_old)(void *) = view->internal.destroy_context;
	view->internal.context = context;
	view->internal.destroy_context = destroy_context;
	if (destroy_old) destroy_old(old);
}

void view_manage_allocation(View *view) {
	SDL_assert(view && !view->internal.references && !view->parent);
	view->internal.references = 1;
}

View *view_retain(View *view) {
	if (!view || !view->internal.references || view->internal.destroying) return NULL;
	view->internal.references++;
	return view;
}

void view_release(View *view) {
	if (!view || !view->internal.references) return;
	// 归还外部引用时不能把仍由父视图持有的控件移除。
	if (view->internal.references > 1) view->internal.references--;
	else view_destroy(view);
}

void view_destroy(View *view) {
	if (!view || view->internal.destroying) return;
	view->internal.destroying = true; // 释放上下文时可能再次进入
	view_set_needs_layout(view);
	unlink_view(view);
	view_forget_window(view);
	view_leave_window(view);
	if (view->internal.references > 1) {
		// 外部仍持有它。保留子视图和控件数据，但不能再使用旧窗口及父视图的动画。
		view->internal.window = 0;
		animation_reset(view);
		view->internal.destroying = false;
		view_release(view);
		return;
	}
	while (view->first_child) { view_destroy(view->first_child); }
	view_forget_states(view);
	view_forget_events(view);
	animation_deinit(view);
	if (view->internal.clip_cache) {
		path_cache_clear(view->internal.clip_cache);
		SDL_free(view->internal.clip_cache);
		view->internal.clip_cache = NULL;
	}
	if (view_get_class(view)->deinit) { view_get_class(view)->deinit(view); }
	if (view->internal.destroy_context) view->internal.destroy_context(view->internal.context);
	view->internal.context = NULL;
	view->internal.destroy_context = NULL;
	if (view->internal.references) free(view);
}

void view_destroy_animated(View *view) {
	if (!view) { return; }
	View *parent = view->parent;
	view_set_needs_layout(view);
	unlink_view(view);
	if (!parent || !animation_leave(parent, view, true)) { view_destroy(view); }
}

// MARK: ---Scroll---
// 由内到外滚动每一层。没有考虑中间的旋转和缩放。
void view_scroll_rect_to_visible(const View *view, SDL_FRect rect) {
	for (View *parent = view->parent; parent; parent = parent->parent) {
		const ViewClass *view_class = view_get_class(parent);
		if (!view_class->scroll_rect_to_visible) continue;
		SDL_FPoint origin = view_class->scroll_rect_to_visible(parent, rect);
		rect.x -= origin.x;
		rect.y -= origin.y;
		float scale = view_get_content_magnification(parent).scale;
		if (scale != 1) rect = (SDL_FRect){parent->x + (rect.x - parent->x) * scale, parent->y + (rect.y - parent->y) * scale, rect.w * scale, rect.h * scale};
		// 比可见区域大的部分会被裁剪，外层只需要露出剩下的。
		SDL_FRect bounds = {parent->x, parent->y, parent->width, parent->height}, visible;
		if (SDL_GetRectIntersectionFloat(&rect, &bounds, &visible)) rect = visible;
	}
}

// MARK: ---Window---
float view_get_window_unit(SDL_Window *window) {
	float scale = window ? SDL_GetWindowDisplayScale(window) : 0, density = window ? SDL_GetWindowPixelDensity(window) : 0;
	return scale > 0 && density > 0 ? scale / density : 1;
}

bool view_fit_window(View *root, SDL_Window *window) {
	int width, height;
	if (!root || !SDL_GetWindowSize(window, &width, &height)) return false;
	float unit = view_get_window_unit(window);
	root->width = (float)width / unit;
	root->height = (float)height / unit;
	return true;
}

// MARK: ---Hit Test---
bool view_contains(const View *view, SDL_FPoint point) {
	View shown;
	const View *v = animation_get_shown(view, &shown);
	if (point.x < view->x || point.x >= view->x + v->width || point.y < view->y || point.y >= view->y + v->height) return false;
	if (!view->clip_path) return true;
	PathPlacement place = path_get_placement(v, view->clip_view_box);
	return place.scale > 0 && path_contains(view->clip_path, (SDL_FPoint){
		(point.x - view->x - place.x) / place.scale, (point.y - view->y - place.y) / place.scale
	}, view->clip_even_odd);
}

bool view_is_hidden(const View *view) {
	return view->hidden || view->transform.scale_x == 0 || view->transform.scale_y == 0 || view->omitted;
}

View *SDLCALL view_default_hit_test(View *view, SDL_FPoint point) {
	if (!view_contains(view, point)) return NULL;
	SDL_FPoint inner = view_to_content(view, point);
	// 后添加的子视图显示在上面，优先响应。
	for (View *child = view->last_child; child; child = child->prev_sibling) {
		View *hit = view_hit_test(child, inner);
		if (hit) return hit;
	}
	return view;
}

View *view_hit_test(View *view, SDL_FPoint point) {
	View shown;
	if (view_is_hidden(view) || !view->user_interaction_enabled || view_shows_nothing(animation_get_shown(view, &shown))) return NULL;
	SDL_FPoint shift = view->shift;
	point = view_to_local(view, (SDL_FPoint){point.x - shift.x, point.y - shift.y});
	bool custom = view->responder && view->responder->hit_test;
	return custom ? view->responder->hit_test(view, point) : view_default_hit_test(view, point);
}

void view_update_displayed(View *view) {
	const View *parent = view->parent;
	bool covered = parent && !parent->internal.displayed && !parent->omitted; // 外层是隐藏的
	view->internal.displayed = !view->omitted && !view->hidden && !covered;
}
