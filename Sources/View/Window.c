#include "Window.h"
#include "Platform/SystemPanel.h"
#include "Platform/SystemPopup.h"
#include "Platform/SystemSheet.h"
#include "ViewInternal.h"
#include <stdlib.h>

#define WINDOW_PROPERTY "orielui.window" // SDL 的窗口的属性
// 以下由 NSWindow 的 cascadeTopLeftFromPoint: 和 center 得到。
#define CASCADE_DISTANCE 29.0f
#define CASCADE_LEFT 14.0f // 放不下时回到屏幕左上角
#define CENTER_RATIO 0.25f // 居中时，上方的空白占多少
#define RETRY_INTERVAL SDL_MS_TO_NS(500) // 看不见的窗口，或者没有画出来时，多久更新一次

static Window *windows; // 从新到旧，包括已经关闭、等待销毁的
static bool any_closed;
static bool is_active, deactivated; // 应用是否激活，以及是否切换到了别的应用。从来没有激活过时两个都为假

Window *window_find(SDL_Window *window) {
	return window ? SDL_GetPointerProperty(SDL_GetWindowProperties(window), WINDOW_PROPERTY, NULL) : NULL;
}

static Window *skip_closed(Window *window) {
	while (window && (window->closed || window->parent)) window = window->next;
	return window;
}

Window *window_get_first(void) {
	return skip_closed(windows);
}

Window *window_get_next(const Window *window) {
	return skip_closed(window->next);
}

// MARK: ---位置---
// 屏幕上可以放窗口的范围，以及窗口的外框比内容多出的部分，单位为窗口坐标。
static bool get_screen(const Window *window, SDL_Rect *screen, int *top, int *side, int *bottom) {
	SDL_DisplayID display = SDL_GetDisplayForWindow(window->handle);
	*top = *side = *bottom = 0;
	SDL_GetWindowBordersSize(window->handle, top, side, bottom, NULL);
	return SDL_GetDisplayUsableBounds(display ? display : SDL_GetPrimaryDisplay(), screen);
}

void window_center(Window *window) {
	SDL_Rect screen;
	int top, side, bottom, width, height;
	if (!get_screen(window, &screen, &top, &side, &bottom) || !SDL_GetWindowSize(window->handle, &width, &height)) return;
	float space = SDL_max(0, (float)(screen.h - height - top - bottom));
	SDL_SetWindowPosition(window->handle, screen.x + (screen.w - width) / 2, screen.y + top + (int)(space * CENTER_RATIO));
}

// 从正在使用的窗口错开一些，标题栏不会完全重合。
static void cascade(Window *window, const Window *from) {
	SDL_Rect screen;
	int top, side, bottom, width, height, x, y;
	SDL_DisplayID display = SDL_GetDisplayForWindow(from->handle);
	if (!get_screen(window, &screen, &top, &side, &bottom) || (display && !SDL_GetDisplayUsableBounds(display, &screen))) return;
	if (!SDL_GetWindowSize(window->handle, &width, &height) || !SDL_GetWindowPosition(from->handle, &x, &y)) return;
	float unit = view_get_window_unit(window->handle);
	x += (int)(CASCADE_DISTANCE * unit);
	y += (int)(CASCADE_DISTANCE * unit);
	if (x + width + side > screen.x + screen.w || y + height + bottom > screen.y + screen.h) {
		x = screen.x + side + (int)(CASCADE_LEFT * unit);
		y = screen.y + top;
	}
	SDL_SetWindowPosition(window->handle, x, y);
}

static const Window *find_reference(const Window *created) {
	const Window *found = window_find(SDL_GetKeyboardFocus());
	if (found && !found->closed) return found;
	for (found = windows; found; found = found->next) {
		if (found != created && !found->closed && !found->parent && window_is_visible(found)) return found;
	}
	return NULL;
}

// MARK: ---创建和销毁---
// 拖动窗口的边缘时，主循环停在 SDL_PumpEvents 中，直到松开。SDL 在每次刷新时发送这个事件，需要直接绘制。
static bool SDLCALL draw_while_resizing(void *userdata, SDL_Event *event) {
	(void)userdata;
	if (event->type != SDL_EVENT_WINDOW_EXPOSED || event->window.data1 != 1) return true;
	Window *window = window_find(SDL_GetWindowFromID(event->window.windowID));
	if (!window || window->closed) return true;
	view_fit_window(window->content_view, window->handle);
	view_refresh_window(window->handle);
	return true;
}

