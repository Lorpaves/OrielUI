#pragma once
#include "test_mouse.h"

// 记录收到的方法，名称取背景色，如 "a.in" 表示 a 进入窗口。
static char state_log[256];

static void log_state(const View *view, const char *event) {
	char text[24];
	SDL_snprintf(text, sizeof text, "%c.%s ", view->background.color.r, event);
	SDL_strlcat(state_log, text, sizeof state_log);
}

static void SDLCALL log_moved_to_window(View *view) { log_state(view, view_get_window(view) ? "in" : "out"); }
static void SDLCALL log_did_hide(View *view) { log_state(view, "hide"); }
static void SDLCALL log_did_unhide(View *view) { log_state(view, "unhide"); }
static void SDLCALL log_appearance(View *view) { log_state(view, view_is_dark(view) ? "dark" : "light"); }
static void SDLCALL log_become_key(View *view) { log_state(view, "key"); }
static void SDLCALL log_resign_key(View *view) { log_state(view, "nokey"); }

static const ViewClass state_class = {
	.did_move_to_window = log_moved_to_window, .did_hide = log_did_hide, .did_unhide = log_did_unhide, .did_change_effective_appearance = log_appearance
};
static const ViewClass key_class = {.did_move_to_window = log_moved_to_window, .window_did_become_key = log_become_key, .window_did_resign_key = log_resign_key};

static void init_state_box(View *view, char name) {
	init_box(view, 50, 50);
	view->background = background_color((SDL_Color){(Uint8)name, 0, 0, 255});
	view->view_class = &state_class;
}

static bool states_are(View *root, const char *expected) {
	Uint64 next;
	view_update(root, 1, &next);
	bool same = SDL_strcmp(state_log, expected) == 0;
	if (!same) printf("状态 %s，应为 %s\n", state_log, expected);
	*state_log = '\0';
	return same && !view_needs_state_update(root);
}

static View *state_victim;
static void SDLCALL destroy_victim(View *view) {
	log_state(view, "destroy");
	view_destroy(state_victim);
}

static void SDLCALL add_on_move(View *view) {
	log_moved_to_window(view);
	if (!view_get_window(view)) return;
	View *child = view_create();
	child->background = background_color((SDL_Color){'n', 0, 0, 255});
	child->view_class = &state_class;
	view_add_subview(view, child);
	view_release(child);
}

