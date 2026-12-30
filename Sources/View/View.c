#include "View.h"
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
	view->allocated = true;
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

bool view_is_dark(const View *view) {
	while (view && view->appearance == APPEARANCE_INHERIT) view = view->parent;
	return view ? view->appearance == APPEARANCE_DARK : SDL_GetSystemTheme() == SDL_SYSTEM_THEME_DARK;
}

// 0.  make sure it's parent must be `self`.
// 1. check the subview's position: head, tail or in the middle
// 2. head:  check if it's only child of it's parent.
// 		- if it is: clear parent first child and last child pointer
// 		- if not: which means it's first child,  make it's right sibling to first child.
// 3. tail: since we checked it's only child case, so we only need deal with the only case which it's last child.
//		- make it's left sibling to parent's last child. make sure the new last child's right sibling to be NULL;
// 4. middle:
// 		- update it's left sibling's right sibling to it's right sibling.
// 		- update it's right sibling's left to it's left sibling.
// 5. free up it's left, right sibling and parent.
static void unlink_view(View *subview) {
	View *self = subview->parent;
	if (!self) { return; }
	if (self->first_child == subview) {
		if (self->last_child == subview) {
			self->first_child = NULL;
			self->last_child = NULL;
		} else {
			self->first_child = subview->next_sibling;
			self->first_child->prev_sibling = NULL;
		}
	} else if (self->last_child == subview) {
		self->last_child = subview->prev_sibling;
		subview->prev_sibling->next_sibling = NULL;
	} else {
		subview->prev_sibling->next_sibling = subview->next_sibling;
		subview->next_sibling->prev_sibling = subview->prev_sibling;
	}
	subview->prev_sibling = NULL;
	subview->next_sibling = NULL;
	subview->parent = NULL;
	subview->omitted = subview->follows_parent = false;
	subview->shift = (SDL_FPoint){0};
	view_note_removed(subview);
}

void view_remove_subview(View *self, View *subview) {
	if (!self || !subview || subview->parent != self) { return; }
	view_set_needs_layout(subview);
	unlink_view(subview);
	if (!animation_leave(self, subview, false)) { animation_reset(subview); }
}

// 准备添加到 parent，先离开原来的位置，保留正在进行的动画。
static void detach_view(View *subview, View *parent) {
	view_set_needs_layout(subview);
	unlink_view(subview);
	animation_return(subview, parent);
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

// 1. if subview already has a parent, remove it first. It may be `self`, then it moves to the end.
// 2. get self's last child, last child if exists it will be  subview's  left sibling, point the left sib right to the current subview;
// 3. assign the subview to self's last child
// 4. the subview's left is old last child, right is null;
void view_add_subview(View *self, View *subview) {
	if (!self || !subview || self == subview) { return; }
	detach_view(subview, self);
	view_set_needs_layout(self);
	link_last(self, subview);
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

void view_destroy(View *view) {
	if (!view) { return; }
	view_set_needs_layout(view);
	unlink_view(view);
	view_forget_window(view);
	view_leave_window(view);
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
	if (view->allocated) { free(view); }
}

void view_destroy_animated(View *view) {
	if (!view) { return; }
	View *parent = view->parent;
	view_set_needs_layout(view);
	unlink_view(view);
	if (!parent || !animation_leave(parent, view, true)) { view_destroy(view); }
}

void view_insert_subview_left(View *self,  View *subview, View *target_view) {
  if  (!self || !subview || !target_view) { return; }
	
	if (subview == target_view || subview == self ||  target_view == self) { return; }

	if (target_view->parent != self) { return; }

	detach_view(subview, self);
	view_set_needs_layout(self);
	if (target_view == self->first_child) {
		self->first_child = subview;
	} else {
		target_view->prev_sibling->next_sibling = subview;
	}
	subview->prev_sibling = target_view->prev_sibling;
	target_view->prev_sibling = subview;
	subview->next_sibling = target_view;

	subview->parent = self;
}

void view_insert_subview_right(View *self, View *subview, View* target_view) {
 if (!self || !subview || !target_view) { return; }

 if (self == subview || self == target_view ||  subview == target_view) { return; }
 if (target_view->parent != self) { return; }
 
 detach_view(subview, self);
	view_set_needs_layout(self);

 // check if it's last child 
 if (self->last_child == target_view) {
	self->last_child = subview;
 } else {
	 target_view->next_sibling->prev_sibling = subview;
 }
 subview->prev_sibling = target_view;
 subview->next_sibling = target_view->next_sibling;
 target_view->next_sibling = subview;
 subview->parent = self;
}

static int get_subviews_count(View *view) {
	View *current = view->first_child;
	if (!current) { return 0; }
	int num_of_subviews = 1;
	while (current) {
		num_of_subviews += 1;
		current = current->next_sibling;
	}
	return num_of_subviews;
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
