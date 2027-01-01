#pragma once
#include "View/Application.h"
#include "test_touch_screen.h"

// 需要窗口，但是不需要显卡，也不会显示在屏幕上。已经初始化过视频时返回 false。
static bool begin_dummy_video(void) {
	if (SDL_WasInit(SDL_INIT_VIDEO)) return false;
	SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "dummy");
	bool ready = SDL_InitSubSystem(SDL_INIT_VIDEO);
	SDL_ResetHint(SDL_HINT_VIDEO_DRIVER);
	return ready;
}

static void press_window_key(SDL_Window *window, View *root, SDL_Keycode key) {
	view_handle_event(root, &(SDL_Event){.key = {.type = SDL_EVENT_KEY_DOWN, .windowID = SDL_GetWindowID(window), .key = key, .down = true}});
}

static View *other_root;

static bool SDLCALL mark_other_window(View *view, const KeyPress *press) {
	(void)view;
	if (press->key == SDLK_1) view_set_needs_display(other_root);
	if (press->key == SDLK_2) view_destroy(other_root);
	if (press->key == SDLK_3) view_set_needs_display(NULL);
	return true;
}

// 每个窗口分别记录是否需要重新绘制，互不影响。
static void test_window_roots(void) {
	if (!begin_dummy_video()) {
		printf("SKIP: %s，没有可用的窗口\n", __func__);
		return;
	}
	static const ViewResponder keys = {.press_began = mark_other_window};
	enum { COUNT = 12 }; // 不限个数
	SDL_Window *windows[COUNT];
	View roots[COUNT], child;
	for (int i = 0; i < COUNT; i++) {
		windows[i] = SDL_CreateWindow("roots", 100, 100, SDL_WINDOW_HIDDEN);
		assert(windows[i]);
		init_box(&roots[i], 100, 100);
		assert(!view_get_window(&roots[i]));
		view_attach_window(&roots[i], windows[i]);
	}
	for (int i = 0; i < COUNT; i++) assert(view_get_window(&roots[i]) == windows[i] && view_get_root(windows[i]) == &roots[i]);
	Uint64 next;
	for (int i = 0; i < COUNT; i++) view_update(&roots[i], 1, &next);
	view_init(&child);
	view_add_subview(&roots[1], &child);
	assert(view_get_window(&child) == windows[1]);
	view_set_needs_display(&child);
	assert(!view_update(&roots[0], 2, &next) && view_update(&roots[1], 2, &next) && !view_update(&roots[1], 3, &next));
	// 在一个窗口的回调中改变另一个窗口。
	roots[0].focus_rule = FOCUS_ALWAYS;
	roots[0].responder = &keys;
	view_become_first_responder(&roots[0]);
	view_update(&roots[0], 3, &next);
	other_root = &roots[2];
	press_window_key(windows[0], &roots[0], SDLK_1);
	assert(!view_update(&roots[1], 4, &next) && view_update(&roots[2], 4, &next));
	press_window_key(windows[0], &roots[0], SDLK_3);
	for (int i = 1; i < COUNT; i++) assert(view_update(&roots[i], 5, &next));
	press_window_key(windows[0], &roots[0], SDLK_2);
	assert(!view_get_root(windows[2]) && view_get_root(windows[0]) == &roots[0]);
	// 从窗口中移除的视图不知道属于哪里，全部重新绘制。
	view_remove_from_superview(&child);
	for (int i = 0; i < COUNT; i++) {
		if (i != 2) view_update(&roots[i], 6, &next);
	}
	view_set_needs_display(&child);
	assert(!view_get_window(&child) && view_update(&roots[0], 7, &next) && view_update(&roots[3], 7, &next));

	// 换掉窗口的内容，以及移到另一个窗口。
	view_attach_window(&roots[3], windows[4]);
	assert(!view_get_root(windows[3]) && view_get_window(&roots[3]) == windows[4] && !view_get_window(&roots[4]));
	view_destroy(&roots[4]);
	assert(view_get_root(windows[4]) == &roots[3]);
	SDL_DestroyWindow(windows[5]); // 先销毁窗口也可以
	assert(!view_get_window(&roots[5]));
	for (int i = 0; i < COUNT; i++) {
		if (i != 2 && i != 4) view_destroy(&roots[i]);
		if (i != 5) SDL_DestroyWindow(windows[i]);
	}
	view_destroy(&child);
	SDL_QuitSubSystem(SDL_INIT_VIDEO);
	printf("PASS: %s\n", __func__);
}