void window_set_delegate(Window *window, const WindowDelegate *delegate, void *context, void (SDLCALL *destroy_context)(void *)) {
	void *old = window->context;
	void (SDLCALL *destroy_old)(void *) = window->destroy_context;
	window->delegate = delegate ? *delegate : (WindowDelegate){0};
	window->context = context;
	window->destroy_context = destroy_context;
	if (destroy_old) destroy_old(old);
}

static void destroy_window(Window *window) {
	Window **link = &windows;
	while (*link && *link != window) link = &(*link)->next;
	if (*link) *link = window->next;
	// 外部可能仍然持有内容视图，不能把窗口安装的点击手势留给下一个窗口。
	if (window->blank_click) window_set_ends_editing_on_click(window, false);
	view_destroy(window->content_view); // 里面的控件会关闭自己的小窗口
	for (Window *popup = windows, *next; popup; popup = next) { // SDL 销毁窗口时会连同小窗口一起销毁，需要在它之前
		next = popup->next;
		if (popup->parent != window) continue;
		destroy_window(popup);
		next = windows;
	}
	renderer_destory(window->renderer);
	if (window->handle) SDL_DestroyWindow(window->handle);
	window_set_delegate(window, NULL, NULL, NULL);
	free(window);
}

// 准备 handle 的绘制和内容，之后由返回的 Window 持有。失败时连同 handle 一起销毁，返回 NULL。
static Window *attach(SDL_Window *handle, Window *parent) {
	Window *window = calloc(1, sizeof *window);
	if (!window) {
		if (handle) SDL_DestroyWindow(handle);
		return NULL;
	}
	window->released_when_closed = true;
	window->parent = parent;
	window->next = windows;
	windows = window;
	window->handle = handle;
	window->renderer = window->handle ? renderer_create() : NULL;
	View *content = window->renderer && renderer_init(window->renderer, window->handle) ? view_create() : NULL;
	if (!content) {
		destroy_window(window);
		return NULL;
	}
	SDL_SetPointerProperty(SDL_GetWindowProperties(window->handle), WINDOW_PROPERTY, window);
	window_set_content_view(window, content);
	view_release(content);
	return window;
}

Window *window_create(const char *title, float width, float height, WindowStyle style) {
	SDL_WindowFlags flags = SDL_WINDOW_HIDDEN | SDL_WINDOW_HIGH_PIXEL_DENSITY;
	if (style & WINDOW_STYLE_RESIZABLE) flags |= SDL_WINDOW_RESIZABLE;
	if (style & WINDOW_STYLE_UTILITY) flags |= SDL_WINDOW_UTILITY | SDL_WINDOW_ALWAYS_ON_TOP;
	if (!(style & (WINDOW_STYLE_TITLED | WINDOW_STYLE_UTILITY))) flags |= SDL_WINDOW_BORDERLESS;
	Window *window = attach(SDL_CreateWindow(title, SDL_max(1, (int)width), SDL_max(1, (int)height), flags), NULL);
	if (!window) return NULL;
	window->content_view->background = background_color(COLOR_WINDOW_BACKGROUND);
	window->is_panel = style & WINDOW_STYLE_UTILITY;
	if (window->is_panel) system_panel_attach(window->handle);
	window_set_content_size(window, width, height); // Windows 和 X11 的窗口大小以物理像素为单位
	view_fit_window(window->content_view, window->handle);
	const Window *reference = find_reference(window);
	if (reference) cascade(window, reference);
	else window_center(window);
	static bool watching;
	if (!watching) watching = SDL_AddEventWatch(draw_while_resizing, NULL);
	return window;
}

