#include "Focus.h"
#include "Platform/ScrollGesture.h"
#include "View.h"

// point 使用父视图的坐标，reachable 表示这个位置没有被裁剪，也没有被前面的视图挡住。
// 返回是否落在 view 或它的子视图上。
static bool send_pointer(View *view, SDL_FPoint point, bool reachable, PointerEvent *event) {
	point = view_to_local(view, point);
	reachable = reachable && !view_is_hidden(view);
	bool over = reachable && view_contains(view, point);
	if (view->clip_to_bounds) reachable = over;
	if (reachable && view->passes_pointer) reachable = view->passes_pointer(view, point);

	SDL_FPoint inner = point;
	if (view->scrolling) {
		SDL_FPoint offset = view->scrolling->get_offset(view);
		inner = (SDL_FPoint){point.x + offset.x, point.y + offset.y};
	}
	// 后添加的子视图显示在上面，优先处理。
	for (View *child = view->last_child; child; child = child->prev_sibling) {
		SDL_FPoint shift = child->attachment.shift;
		if (!send_pointer(child, (SDL_FPoint){inner.x - shift.x, inner.y - shift.y}, reachable, event)) continue;
		reachable = false;
		over = true;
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
		return focus_get(root) != NULL;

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
	send_pointer(root, point, true, &pointer);
	set_cursor(pointer.cursor);
	if (pointer.focus) pointer.changed |= focus_set_clicked(root, pointer.target);
	if (pointer.action) pointer.action(pointer.target);
	return pointer.changed;
}