static void move_drag(SDL_Window *window, View *root, float x, float y, bool held) {
	view_handle_event(root, &(SDL_Event){.motion = {.type = SDL_EVENT_MOUSE_MOTION, .windowID = SDL_GetWindowID(window), .state = held ? SDL_BUTTON_LMASK : 0, .x = x, .y = y}});
}

static void press_drag(SDL_Window *window, View *root, bool down, float x, float y) {
	view_handle_event(root, &(SDL_Event){.button = {
		.type = down ? SDL_EVENT_MOUSE_BUTTON_DOWN : SDL_EVENT_MOUSE_BUTTON_UP, .windowID = SDL_GetWindowID(window), .button = SDL_BUTTON_LEFT, .clicks = 1, .x = x, .y = y
	}});
}

static void begin_window_drag(SDL_Window *window, View *root) {
	press_drag(window, root, true, 10, 10);
	move_drag(window, root, 20, 20, true);
	assert(drag_begun && view_is_dragging());
}

// 系统不支持拖出窗口时，由我们自己处理，可以拖到另一个窗口。两个窗口左右各一个，中间相隔 100。
static void test_drag_between_windows(void) {
	if (!begin_dummy_video()) {
		printf("SKIP: %s，没有可用的窗口\n", __func__);
		return;
	}
	DragStage stage, other;
	drag_stage_init(&stage);
	drag_stage_init(&other);
	View *root = &stage.root, *second = &other.root;
	SDL_Window *windows[2] = {SDL_CreateWindow("a", 200, 200, 0), SDL_CreateWindow("b", 200, 200, 0)};
	SDL_SetWindowPosition(windows[0], 100, 100);
	SDL_SetWindowPosition(windows[1], 400, 150);
	int x, y;
	SDL_GetWindowPosition(windows[1], &x, &y);
	assert(x == 400 && y == 150);
	view_attach_window(root, windows[0]);
	view_attach_window(second, windows[1]);

	// 位置换算到另一个窗口中，松开后由它接收。(320, 120) 是另一个窗口的 (20, 70)。
	begin_window_drag(windows[0], root);
	move_drag(windows[0], root, 100, 80, true);
	assert(drop.view == &stage.box);
	Uint64 next;
	view_update(second, 1, &next);
	move_drag(windows[0], root, 320, 120, true);
	assert(drop.view == &other.inner && drop.location.x == 20 && drop.location.y == 70 && drop.source == &stage.card && SDL_strcmp(drop.calls, "EXE") == 0);
	assert(view_update(second, 2, &next) && next != VIEW_UPDATE_NEVER); // 预览图画在两个窗口中
	press_drag(windows[0], root, false, 320, 120);
	assert(!view_is_dragging() && drag_ended.count == 1 && drag_ended.view == &stage.card && drag_ended.operation == DRAG_OPERATION_MOVE);

	// 两个窗口之间没有接收的视图。取消时滑回原来的窗口。
	drag_begun = false;
	begin_window_drag(windows[0], root);
	move_drag(windows[0], root, 250, 50, true);
	assert(view_get_dragging_operation() == DRAG_OPERATION_NONE);
	press_drag(windows[0], root, false, 250, 50);
	assert(drag_ended.count == 1); // 还在滑动
	view_update(second, 3, &next);
	assert(drag_ended.count == 1);
	view_update(root, SDL_NS_PER_SECOND, &next);
	view_update(root, SDL_NS_PER_SECOND * 2, &next);
	assert(drag_ended.count == 2 && drag_ended.operation == DRAG_OPERATION_NONE);

	// 指针所在的另一个窗口关闭后，仍然可以拖回来。开始的窗口关闭时取消。
	drag_begun = false;
	begin_window_drag(windows[0], root);
	move_drag(windows[0], root, 320, 120, true);
	view_destroy(second);
	assert(view_is_dragging());
	SDL_zero(drop.calls);
	move_drag(windows[0], root, 100, 80, true);
	assert(drop.view == &stage.box && SDL_strcmp(drop.calls, "E") == 0);
	view_destroy(root);
	assert(!view_is_dragging());
	for (int i = 0; i < 2; i++) SDL_DestroyWindow(windows[i]);
	SDL_QuitSubSystem(SDL_INIT_VIDEO);
	printf("PASS: %s\n", __func__);
}