// 不能在创建之后再改为接收键盘：主窗口没有激活过时，SDL_SetWindowFocusable 会读取空指针（SDL 3.4.20）。
Window *window_create_popup(Window *parent, SDL_FRect frame, bool becomes_key) {
	float unit = view_get_window_unit(parent->handle);
	const SDL_WindowFlags focus = becomes_key ? 0 : SDL_WINDOW_NOT_FOCUSABLE;
	return attach(SDL_CreatePopupWindow(parent->handle, (int)SDL_lroundf(frame.x * unit), (int)SDL_lroundf(frame.y * unit),
		SDL_max(1, (int)SDL_ceilf(frame.w * unit)), SDL_max(1, (int)SDL_ceilf(frame.h * unit)),
		SDL_WINDOW_POPUP_MENU | focus | SDL_WINDOW_HIDDEN | SDL_WINDOW_HIGH_PIXEL_DENSITY), parent);
}

SDL_FPoint window_get_popup_origin(const Window *popup) {
	int x = 0, y = 0;
	SDL_GetWindowPosition(popup->handle, &x, &y); // 小窗口的位置相对于 parent
	float unit = view_get_window_unit(popup->handle);
	return (SDL_FPoint){(float)x / unit, (float)y / unit};
}

void window_set_popup_frame(Window *popup, SDL_FRect frame) {
	float unit = view_get_window_unit(popup->handle);
	SDL_SetWindowSize(popup->handle, SDL_max(1, (int)SDL_ceilf(frame.w * unit)), SDL_max(1, (int)SDL_ceilf(frame.h * unit)));
	SDL_SetWindowPosition(popup->handle, (int)SDL_lroundf(frame.x * unit), (int)SDL_lroundf(frame.y * unit));
	popup->needs_redraw = true;
}

void window_resign_popup_key(Window *popup) {
	SDL_SetWindowFocusable(popup->handle, false);
	system_popup_make_key(popup->parent->handle); // 否则 SDL 隐藏它时又会让它回到最前面
}

// MARK: ---表单---
typedef struct WindowSheet {
	Window *window;
	void (SDLCALL *completion)(Window *sheet, int response, void *context);
	void *context;
	void (SDLCALL *destroy_context)(void *context);
} WindowSheet;

Window *window_get_attached_sheet(const Window *window) {
	return window ? window->attached_sheet : NULL;
}

Window *window_get_sheet_parent(const Window *sheet) {
	return sheet && sheet->sheet ? sheet->sheet->window : NULL;
}

static void center_over(Window *window, const Window *parent) {
	int x, y, width, height, parent_width, parent_height;
	if (!SDL_GetWindowPosition(parent->handle, &x, &y) || !SDL_GetWindowSize(parent->handle, &parent_width, &parent_height) || !SDL_GetWindowSize(window->handle, &width, &height)) return;
	SDL_SetWindowPosition(window->handle, x + (parent_width - width) / 2, y + (parent_height - height) / 2);
}

// 先准备好内容，出现时就是完整的。
static void prepare(Window *window) {
	view_fit_window(window->content_view, window->handle);
	view_layout_if_needed(window->content_view);
	if (!window->parent && !view_get_first_responder(window->content_view)) view_focus_next(window->content_view, false); // 与 NSWindow 相同，可以直接打字
}

bool window_begin_sheet(Window *window, Window *sheet, void (SDLCALL *completion)(Window *sheet, int response, void *context), void *context, void (SDLCALL *destroy_context)(void *context)) {
	if (!window || !sheet || window == sheet || window->closed || sheet->closed || sheet->sheet || window->attached_sheet || window_is_visible(sheet)) return SDL_SetError("Can't attach the sheet");
	WindowSheet *state = calloc(1, sizeof *state);
	if (!state) return SDL_OutOfMemory();
	*state = (WindowSheet){window, completion, context, destroy_context};
	sheet->sheet = state;
	window->attached_sheet = sheet;
	prepare(sheet);
	view_handle_event(window->content_view, &(SDL_Event){.window = {.type = SDL_EVENT_WINDOW_MOUSE_LEAVE, .windowID = SDL_GetWindowID(window->handle)}}); // 取消悬停
	view_set_needs_display(window->content_view);
	window_display(sheet);
	if (!system_sheet_begin(window->handle, sheet->handle)) {
		center_over(sheet, window);
		if (SDL_SetWindowParent(sheet->handle, window->handle)) SDL_SetWindowModal(sheet->handle, true);
		SDL_ShowWindow(sheet->handle);
		SDL_RaiseWindow(sheet->handle);
	}
	window_display(sheet);
	return true;
}

