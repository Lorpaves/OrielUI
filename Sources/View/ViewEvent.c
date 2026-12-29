#include "Focus.h"
#include "Platform/ScrollGesture.h"
#include "View.h"

// 每个视图都会收到事件，target 和它的外层视图的 over 为真。point 使用父视图的坐标，返回 target 是否在 view 中。
static bool send_pointer(View *view, SDL_FPoint point, const View *target, PointerEvent *event) {
	point = view_to_local(view, point);
	SDL_FPoint offset = view->scrolling ? view->scrolling->get_offset(view) : (SDL_FPoint){0};
	bool over = view == target;
	// 后添加的子视图显示在上面，优先处理。
	for (View *child = view->last_child; child; child = child->prev_sibling) {
		SDL_FPoint shift = child->attachment.shift;
		over |= send_pointer(child, (SDL_FPoint){point.x + offset.x - shift.x, point.y + offset.y - shift.y}, target, event);
	}
	if (view->handle_pointer) {
		event->x = point.x;
		event->y = point.y;
		event->over = over && !event->handled;
		view->handle_pointer(view, event);
	}
	return over;
}

// 只在需要改变时设置，不影响应用自己设置的指针。
static void set_cursor(SDL_SystemCursor shape) {
	static SDL_SystemCursor current = SDL_SYSTEM_CURSOR_DEFAULT;
	static SDL_Cursor *cursor;
	if (shape == current || !SDL_WasInit(SDL_INIT_VIDEO)) return;
	SDL_Cursor *created = SDL_CreateSystemCursor(shape);
	if (!created) return;
	SDL_SetCursor(created);
	SDL_DestroyCursor(cursor);
	cursor = created;
	current = shape;
}

static bool has_glass(const View *view) {
	bool found = view->background_glass != NULL;
	for (const View *child = view->first_child; child && !found; child = child->next_sibling) found = has_glass(child);
	return found;
}

// 手势由第一个能滚动的视图处理，它会在整棵树中找到应该滚动的那一个。
static const ViewScrolling *find_scrolling(const View *view) {
	const ViewScrolling *found = view->scrolling;
	for (const View *child = view->first_child; child && !found; child = child->next_sibling) found = find_scrolling(child);
	return found;
}

bool view_handle_event(View *root, const SDL_Event *event) {
	if (!root) return false;
	float unit = view_get_window_unit(SDL_GetWindowFromEvent(event));
	ScrollGesture gesture;
	if (scroll_gesture_from_event(event, &gesture)) {
		gesture.x /= unit;
		gesture.y /= unit;
		const ViewScrolling *scrolling = find_scrolling(root);
		return scrolling && scrolling->handle_gesture(root, &gesture);
	}
	if (event->type == SDL_EVENT_KEY_DOWN) return focus_handle_key(root, &event->key);
	if (event->type == SDL_EVENT_TEXT_INPUT) return focus_handle_text(root, &(TextEvent){.text = event->text.text});
	if (event->type == SDL_EVENT_TEXT_EDITING) {
		return focus_handle_text(root, &(TextEvent){
			.text = event->edit.text, .composing = true, .start = event->edit.start, .length = event->edit.length
		});
	}
	// 焦点框随窗口激活显示，失去激活后隐藏。
	if (event->type == SDL_EVENT_WINDOW_FOCUS_GAINED || event->type == SDL_EVENT_WINDOW_FOCUS_LOST)
		return focus_get(root) != NULL || has_glass(root); // 液态玻璃的高光也随窗口激活显示

	if (event->type == SDL_EVENT_SYSTEM_THEME_CHANGED) return has_glass(root); // 液态玻璃跟随系统的色调

	PointerEvent pointer = {.time = SDL_GetTicksNS(), .mod = SDL_GetModState()};
	SDL_FPoint point;
	if (event->type == SDL_EVENT_MOUSE_MOTION) {
		point = (SDL_FPoint){event->motion.x / unit, event->motion.y / unit};
		pointer.held = event->motion.state & SDL_BUTTON_LMASK;
	} else if ((event->type == SDL_EVENT_MOUSE_BUTTON_DOWN || event->type == SDL_EVENT_MOUSE_BUTTON_UP) &&
			event->button.button == SDL_BUTTON_LEFT) {
		point = (SDL_FPoint){event->button.x / unit, event->button.y / unit};
		pointer.held = event->type == SDL_EVENT_MOUSE_BUTTON_DOWN;
		pointer.phase = pointer.held ? POINTER_DOWN : POINTER_UP;
		pointer.clicks = event->button.clicks;
	} else if (event->type == SDL_EVENT_WINDOW_MOUSE_LEAVE && !(SDL_GetMouseState(NULL, NULL) & SDL_BUTTON_LMASK)) {
		point = (SDL_FPoint){-1e6f, -1e6f}; // 离开窗口，取消悬停。按住时仍由原来的视图响应
	} else {
		return false;
	}
	send_pointer(root, point, view_hit_test(root, point), &pointer);
	set_cursor(pointer.cursor);
	if (pointer.focus) pointer.changed |= focus_set_clicked(root, pointer.target);
	if (pointer.action) pointer.action(pointer.target);
	return pointer.changed;
}