static struct { TextField *next; int submits, defaults; const char *text; } returned;

static void SDLCALL submit_return(TextField *field) {
	returned.submits++;
	if (returned.text) text_field_set_text(field, returned.text);
	if (returned.next) view_become_first_responder(&returned.next->base);
}

static void SDLCALL destroy_on_return(TextField *field) {
	returned.submits++;
	view_destroy(&field->base);
}

static void SDLCALL note_default(Button *button, void *context) {
	(void)button;
	(void)context;
	returned.defaults++;
}

static bool selected_all(const TextField *field) {
	return field->base.is_first_responder && field->anchor == 0 && field->caret == field->length && field->scroll == 0;
}

// 与 NSTextField 的 textDidEndEditing: 相同。
static void test_text_field_return(void) {
	View root;
	TextField *field = text_field_create("a very long text that does not fit in the field"), *second = text_field_create("second");
	Button *button = button_create("OK");
	button->shortcut = SDLK_RETURN;
	button_set_action(button, note_default, NULL, NULL);
	init_box(&root, 200, 200);
	root.axis = AXIS_VERTICAL;
	view_add_subview(&root, &field->base);
	view_release(&field->base);
	view_add_subview(&root, &second->base);
	view_release(&second->base);
	view_layout(&root);
	SDL_zero(returned);
	// 没有其他响应时，全选并从头显示，再输入时替换全部。
	view_become_first_responder(&field->base);
	assert(selected_all(field));
	text_field_select(field, field->length, field->length);
	assert(field->scroll > 0);
	send_key(&root, SDLK_RETURN, 0, false);
	assert(selected_all(field));
	send_key(&root, SDLK_RIGHT, SDL_KMOD_LSHIFT, false); // 移动光标之后恢复滚动
	assert(field->caret == field->length && field->scroll > 0);
	send_key(&root, SDLK_KP_ENTER, 0, false);
	view_send_text(&root, "abc");
	assert(SDL_strcmp(field->text, "abc") == 0 && field->caret == 3);
	// 默认按钮只在没有 on_submit 时触发。
	view_add_subview(&root, &button->base);
	view_release(&button->base);
	view_layout(&root);
	send_key(&root, SDLK_RETURN, 0, false);
	assert(returned.defaults == 1 && selected_all(field));
	field->on_submit = submit_return;
	send_key(&root, SDLK_RETURN, 0, false);
	assert(returned.submits == 1 && returned.defaults == 1 && selected_all(field));
	// 其中改变内容后仍然全选，换到另一个输入框后不再选回来。
	returned.text = "changed";
	send_key(&root, SDLK_RETURN, 0, false);
	assert(SDL_strcmp(field->text, "changed") == 0 && selected_all(field));
	returned.text = "";
	send_key(&root, SDLK_RETURN, 0, false);
	assert(field->length == 0 && selected_all(field));
	returned.text = NULL;
	returned.next = second;
	send_key(&root, SDLK_RETURN, 0, false);
	assert(!field->base.is_first_responder && selected_all(second));
	// 其中销毁自己。
	view_become_first_responder(&field->base);
	field->on_submit = destroy_on_return;
	send_key(&root, SDLK_RETURN, 0, false);
	assert(returned.submits == 5 && root.first_child == &second->base);
	view_destroy(&root);
	font_manager_deinit();
	printf("PASS: %s\n", __func__);
}