void window_end_sheet(Window *sheet, int response) {
	WindowSheet *state = sheet ? sheet->sheet : NULL;
	if (!state) return;
	if (sheet->attached_sheet) window_end_sheet(sheet->attached_sheet, WINDOW_RESPONSE_STOP);
	Window *window = state->window;
	sheet->sheet = NULL;
	window->attached_sheet = NULL;
	if (!system_sheet_end(sheet->handle)) {
		SDL_SetWindowModal(sheet->handle, false);
		SDL_HideWindow(sheet->handle);
		SDL_SetWindowParent(sheet->handle, NULL); // 否则 window 销毁时会一起销毁
		if (!window->closing && window_is_visible(window)) SDL_RaiseWindow(window->handle);
	}
	view_set_needs_display(window->content_view);
	if (state->completion) state->completion(sheet, response, state->context);
	if (state->destroy_context) state->destroy_context(state->context);
	free(state);
	window_close(sheet);
}

void window_close(Window *window) {
	if (!window || window->closing || window->closed) return;
	if (window->sheet) { // 之后会再次调用
		window_end_sheet(window, WINDOW_RESPONSE_STOP);
		return;
	}
	window->closing = true;
	window_end_sheet(window->attached_sheet, WINDOW_RESPONSE_STOP);
	system_sheet_cancel(window->handle);
	window->closing = false;
	window->closing = true;
	if (window->delegate.will_close) window->delegate.will_close(window);
	window->closing = false;
	window->closed = window->released_when_closed;
	window->waits = false;
	SDL_HideWindow(window->handle);
	if (!window->parent) any_closed = true;
}

void window_close_all(void) {
	for (Window *window; (window = window_get_first());) {
		window->released_when_closed = true; // 否则只是隐藏，永远关不完
		window_close(window);
	}
	window_release_closed();
	is_active = deactivated = false;
}

bool window_take_closed(void) {
	bool result = any_closed;
	any_closed = false;
	return result;
}

void window_release_closed(void) {
	for (Window *window = windows, *next; window; window = next) {
		next = window->next;
		if (!window->closed) continue;
		destroy_window(window);
		next = windows; // 销毁视图时可能又关闭了其他窗口
	}
}

// MARK: ---显示---

static void show(Window *window, bool activates) {
	if (window->closed) return;
	window->waits = window->is_panel && deactivated && !activates;
	if (window->waits) return;
	bool hidden = SDL_GetWindowFlags(window->handle) & SDL_WINDOW_HIDDEN;
	if (!hidden) {
		if (activates) SDL_RaiseWindow(window->handle);
		else if (!window->parent) system_panel_order_front(window->handle);
		return;
	}
	prepare(window);
	SDL_SetHint(SDL_HINT_WINDOW_ACTIVATE_WHEN_SHOWN, activates ? "1" : "0");
	SDL_ShowWindow(window->handle);
	SDL_ResetHint(SDL_HINT_WINDOW_ACTIVATE_WHEN_SHOWN);
	if (!activates && !window->parent) system_panel_order_front(window->handle);
	window_display(window);
}

void window_make_key_and_order_front(Window *window) {
	show(window, true);
}

void window_order_front(Window *window) {
	show(window, false);
}

static bool needs_key(SDL_Window *handle, SDL_FPoint location) {
	const Window *window = window_find(handle);
	for (const View *view = window ? view_hit_test(window->content_view, location) : NULL; view; view = view->parent) {
		const ViewResponder *responder = view->responder;
		if (responder && responder->insert_text) return !responder->can_become_first_responder || responder->can_become_first_responder(view);
		if (responder && responder->touch_began) return false;
	}
	return false;
}

void window_set_becomes_key_only_if_needed(Window *window, bool only_if_needed) {
	system_panel_set_needs_key_handler(window->handle, only_if_needed ? needs_key : NULL);
}

void window_order_out(Window *window) {
	window->waits = false;
	SDL_HideWindow(window->handle);
}