// 期望的顺序由 NSView 的 viewDidMoveToWindow、viewDidHide 等方法得到。root 的外观相当于窗口的。
static void test_view_state(void) {
	bool started = start_dummy_video();
	SDL_Window *window = SDL_CreateWindow("state", 200, 200, SDL_WINDOW_HIDDEN);
	assert(window);
	View root, a, b, c, d, e, f;
	init_box(&root, 200, 200);
	root.appearance = APPEARANCE_LIGHT;
	View *views[] = {&a, &b, &c, &d, &e, &f};
	for (int i = 0; i < 6; i++) init_state_box(views[i], (char)('a' + i));
	view_add_subview(&a, &b);
	view_add_subview(&b, &c);
	view_handle_event(&root, &(SDL_Event){.window = {.type = SDL_EVENT_WINDOW_SHOWN, .windowID = SDL_GetWindowID(window)}});
	assert(view_get_window(&root) == window && states_are(&root, ""));

	view_add_subview(&root, &a);
	assert(states_are(&root, "a.light b.light c.light c.in b.in a.in "));
	a.hidden = true;
	assert(states_are(&root, "a.hide b.hide c.hide "));
	b.hidden = true;
	assert(states_are(&root, ""));
	a.hidden = false;
	assert(states_are(&root, "a.unhide "));
	b.hidden = false;
	assert(states_are(&root, "b.unhide c.unhide "));
	root.appearance = APPEARANCE_DARK;
	assert(states_are(&root, "a.dark b.dark c.dark "));
	b.appearance = APPEARANCE_DARK;
	assert(states_are(&root, ""));
	b.appearance = APPEARANCE_LIGHT;
	assert(states_are(&root, "b.light c.light "));
	root.appearance = APPEARANCE_LIGHT;
	assert(states_are(&root, "a.light "));
	view_add_subview(&root, &d);
	assert(states_are(&root, "d.light d.in "));
	view_add_subview(&d, &b); // 在同一个窗口中换了父视图
	assert(states_are(&root, "c.in b.in "));
	d.hidden = true;
	assert(states_are(&root, "d.hide b.hide c.hide "));
	view_add_subview(&d, &e);
	assert(states_are(&root, "e.hide e.light e.in "));
	view_remove_from_superview(&e);
	assert(states_are(&root, "e.unhide e.out "));
	f.hidden = true;
	view_add_subview(&root, &f);
	assert(states_are(&root, "f.hide f.light f.in "));
	root.appearance = APPEARANCE_DARK;
	assert(states_are(&root, "a.dark d.dark f.dark "));
	view_remove_from_superview(&d);
	assert(states_are(&root, "c.out b.out d.out "));

	// 又恢复原状的不调用。还没有告诉它们就销毁时立即调用，之后不再调用。
	a.hidden = true;
	a.hidden = false;
	assert(states_are(&root, ""));
	view_add_subview(&root, &d);
	assert(states_are(&root, "c.in b.in d.in ")); // 外观和隐藏与离开时相同
	view_remove_from_superview(&b);
	view_destroy(&d);
	assert(SDL_strcmp(state_log, "d.out ") == 0);
	*state_log = '\0';
	view_destroy(&b);
	assert(SDL_strcmp(state_log, "b.unhide c.unhide c.out b.out ") == 0); // d 是隐藏的
	*state_log = '\0';
	assert(states_are(&root, ""));

	// 窗口激活。添加到已经激活的窗口中时也调用。
	view_destroy(&e);
	init_state_box(&e, 'e');
	a.view_class = e.view_class = &key_class;
	SDL_ShowWindow(window);
	bool focused = SDL_GetWindowFlags(window) & SDL_WINDOW_INPUT_FOCUS; // 其他驱动的窗口不一定能激活
	if (focused) {
		assert(states_are(&root, "a.key "));
		view_add_subview(&root, &e);
		assert(states_are(&root, "e.in e.key "));
		view_remove_from_superview(&e);
		assert(states_are(&root, "e.nokey e.out "));
		SDL_HideWindow(window);
		assert(states_are(&root, "a.nokey "));
	}
	states_are(&root, "");
	*state_log = '\0';

	// 回调中增删视图，包括销毁自己和最外层的视图。
	static ViewClass adding, destroying;
	adding = destroying = state_class;
	adding.did_move_to_window = add_on_move;
	destroying.did_hide = destroy_victim;
	view_destroy(&e);
	init_state_box(&e, 'e');
	e.view_class = &adding;
	root.appearance = APPEARANCE_LIGHT;
	view_add_subview(&root, &e);
	a.view_class = &state_class;
	*state_log = '\0';
	assert(states_are(&root, "a.light f.light e.light e.in n.light n.in "));
	f.hidden = false;
	assert(states_are(&root, "f.unhide "));
	f.view_class = &destroying;
	state_victim = &f;
	f.hidden = true;
	assert(states_are(&root, "f.destroy f.out ") && root.last_child == &e);
	init_state_box(&f, 'f');
	f.view_class = &destroying;
	view_add_subview(&root, &f);
	assert(states_are(&root, "f.light f.in "));
	state_victim = &root;
	f.hidden = true;
	Uint64 next;
	view_update(&root, 2, &next);
	assert(!root.first_child && !view_get_window(&root));
	*state_log = '\0';
	SDL_DestroyWindow(window);
	if (started) SDL_QuitSubSystem(SDL_INIT_VIDEO);
	printf("PASS: %s\n", __func__);
}