static struct { char log[96]; bool refuses; Window *window; } window_calls;

static void log_window_call(const char *name) {
	SDL_strlcat(window_calls.log, name, sizeof window_calls.log);
	SDL_strlcat(window_calls.log, " ", sizeof window_calls.log);
}

static bool window_calls_are(const char *expected) {
	bool same = SDL_strcmp(window_calls.log, expected) == 0;
	if (!same) printf("调用了 %s，应为 %s\n", window_calls.log, expected);
	*window_calls.log = '\0';
	return same;
}

static bool SDLCALL ask_close(Window *window) {
	(void)window;
	log_window_call("ask");
	return !window_calls.refuses;
}

static void SDLCALL note_will_close(Window *window) {
	log_window_call(window->content_view ? "close" : "empty");
	window_close(window); // 重复关闭没有影响
}

static void SDLCALL note_resize(Window *window) {
	log_window_call(window->content_view->width == 260 ? "resize" : "stale");
}

static void SDLCALL note_become_key(Window *window) {
	(void)window;
	log_window_call("key");
}

static void SDLCALL note_resign_key(Window *window) {
	(void)window;
	log_window_call("nokey");
}

static bool SDLCALL block_text(Window *window, const SDL_Event *event) {
	(void)window;
	return event->type == SDL_EVENT_TEXT_INPUT;
}

static void SDLCALL close_from_button(Button *button, void *context) {
	(void)context;
	window_close(window_find(view_get_window(&button->base)));
	button_set_title(button, "closed"); // 回到主循环之后才销毁
	log_window_call("click");
}

static const WindowDelegate window_delegate = {
	.should_close = ask_close, .will_close = note_will_close, .did_resize = note_resize, .did_become_key = note_become_key, .did_resign_key = note_resign_key, .handle_event = block_text
};

static bool send_window_event(Window *window, Uint32 type) {
	return application_send_event(&(SDL_Event){.window = {.type = type, .windowID = SDL_GetWindowID(window->handle)}});
}

static bool send_window_button(Window *window, bool down, float x, float y) {
	return application_send_event(&(SDL_Event){.button = {
		.type = down ? SDL_EVENT_MOUSE_BUTTON_DOWN : SDL_EVENT_MOUSE_BUTTON_UP, .windowID = SDL_GetWindowID(window->handle), .button = SDL_BUTTON_LEFT, .clicks = 1, .x = x, .y = y
	}});
}

static int count_windows(void) {
	int count = 0;
	for (Window *window = window_get_first(); window; window = window_get_next(window)) count++;
	return count;
}

static void SDLCALL release_window_context(void *context) {
	++*(int *)context;
}