// 其他系统上，工具面板不在任务栏中，全部隐藏之后就回不来了。
static bool can_hide_panels(void) {
#ifdef SDL_PLATFORM_MACOS
	return true;
#else
	const Window *window = window_get_first();
	while (window && (window->is_panel || !window_is_visible(window))) window = window_get_next(window);
	return window != NULL;
#endif
}

// 与 NSPanel 的 hidesOnDeactivate 相同，不会挡住别的应用。只在改变时处理，还没有激活过的应用照常显示。
void window_set_application_active(bool active) {
	if (active == is_active) return;
	is_active = active;
	deactivated = !active;
	const bool hides = !active && can_hide_panels();
	for (Window *window = window_get_first(); window; window = window_get_next(window)) {
		if (!window->is_panel) continue;
		if (active && window->waits) window_order_front(window);
		if (!hides || !window_is_visible(window)) continue;
		SDL_HideWindow(window->handle);
		window->waits = true;
	}
}

bool window_is_visible(const Window *window) {
	return !window->closed && !(SDL_GetWindowFlags(window->handle) & SDL_WINDOW_HIDDEN);
}

bool window_is_key(const Window *window) {
	return SDL_GetKeyboardFocus() == window->handle;
}

// MARK: ---属性---
void window_set_title(Window *window, const char *title) {
	SDL_SetWindowTitle(window->handle, title);
	view_set_needs_layout(window->content_view); // 工具栏中显示同样的标题
}

static void SDLCALL end_editing(GestureRecognizer *tap) {
	view_end_editing(tap->view);
}

// 里面的视图优先响应点击，都不响应时才轮到最外层的。
void window_set_ends_editing_on_click(Window *window, bool ends) {
	if (ends == (window->blank_click != NULL)) return;
	if (!ends) view_remove_gesture(window->content_view, window->blank_click);
	window->blank_click = ends ? view_add_tap_gesture(window->content_view, end_editing) : NULL;
}

void window_set_content_view(Window *window, View *view) {
	View *old = window->content_view;
	bool ends_editing = window->blank_click;
	if (old == view || !view || view->internal.destroying || view->parent || view_get_window(view) || animation_is_leaving(view)) return;
	view_retain(view);
	if (old) window_set_ends_editing_on_click(window, false);
	view->sizing_rule_horizontal = view->sizing_rule_vertical = SIZING_RULE_FIXED;
	window->content_view = view;
	window_set_ends_editing_on_click(window, ends_editing);
	view_attach_window(view, window->handle);
	view_fit_window(view, window->handle);
	view_set_needs_layout(view);
	view_set_needs_display(view);
	view_destroy(old);
}

static void set_size(Window *window, bool (SDLCALL *method)(SDL_Window *window, int width, int height), float width, float height) {
	float unit = view_get_window_unit(window->handle);
	method(window->handle, (int)SDL_ceilf(width * unit), (int)SDL_ceilf(height * unit));
}

void window_set_content_size(Window *window, float width, float height) {
	set_size(window, SDL_SetWindowSize, width, height);
}

void window_set_content_min_size(Window *window, float width, float height) {
	set_size(window, SDL_SetWindowMinimumSize, width, height);
}

void window_set_content_max_size(Window *window, float width, float height) {
	set_size(window, SDL_SetWindowMaximumSize, width, height);
}

// MARK: ---事件---
static void notify(Window *window, Uint32 type) {
	const WindowDelegate *delegate = &window->delegate;
	void (SDLCALL *method)(Window *window) = NULL;
	switch (type) {
		case SDL_EVENT_WINDOW_RESIZED: method = delegate->did_resize; break;
		case SDL_EVENT_WINDOW_MOVED: method = delegate->did_move; break;
		case SDL_EVENT_WINDOW_FOCUS_GAINED: method = delegate->did_become_key; break;
		case SDL_EVENT_WINDOW_FOCUS_LOST: method = delegate->did_resign_key; break;
		case SDL_EVENT_WINDOW_MINIMIZED: method = delegate->did_miniaturize; break;
		case SDL_EVENT_WINDOW_RESTORED: method = delegate->did_deminiaturize; break;
		default: break;
	}
	if (method) method(window);
}

