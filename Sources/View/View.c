#include "View.h"
#include "PathDraw.h"
#include "ViewInternal.h"
#include <stdlib.h>

// 普通 View 没有额外内容。背景、边框和阴影已经由 view_draw_tree 处理。
bool SDLCALL view_draw_default_content(const View *view, ViewDrawContext *ctx) {
	(void)view;
	(void)ctx;
	return true;
}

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
		.scale_x = 1.0f, .scale_y = 1.0f,
		.shows_focus_ring = true, .user_interaction_enabled = true,
		.transition = TRANSITION_OPACITY,
		.draw_content = view_draw_default_content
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
	while (view->first_child) { view_destroy(view->first_child); }
	view_forget_events(view);
	animation_deinit(view);
	if (view->clip_cache) {
		path_cache_clear(view->clip_cache);
		SDL_free(view->clip_cache);
		view->clip_cache = NULL;
	}
	if (view->deinit) { view->deinit(view); }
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

// MARK: ---Transform---
bool view_has_transform(const View *v) {
	return SDL_fmodf(v->rotation, 360) != 0 || v->scale_x != 1 || v->scale_y != 1;
}

// 直角使用精确值，避免微小的误差让画面变模糊。
void view_get_rotation(const View *v, float *cosine, float *sine) {
	float quarter = SDL_fmodf(v->rotation, 360) / 90;
	if (quarter == SDL_floorf(quarter)) {
		static const float cosines[4] = {1, 0, -1, 0}, sines[4] = {0, 1, 0, -1};
		int index = ((int)quarter % 4 + 4) % 4;
		*cosine = cosines[index];
		*sine = sines[index];
		return;
	}
	float radians = v->rotation * SDL_PI_F / 180;
	*cosine = SDL_cosf(radians);
	*sine = SDL_sinf(radians);
}

SDL_FPoint view_to_parent_delta(const View *v, SDL_FPoint delta) {
	float cosine, sine;
	view_get_rotation(v, &cosine, &sine);
	float x = delta.x * v->scale_x, y = delta.y * v->scale_y;
	return (SDL_FPoint){x * cosine - y * sine, x * sine + y * cosine};
}

SDL_FPoint view_to_local_delta(const View *view, SDL_FPoint delta) {
	View shown;
	const View *v = animation_get_shown(view, &shown);
	if (!view_has_transform(v) || v->scale_x == 0 || v->scale_y == 0) return delta;
	float cosine, sine;
	view_get_rotation(v, &cosine, &sine);
	return (SDL_FPoint){
		(delta.x * cosine + delta.y * sine) / v->scale_x,
		(delta.y * cosine - delta.x * sine) / v->scale_y
	};
}

SDL_FPoint view_to_local(const View *view, SDL_FPoint point) {
	// 动画途中以看到的位置为准，再换算成视图中的坐标。
	View shown;
	const View *v = animation_get_shown(view, &shown);
	SDL_FPoint center = {v->x + v->width / 2, v->y + v->height / 2};
	SDL_FPoint delta = view_to_local_delta(view, (SDL_FPoint){point.x - center.x, point.y - center.y});
	return (SDL_FPoint){center.x + delta.x + view->x - v->x, center.y + delta.y + view->y - v->y};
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
	return view->hidden || view->scale_x == 0 || view->scale_y == 0 || view->omitted;
}

View *SDLCALL view_default_hit_test(View *view, SDL_FPoint point) {
	if (!view_contains(view, point)) return NULL;
	SDL_FPoint offset = view->scrolling ? view->scrolling->get_offset(view) : (SDL_FPoint){0};
	// 后添加的子视图显示在上面，优先响应。
	for (View *child = view->last_child; child; child = child->prev_sibling) {
		View *hit = view_hit_test(child, (SDL_FPoint){point.x + offset.x, point.y + offset.y});
		if (hit) return hit;
	}
	return view;
}

SDL_FPoint view_convert_to_root(const View *view, SDL_FPoint point) {
	for (; view; view = view->parent) {
		SDL_FPoint center = {view->x + view->width / 2, view->y + view->height / 2};
		SDL_FPoint delta = view_to_parent_delta(view, (SDL_FPoint){point.x - center.x, point.y - center.y}), shift = view->shift;
		point = (SDL_FPoint){center.x + delta.x + shift.x, center.y + delta.y + shift.y};
		if (!view->parent || !view->parent->scrolling) continue;
		SDL_FPoint offset = view->parent->scrolling->get_offset(view->parent);
		point.x -= offset.x;
		point.y -= offset.y;
	}
	return point;
}

SDL_FPoint view_convert_from_root(const View *view, SDL_FPoint point) {
	if (view->parent) {
		point = view_convert_from_root(view->parent, point);
		SDL_FPoint offset = view->parent->scrolling ? view->parent->scrolling->get_offset(view->parent) : (SDL_FPoint){0}, shift = view->shift;
		point = (SDL_FPoint){point.x + offset.x - shift.x, point.y + offset.y - shift.y};
	}
	return view_to_local(view, point);
}

View *view_hit_test(View *view, SDL_FPoint point) {
	if (view_is_hidden(view) || !view->user_interaction_enabled) return NULL;
	SDL_FPoint shift = view->shift;
	point = view_to_local(view, (SDL_FPoint){point.x - shift.x, point.y - shift.y});
	bool custom = view->responder && view->responder->hit_test;
	return custom ? view->responder->hit_test(view, point) : view_default_hit_test(view, point);
}

void view_update_displayed(View *view) {
	const View *parent = view->parent;
	bool covered = parent && !parent->displayed && !parent->omitted; // 外层是隐藏的
	view->displayed = !view->omitted && !view->hidden && !covered;
}