// 只创建，不显示。
static void test_window_objects(void) {
	SDL_SetHint(SDL_HINT_MAC_BACKGROUND_APP, "1");
	bool ready = SDL_InitSubSystem(SDL_INIT_VIDEO);
	Window *first = ready ? window_create("first", 200, 100, WINDOW_STYLE_TITLED | WINDOW_STYLE_RESIZABLE) : NULL;
	if (!first) {
		printf("SKIP: %s，没有可用的窗口或显卡\n", __func__);
		if (ready) SDL_QuitSubSystem(SDL_INIT_VIDEO);
		return;
	}
	View *root = first->content_view;
	assert(root->width == 200 && root->height == 100 && view_get_window(root) == first->handle && window_find(first->handle) == first);
	assert(!window_is_visible(first) && !window_is_key(first) && count_windows() == 1);
	// 所有窗口共用显卡和着色器，先关闭第一个也没有影响。
	Window *second = window_create("second", 200, 100, WINDOW_STYLE_BORDERLESS);
	assert(second && second->renderer->device == first->renderer->device && second->renderer->shared == first->renderer->shared && first->renderer->shared->users == 2);
	assert(window_get_first() == second && window_get_next(second) == first && !window_get_next(first));
	assert(SDL_GetWindowFlags(second->handle) & SDL_WINDOW_BORDERLESS && !(SDL_GetWindowFlags(second->handle) & SDL_WINDOW_RESIZABLE));

	// 大小
	int replaced = 0, closed_context = 0;
	WindowDelegate local = window_delegate;
	window_set_delegate(first, &local, &replaced, release_window_context);
	window_set_delegate(first, &local, &closed_context, release_window_context);
	local = (WindowDelegate){0}; // 之后不再依赖这份方法表
	assert(replaced == 1 && window_get_context(first) == &closed_context);
	window_set_content_size(first, 260, 120);
	SDL_SyncWindow(first->handle); // X11 上不会立即生效
	send_window_event(first, SDL_EVENT_WINDOW_RESIZED);
	assert(window_calls_are("resize ") && root->width == 260);
	window_set_content_min_size(first, 150, 80);
	int width, height;
	SDL_GetWindowMinimumSize(first->handle, &width, &height);
	assert(width == (int)(150 * view_get_window_unit(first->handle)));
	send_window_event(first, SDL_EVENT_WINDOW_FOCUS_GAINED);
	send_window_event(first, SDL_EVENT_WINDOW_FOCUS_LOST);
	assert(window_calls_are("key nokey "));

	// 换掉内容
	View *content = view_create();
	window_set_content_view(first, content);
	view_release(content);
	assert(first->content_view == content && content->width == 260 && view_get_window(content) == first->handle);

	// 点击之后全部窗口重新绘制，移动时只有自己。
	Uint64 next;
	view_take_needs_display(second->content_view);
	application_send_event(&(SDL_Event){.motion = {.type = SDL_EVENT_MOUSE_MOTION, .windowID = SDL_GetWindowID(first->handle), .x = 5, .y = 5}});
	assert(!second->content_view->internal.needs_display);
	send_window_button(first, true, 5, 5);
	send_window_button(first, false, 5, 5);
	assert(second->content_view->internal.needs_display);
	next = VIEW_UPDATE_NEVER;
	application_update_windows(1000, &next); // 看不见时不绘制，也不会一直更新
	assert(next > 1000 && second->content_view->internal.needs_display && !window_views_need_display(second));

	// 先询问，再关闭。自己的 SDL 窗口不处理。
	window_calls.refuses = true;
	send_window_event(first, SDL_EVENT_WINDOW_CLOSE_REQUESTED);
	assert(window_calls_are("ask ") && count_windows() == 2);
	window_calls.refuses = false;
	send_window_event(first, SDL_EVENT_WINDOW_CLOSE_REQUESTED);
	assert(window_calls_are("ask close ") && count_windows() == 1 && window_get_first() == second && window_take_closed() && !window_take_closed());
	SDL_WindowID closed = SDL_GetWindowID(first->handle);
	send_window_event(first, SDL_EVENT_WINDOW_CLOSE_REQUESTED);
	assert(window_calls_are(""));
	assert(!closed_context);
	application_update_windows(2000, &next);
	assert(closed_context == 1);
	assert(!SDL_GetWindowFromID(closed) && second->renderer->shared->users == 1);
	assert(!application_send_event(&(SDL_Event){.window = {.type = SDL_EVENT_WINDOW_CLOSE_REQUESTED, .windowID = closed}}));

	// 没有销毁时可以再次使用。
	second->released_when_closed = false;
	window_set_delegate(second, &window_delegate, NULL, NULL);
	window_close(second);
	assert(window_calls_are("close ") && count_windows() == 1 && !window_is_visible(second));
	second->released_when_closed = true;

	// 在按钮的回调中关闭自己所在的窗口。
	Button *button = button_create("close");
	View *held_button = button_as_view(button);
	button_set_action(button, close_from_button, NULL, NULL);
	view_add_subview(second->content_view, &button->base);
	view_layout(second->content_view);
	float x = button->base.x + button->base.width / 2, y = button->base.y + button->base.height / 2;
	send_window_button(second, true, x, y);
	send_window_button(second, false, x, y);
	assert(window_calls_are("close click ") && !count_windows());
	window_release_closed();

	// 只有外部持有的按钮和它内嵌的 Label 留下，可以交给另一个窗口。
	assert(held_button && !held_button->parent && !view_get_window(held_button));
	assert(button->label.base.parent == held_button);
	button_set_enabled(button, false);
	Window *again = window_create("again", 100, 100, WINDOW_STYLE_TITLED);
	assert(again && again->renderer->shared->users == 1);
	View *held_root = view_retain(window_get_content_view(again));
	view_add_subview(held_root, held_button);
	view_release(held_button);
	assert(view_get_window(held_button) == again->handle);
	window_set_ends_editing_on_click(again, true);
	assert(held_root->gestures);
	window_close(again);
	window_release_closed();
	assert(!view_get_window(held_root) && !held_root->gestures && held_button->parent == held_root);
	view_release(held_root);
	window_take_closed();
	SDL_QuitSubSystem(SDL_INIT_VIDEO);
	printf("PASS: %s\n", __func__);
}

