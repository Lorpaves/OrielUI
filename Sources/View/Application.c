#include "Application.h"
#include "Platform/SystemApplication.h"
#include "Text/Font.h"
#include "ViewInternal.h"

static const ApplicationDelegate no_delegate;
static const ApplicationDelegate *delegate = &no_delegate; // 不会是 NULL
static bool running, active;
static Uint32 reopen_event;

Window *application_get_key_window(void) {
	Window *window = window_find(SDL_GetKeyboardFocus());
	return window && !window->closed ? window : NULL;
}

bool application_is_active(void) {
	return SDL_GetKeyboardFocus() != NULL;
}

// MARK: ---在主线程执行---
typedef struct PerformRequest {
	void (SDLCALL *method)(void *context);
	void *context;
	void (SDLCALL *destroy_context)(void *context);
	struct PerformRequest *next;
} PerformRequest;

static SDL_SpinLock requests_lock;
static PerformRequest *requests, **last_request = &requests;

bool application_perform_on_main_thread(void (SDLCALL *method)(void *context), void *context, void (SDLCALL *destroy_context)(void *context)) {
	PerformRequest *request = method ? SDL_malloc(sizeof *request) : NULL;
	if (!request) {
		if (destroy_context) destroy_context(context);
		return false;
	}
	*request = (PerformRequest){method, context, destroy_context, NULL};
	SDL_LockSpinlock(&requests_lock);
	*last_request = request;
	last_request = &request->next;
	SDL_UnlockSpinlock(&requests_lock);
	SDL_PushEvent(&(SDL_Event){.type = renderer_get_wake_event()}); // 先放进队列再唤醒，不会漏掉
	return true;
}

// 只执行现在已有的，其中新添加的等到下一次。performs 为假时只释放。
static void take_requests(bool performs) {
	SDL_LockSpinlock(&requests_lock);
	PerformRequest *request = requests;
	requests = NULL;
	last_request = &requests;
	SDL_UnlockSpinlock(&requests_lock);
	while (request) {
		const PerformRequest taken = *request;
		SDL_free(request);
		request = taken.next;
		if (performs) taken.method(taken.context);
		if (taken.destroy_context) taken.destroy_context(taken.context);
	}
}

// MARK: ---事件---
// 之后可能执行了应用的代码，如按钮的动作、菜单项和快捷键。它可能改变了其他窗口，全部重新绘制。
static bool may_run_actions(Uint32 type) {
	return type == SDL_EVENT_MOUSE_BUTTON_UP || type == SDL_EVENT_FINGER_UP || type == SDL_EVENT_KEY_DOWN || type == SDL_EVENT_TEXT_INPUT ||
		type == SDL_EVENT_DROP_COMPLETE || type >= SDL_EVENT_USER;
}

bool application_send_event(const SDL_Event *event) {
	if (event->type == renderer_get_wake_event()) return true;
	SDL_Window *handle = SDL_GetWindowFromEvent(event);
	Window *window = window_find(handle);
	if (window) {
		window_send_event(window, event);
		if (may_run_actions(event->type)) view_set_needs_display(NULL);
		return true;
	}
	if (handle) return false;
	// 选择了菜单中的一项，交给正在使用的窗口。
	Window *key = application_get_key_window();
	if (key && view_send_menu_event(key->content_view, event)) {
		view_set_needs_display(NULL);
		return true;
	}
	if (event->type == SDL_EVENT_SYSTEM_THEME_CHANGED) {
		for (window = window_get_first(); window; window = window_get_next(window)) window_send_event(window, event);
	}
	return false;
}

void application_update_windows(Uint64 now, Uint64 *next) {
	take_requests(true);
	window_release_closed();
	for (Window *window = window_get_first(); window; window = window_get_next(window)) window_update(window, now, next);
	for (Window *window = window_get_first(); window; window = window_get_next(window)) {
		if (window_views_need_display(window)) view_request_update(next, now); // 在更新后面的窗口时又改变了
	}
	window_release_closed();
}

// MARK: ---应用的状态---
static bool has_visible_window(void) {
	Window *window = window_get_first();
	while (window && !window_is_visible(window)) window = window_get_next(window);
	return window != NULL;
}

// 在 SDL_PumpEvents 中调用，回到主循环再处理。
static void push_reopen(void) {
	SDL_PushEvent(&(SDL_Event){.user = {.type = reopen_event}});
}

