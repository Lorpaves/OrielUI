#include "Focus.h"
#include "Graphics/Renderer.h"
#include "Platform/SystemFocus.h"
#include "Foundation/utils.h"

// 以下数值与 macOS 27 的焦点框一致，由实测得到。
#define RING_OUTSET 3.0f // 比视图大一圈
#define RING_WIDTH 3.5f  // 向内盖住视图边缘 0.5

// MARK: ---Focus---
static bool can_focus(const View *view, bool keyboard_navigation) {
	if (view->focus_rule == FOCUS_NONE || view->width <= 0 || view->height <= 0) return false;
	if (view->focus_rule == FOCUS_SYSTEM && !keyboard_navigation) return false;
	return !view->can_focus || view->can_focus(view);
}

static View *find_focused(View *view) {
	if (view_is_hidden(view)) return NULL;
	if (view->focused) return view;
	View *found = NULL;
	for (View *child = view->first_child; child && !found; child = child->next_sibling) found = find_focused(child);
	return found;
}

View *focus_get(View *root) {
	View *focused = root ? find_focused(root) : NULL;
	return focused && can_focus(focused, focus_get_preferences(false).keyboard_navigation) ? focused : NULL;
}

static bool assign_focus(View *view, const View *target) {
	bool changed = view->focused != (view == target);
	view->focused = view == target;
	if (changed && view->focus_changed) view->focus_changed(view);
	for (View *child = view->first_child; child; child = child->next_sibling) changed |= assign_focus(child, target);
	return changed;
}

// 由内到外滚动每一层。没有考虑中间的旋转和缩放。
static void reveal(const View *view) {
	SDL_FRect rect = {view->x, view->y, view->width, view->height};
	for (View *parent = view->parent; parent; parent = parent->parent) {
		if (!parent->scrolling) continue;
		SDL_FPoint position = parent->scrolling->reveal(parent, rect);
		rect.x -= position.x;
		rect.y -= position.y;
		// 比可见区域大的部分会被裁剪，外层只需要露出剩下的。
		SDL_FRect bounds = {parent->x, parent->y, parent->width, parent->height}, visible;
		if (SDL_GetRectIntersectionFloat(&rect, &bounds, &visible)) rect = visible;
	}
}

bool focus_set(View *root, View *view) {
	if (!root) return false;
	bool changed = assign_focus(root, view);
	if (changed && view) reveal(view);
	return changed;
}

bool focus_set_clicked(View *root, View *view) {
	return assign_focus(root, view);
}

// 按顺序遍历，记录当前焦点前后可以切换的视图。
typedef struct FocusSearch {
	bool keyboard_navigation;
	bool passed; // 已经经过当前的焦点
	View *first, *last, *before, *after;
} FocusSearch;

// 隐藏的视图不能切换到，但焦点所在的视图隐藏后，仍然从它的位置继续。
static void search(View *view, bool visible, FocusSearch *result) {
	visible = visible && !view_is_hidden(view);
	if (view->focused) {
		result->passed = true;
	} else if (visible && can_focus(view, result->keyboard_navigation)) {
		if (!result->first) result->first = view;
		result->last = view;
		if (!result->passed) result->before = view;
		else if (!result->after) result->after = view;
	}
	for (View *child = view->first_child; child; child = child->next_sibling) search(child, visible, result);
}

bool focus_move(View *root, bool backward) {
	if (!root) return false;
	FocusSearch result = {.keyboard_navigation = focus_get_preferences(false).keyboard_navigation};
	search(root, true, &result);
	View *next = backward ? result.before : result.after;
	if (!next) next = backward ? result.last : result.first;
	return next && focus_set(root, next);
}

// MARK: ---Key---
// 快捷键不需要焦点，由第一个处理它的视图响应。
static void send_shortcut(View *view, KeyEvent *event) {
	if (view_is_hidden(view)) return;
	if (view->handle_key) view->handle_key(view, event);
	for (View *child = view->first_child; child && !event->handled; child = child->next_sibling) send_shortcut(child, event);
}

// 依次交给有焦点的视图、快捷键，都不处理时 Tab 用来切换焦点。
bool focus_handle_key(View *root, const SDL_KeyboardEvent *key) {
	if (!root) return false;
	KeyEvent event = {
		.key = key->key, .mod = key->mod, .repeat = key->repeat, .time = SDL_GetTicksNS(), .focused = true
	};
	// 盖在上面的内容（如菜单）先收到。
	for (View *child = root->last_child; child && !event.handled; child = child->prev_sibling) {
		if (child->floating && !child->hidden && child->handle_key) child->handle_key(child, &event);
	}
	if (event.handled) {
		if (event.action) event.action(event.target);
		return event.changed;
	}
	View *focused = focus_get(root);
	if (focused && focused->handle_key) focused->handle_key(focused, &event);
	event.focused = false;
	if (!event.handled) send_shortcut(root, &event);
	if (event.action) event.action(event.target);
	if (event.handled) return event.changed;
	bool is_tab = event.key == SDLK_TAB && !(event.mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI));
	return is_tab && focus_move(root, event.mod & SDL_KMOD_SHIFT);
}

bool focus_handle_text(View *root, TextEvent *event) {
	for (const View *child = root ? root->last_child : NULL; child; child = child->prev_sibling) {
		if (child->floating && !child->hidden && child->handle_key) return false; // 菜单打开时不输入文字
	}
	View *focused = focus_get(root);
	if (!focused || !focused->handle_text) return false;
	focused->handle_text(focused, event);
	if (event->action) event->action(event->target);
	return event->changed;
}

// MARK: ---Draw---
bool focus_draw_ring(const View *view, ViewDrawContext *ctx) {
	if (!view->focused || !view->shows_focus_ring) return true;
	// 窗口没有激活时按键不会送到这里，不显示焦点框。
	SDL_Window *window = ctx->renderer->window;
	if (window && !(SDL_GetWindowFlags(window) & SDL_WINDOW_INPUT_FOCUS)) return true;
	FocusPreferences preferences = focus_get_preferences(ctx->dark);
	if (!can_focus(view, preferences.keyboard_navigation)) return true;
	const CornerRadii *radii = &view->corner_radius;
	View ring = {
		.x = view->x - RING_OUTSET, .y = view->y - RING_OUTSET,
		.width = view->width + RING_OUTSET * 2, .height = view->height + RING_OUTSET * 2,
		.corner_radius = {
			radii->top_left + RING_OUTSET, radii->top_right + RING_OUTSET,
			radii->bottom_left + RING_OUTSET, radii->bottom_right + RING_OUTSET
		},
		.border = {.width = RING_WIDTH, .color = preferences.ring_color},
		.opacity = 1
	};
	return view_draw_background(&ring, ctx);
}