// 点击空白处取消输入，默认关闭。
static void test_window_end_editing(void) {
	SDL_SetHint(SDL_HINT_MAC_BACKGROUND_APP, "1");
	bool ready = SDL_InitSubSystem(SDL_INIT_VIDEO);
	Window *window = ready ? window_create("editing", 200, 200, WINDOW_STYLE_TITLED) : NULL;
	if (!window) {
		printf("SKIP: %s，没有可用的窗口或显卡\n", __func__);
		if (ready) SDL_QuitSubSystem(SDL_INIT_VIDEO);
		return;
	}
	for (int i = 0; i < 2; i++) { // 换掉内容之后仍然有效
		if (i) {
			View *content = view_create();
			window_set_content_view(window, content);
			view_release(content);
		}
		View *root = window->content_view;
		root->axis = AXIS_VERTICAL;
		root->alignment_x = 0;
		Button *button = button_create("OK");
		TextField *field = text_field_create("abc");
		Label *label = label_create("label");
		view_add_subview(root, &button->base);
		view_release(&button->base);
		view_add_subview(root, &field->base);
		view_release(&field->base);
		view_add_subview(root, &label->base);
		view_release(&label->base);
		view_layout(root);
		const View *targets[] = {&button->base, &field->base, &label->base, NULL};
		for (int ends = i; ends < 2; ends++) {
			if (!i) window_set_ends_editing_on_click(window, ends);
			for (int k = 0; k < 4; k++) {
				const View *target = targets[k];
				float x = target ? target->x + 5 : 190, y = target ? target->y + target->height / 2 : 190;
				view_become_first_responder(&field->base);
				send_window_button(window, true, x, y);
				assert(field->base.is_first_responder); // 松开时才取消，移动之后不算
				send_window_button(window, false, x, y);
				assert(field->base.is_first_responder == !(ends && k >= 2));
			}
		}
	}
	window_set_ends_editing_on_click(window, true); // 重复设置没有影响
	assert(window->content_view->gestures == window->blank_click && !window->blank_click->next);
	window_set_ends_editing_on_click(window, false);
	assert(!window->content_view->gestures && !window->blank_click);
	window_close(window);
	window_release_closed();
	window_take_closed();
	SDL_QuitSubSystem(SDL_INIT_VIDEO);
	printf("PASS: %s\n", __func__);
}

typedef struct { char log[96]; int quits; } RunCalls;

static void log_run_call(RunCalls *calls, const char *name) {
	SDL_strlcat(calls->log, name, sizeof calls->log);
	SDL_strlcat(calls->log, " ", sizeof calls->log);
}

static void SDLCALL launch_application(void *context) {
	log_run_call(context, "launch");
	Window *window = window_create("run", 100, 100, WINDOW_STYLE_TITLED);
	if (window) window_set_delegate(window, &window_delegate, NULL, NULL);
	SDL_PushEvent(&(SDL_Event){.drop = {.type = SDL_EVENT_DROP_FILE, .data = "/a.txt"}});
	SDL_PushEvent(&(SDL_Event){.quit = {.type = SDL_EVENT_QUIT}});
	if (window) SDL_PushEvent(&(SDL_Event){.window = {.type = SDL_EVENT_WINDOW_CLOSE_REQUESTED, .windowID = SDL_GetWindowID(window->handle)}});
	else SDL_PushEvent(&(SDL_Event){.quit = {.type = SDL_EVENT_QUIT}});
}