static void reopen(void) {
	bool visible = has_visible_window();
	if (delegate->should_handle_reopen && !delegate->should_handle_reopen(visible, delegate->context)) return;
	for (Window *window = window_get_first(); window; window = window_get_next(window)) {
		SDL_WindowFlags flags = SDL_GetWindowFlags(window->handle);
		if (!(flags & (SDL_WINDOW_HIDDEN | SDL_WINDOW_MINIMIZED))) return; // 已经有看得见的
	}
	Window *window = window_get_first();
	while (window && !(SDL_GetWindowFlags(window->handle) & SDL_WINDOW_MINIMIZED)) window = window_get_next(window);
	if (window) SDL_RestoreWindow(window->handle);
}

static bool terminates_after_last_window(void) {
	if (delegate->should_terminate_after_last_window_closed) return delegate->should_terminate_after_last_window_closed(delegate->context);
#ifdef SDL_PLATFORM_MACOS
	return false;
#else
	return true;
#endif
}

static void update_active(void) {
	bool now = application_is_active();
	if (now == active) return;
	active = now;
	void (SDLCALL *method)(void *) = now ? delegate->did_become_active : delegate->did_resign_active;
	if (method) method(delegate->context);
}

static void process(const SDL_Event *event) {
	if (event->type == renderer_get_wake_event()) return;
	if (delegate->handle_event && delegate->handle_event(event, delegate->context)) return;
	if (event->type == SDL_EVENT_QUIT) {
		if (!delegate->should_terminate || delegate->should_terminate(delegate->context)) running = false;
	} else if (event->type == reopen_event && reopen_event) {
		reopen();
	} else if (event->type == SDL_EVENT_DROP_FILE && !event->drop.windowID) {
		if (delegate->open_file) delegate->open_file(event->drop.data, delegate->context);
	} else if (!application_send_event(event) && view_send_menu_event(NULL, event)) { // 没有窗口时，菜单仍然可以使用
		view_set_needs_display(NULL);
	}
}

// 等到下一次刷新。没有看得见的窗口时只等待事件。
static Uint64 wait_frame(Uint64 next) {
	Window *window = application_get_key_window();
	if (!window) window = window_get_first();
	while (window && !window_is_visible(window)) window = window_get_next(window);
	if (window) return renderer_wait_frame(window->renderer, next);
	Uint64 now = SDL_GetTicksNS();
	Uint64 remaining = next > now ? SDL_min(SDL_NS_TO_MS(next - now) + 1, 500) : 0;
	renderer_wait_event((Sint32)remaining);
	return SDL_GetTicksNS();
}

int application_run(const ApplicationDelegate *new_delegate) {
	bool started = !SDL_WasInit(SDL_INIT_VIDEO);
	SDL_SetHint(SDL_HINT_QUIT_ON_LAST_WINDOW_CLOSE, "0"); // 由 should_terminate_after_last_window_closed 决定
	if (!SDL_InitSubSystem(SDL_INIT_VIDEO) || !font_manager_init()) {
		SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "Application init: %s", SDL_GetError());
		return 1;
	}
	delegate = new_delegate ? new_delegate : &no_delegate;
	running = true;
	active = false;
	if (!reopen_event) reopen_event = SDL_RegisterEvents(1);
	system_application_set_reopen_handler(push_reopen);
	if (delegate->did_finish_launching) delegate->did_finish_launching(delegate->context);
	for (Uint64 next = 0; running;) {
		Uint64 now = wait_frame(next);
		SDL_Event event;
		while (running && SDL_PollEvent(&event)) process(&event);
		next = VIEW_UPDATE_NEVER;
		application_update_windows(now, &next);
		update_active();
		if (window_take_closed() && !has_visible_window() && terminates_after_last_window()) SDL_PushEvent(&(SDL_Event){.quit = {.type = SDL_EVENT_QUIT}});
	}
	if (delegate->will_terminate) delegate->will_terminate(delegate->context);
	for (Window *window; (window = window_get_first());) {
		window->released_when_closed = true;
		window_close(window);
	}
	window_release_closed();
	take_requests(false);
	system_application_set_reopen_handler(NULL);
	delegate = &no_delegate;
	font_manager_deinit();
	if (started) SDL_Quit();
	else SDL_QuitSubSystem(SDL_INIT_VIDEO);
	return 0;
}