// 有表单时不响应点击和按键，点击时提醒用户先处理表单。
static bool blocks_input(const Window *window, const SDL_Event *event) {
	switch (event->type) {
		case SDL_EVENT_KEY_DOWN:
		case SDL_EVENT_KEY_UP:
		case SDL_EVENT_TEXT_INPUT:
		case SDL_EVENT_TEXT_EDITING:
		case SDL_EVENT_MOUSE_MOTION:
		case SDL_EVENT_MOUSE_BUTTON_DOWN:
		case SDL_EVENT_MOUSE_BUTTON_UP:
		case SDL_EVENT_FINGER_DOWN:
		case SDL_EVENT_FINGER_MOTION:
		case SDL_EVENT_FINGER_UP:
		case SDL_EVENT_WINDOW_CLOSE_REQUESTED: break;
		default: return false;
	}
	if (!window->attached_sheet) return window->expected_sheets || system_sheet_is_attached(window->handle);
	if (event->type == SDL_EVENT_MOUSE_BUTTON_DOWN || event->type == SDL_EVENT_FINGER_DOWN) SDL_RaiseWindow(window->attached_sheet->handle);
	return true;
}

void window_send_event(Window *window, const SDL_Event *event) {
	if (event->type == SDL_EVENT_WINDOW_FOCUS_GAINED || event->type == SDL_EVENT_WINDOW_FOCUS_LOST) { // 小窗口与所属的窗口一起激活，见 view_window_is_active
		for (Window *other = windows; other; other = other->next) {
			if (other != window && !other->closed && other->content_view->internal.follows_window_state) view_set_needs_display(other->content_view);
		}
	}
	if (window->closed) return;
	if (window->delegate.handle_event && window->delegate.handle_event(window, event)) return;
	if (window->closed || blocks_input(window, event)) return;
	if (event->type == SDL_EVENT_WINDOW_CLOSE_REQUESTED) {
		bool refuses = window->delegate.should_close && !window->delegate.should_close(window);
		if (!refuses) window_close(window);
		return;
	}
	window->needs_redraw |= renderer_handle_event(window->renderer, event);
	view_fit_window(window->content_view, window->handle);
	if (view_handle_event(window->content_view, event)) view_set_needs_display(window->content_view);
	notify(window, event->type);
}

// MARK: ---更新和绘制---
static bool draw(Window *window) {
	View *root = window->content_view;
	view_fit_window(root, window->handle);
	bool changed = view_layout_if_needed(root);
	changed |= view_take_needs_display(root);
	if (!changed && !window->needs_redraw) return true;
	window->failed = !(changed ? view_draw(root, window->renderer) : view_redraw(window->renderer));
	if (!window->failed) window->needs_redraw = false;
	else if (changed) view_set_needs_display(root);
	if (window->failed) SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "Draw window: %s", SDL_GetError());
	return !window->failed;
}

// 看不见时不绘制。重新出现时会收到事件。
static bool is_drawable(const Window *window) {
	return !window->closed && !(SDL_GetWindowFlags(window->handle) & (SDL_WINDOW_HIDDEN | SDL_WINDOW_MINIMIZED | SDL_WINDOW_OCCLUDED));
}

bool window_views_need_display(const Window *window) {
	return is_drawable(window) && !window->failed && window->content_view->internal.needs_display;
}

void window_display(Window *window) {
	if (window->closed) return;
	view_set_needs_display(window->content_view);
	draw(window);
}

void window_update(Window *window, Uint64 now, Uint64 *next) {
	if (window->closed) return;
	Uint64 wanted;
	if (view_update(window->content_view, now, &wanted)) view_set_needs_display(window->content_view);
	if (window->closed) return;
	bool drawable = is_drawable(window);
	if (drawable && !draw(window)) view_request_update(next, now + RETRY_INTERVAL);
	if (!drawable) { // 动画不需要每次刷新都更新
		if (wanted != VIEW_UPDATE_NEVER) view_request_update(next, SDL_max(wanted, now + RETRY_INTERVAL));
		return;
	}
	view_request_update(next, wanted);
	if (window->renderer->animating) view_request_update(next, now); // 刚开始的动画，view_update 还不知道
	window->renderer->animating = false;
	for (Window *popup = windows, *following; popup; popup = following) {
		following = popup->next;
		if (popup->parent == window) window_update(popup, now, next);
	}
}