static bool SDLCALL refuse_first_quit(void *context) {
	log_run_call(context, "ask");
	RunCalls *calls = context;
	return calls->quits++ > 0;
}

static bool SDLCALL quit_without_windows(void *context) {
	log_run_call(context, "last");
	return true;
}

static void SDLCALL note_terminate(void *context) {
	log_run_call(context, "end");
}

static void SDLCALL note_open_file(const char *path, void *context) {
	log_run_call(context, path);
}

// 工具面板浮在其他窗口上面，切换到别的应用时隐藏，回来时恢复，与 NSPanel 相同。
static void test_utility_panel(void) {
	SDL_SetHint(SDL_HINT_MAC_BACKGROUND_APP, "1");
	const bool ready = SDL_InitSubSystem(SDL_INIT_VIDEO);
	Window *window = ready ? window_create("main", 200, 100, WINDOW_STYLE_BORDERLESS) : NULL;
	Window *panel = window ? window_create("panel", 200, 100, WINDOW_STYLE_TITLED | WINDOW_STYLE_UTILITY) : NULL;
	if (!panel) {
		printf("SKIP: %s，没有可用的窗口或显卡\n", __func__);
		window_close_all();
		if (ready) SDL_QuitSubSystem(SDL_INIT_VIDEO);
		return;
	}
	assert(SDL_GetWindowFlags(panel->handle) & SDL_WINDOW_ALWAYS_ON_TOP && !(SDL_GetWindowFlags(window->handle) & SDL_WINDOW_ALWAYS_ON_TOP));
	panel->released_when_closed = false;
	SDL_SetWindowOpacity(window->handle, 0); // 不在屏幕上闪一下
	SDL_SetWindowOpacity(panel->handle, 0);
	window_order_front(window);
	window_order_front(panel);
	assert(window_is_visible(window) && window_is_visible(panel));
	window_set_application_active(true);
	window_set_application_active(false);
	assert(window_is_visible(window) && !window_is_visible(panel));
	window_set_application_active(true);
	assert(window_is_visible(panel));
	// 没有激活时才要求显示的，等到回来。
	window_order_out(panel);
	window_set_application_active(false);
	window_order_front(panel);
	assert(!window_is_visible(panel));
	window_set_application_active(true);
	assert(window_is_visible(panel));
	// 暂时隐藏时关闭的，回来时不再出现。
	window_set_application_active(false);
	window_close(panel);
	window_set_application_active(true);
	assert(!window_is_visible(panel));
	window_order_front(panel);
	assert(window_is_visible(panel));
	window_close_all();
	window_take_closed();
	SDL_QuitSubSystem(SDL_INIT_VIDEO);
	SDL_ResetHint(SDL_HINT_MAC_BACKGROUND_APP);
	printf("PASS: %s\n", __func__);
}

static void test_application_run(void) {
	SDL_SetHint(SDL_HINT_MAC_BACKGROUND_APP, "1");
	RunCalls run_calls = {0};
	const ApplicationDelegate delegate = {
		.context = &run_calls,
		.did_finish_launching = launch_application, .should_terminate = refuse_first_quit, .should_terminate_after_last_window_closed = quit_without_windows,
		.will_terminate = note_terminate, .open_file = note_open_file
	};
	SDL_zero(window_calls);
	if (application_run(&delegate)) {
		printf("SKIP: %s，没有可用的窗口\n", __func__);
		return;
	}
	bool same = SDL_strcmp(run_calls.log, "launch /a.txt ask last ask end ") == 0 || SDL_strcmp(run_calls.log, "launch /a.txt ask ask end ") == 0; // 后者没有显卡
	if (!same) printf("%s\n", run_calls.log);
	assert(same && !window_get_first());
	printf("PASS: %s\n", __func__);
}
