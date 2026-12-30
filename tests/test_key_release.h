#pragma once
#include "test_command.h"

// 记录收到的事件，如 "id97" 表示 inner 按下 A，"ou97" 表示 outer 松开，"im" 后面为修饰键。
static char key_calls[64];
static const View *key_inner;
static bool key_handled; // inner 是否处理
static View *key_doomed; // 在回调中销毁

static bool record_key(const View *view, char kind, int value) {
	size_t length = SDL_strlen(key_calls);
	SDL_snprintf(key_calls + length, sizeof key_calls - length, "%c%c%d ", view == key_inner ? 'i' : 'o', kind, value);
	return view == key_inner ? key_handled : true;
}

static bool SDLCALL record_press_began(View *view, const KeyPress *press) {
	return record_key(view, 'd', (int)press->key);
}

static bool SDLCALL record_press_ended(View *view, const KeyPress *press) {
	assert(!press->repeats);
	bool handled = record_key(view, 'u', (int)press->key);
	View *doomed = key_doomed;
	key_doomed = NULL;
	view_destroy(doomed);
	return handled;
}

static bool SDLCALL record_modifiers(View *view, const KeyPress *press) {
	return record_key(view, 'm', press->modifiers);
}

static bool SDLCALL record_key_equivalent(View *view, const KeyPress *press) {
	(void)view;
	if (press->key == SDLK_A) return false;
	SDL_strlcat(key_calls, "e ", sizeof key_calls);
	return false;
}

static bool keys_are(const char *expected) {
	bool same = SDL_strcmp(key_calls, expected) == 0;
	if (!same) printf("收到 %s，应为 %s\n", key_calls, expected);
	*key_calls = '\0';
	return same;
}

static void send_key_event(View *root, SDL_Keycode key, SDL_Keymod mod, bool down, bool repeats) {
	SDL_Event event = {.key = {.type = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP, .key = key, .mod = mod, .down = down, .repeat = repeats}};
	view_handle_event(root, &event);
}

// 期望的结果由 NSApplication 的 sendEvent: 得到。只有按住 Command 时的松开不同，AppKit 不发送。
static void test_key_release(void) {
	static const ViewResponder responder = {
		.press_began = record_press_began, .press_ended = record_press_ended, .modifiers_changed = record_modifiers,
		.perform_key_equivalent = record_key_equivalent, .can_become_first_responder = can_focus
	};
	View root, outer, inner, other;
	View *views[] = {&root, &outer, &inner, &other};
	for (int i = 0; i < 4; i++) init_box(views[i], 300 - (float)i * 60, 300 - (float)i * 60);
	outer.responder = inner.responder = other.responder = &responder;
	inner.focus_rule = other.focus_rule = FOCUS_ALWAYS;
	key_inner = &inner;
	view_add_subview(&root, &outer);
	view_add_subview(&outer, &inner);
	view_add_subview(&root, &other);
	view_layout(&root);

	// 没有第一响应者时不发送。
	send_key_event(&root, SDLK_A, 0, false, false);
	send_key_event(&root, SDLK_LSHIFT, SDL_KMOD_LSHIFT, true, false);
	assert(keys_are(""));

	// 从第一响应者开始，由第一个处理的视图响应。
	view_become_first_responder(&inner);
	for (int i = 0; i < 2; i++) {
		key_handled = i;
		send_key_event(&root, SDLK_A, 0, true, false);
		assert(keys_are(i ? "id97 " : "id97 od97 "));
		send_key_event(&root, SDLK_A, 0, false, false);
		assert(keys_are(i ? "iu97 " : "iu97 ou97 "));
		send_key_event(&root, SDLK_A, SDL_KMOD_LGUI, false, false);
		assert(keys_are(i ? "iu97 " : "iu97 ou97 "));
	}

	// 修饰键不算按键，也不询问快捷键。松开之后的状态不包括它自己。
	const struct { SDL_Keycode key; SDL_Keymod mod; } modifiers[] = {
		{SDLK_LSHIFT, SDL_KMOD_LSHIFT}, {SDLK_RSHIFT, SDL_KMOD_RSHIFT}, {SDLK_LCTRL, SDL_KMOD_LCTRL}, {SDLK_RCTRL, SDL_KMOD_RCTRL},
		{SDLK_LALT, SDL_KMOD_LALT}, {SDLK_RALT, SDL_KMOD_RALT}, {SDLK_LGUI, SDL_KMOD_LGUI}, {SDLK_RGUI, SDL_KMOD_RGUI}, {SDLK_MODE, SDL_KMOD_MODE}
	};
	for (size_t i = 0; i < SDL_arraysize(modifiers); i++) {
		char expected[32];
		SDL_snprintf(expected, sizeof expected, "im%d im0 ", modifiers[i].mod);
		send_key_event(&root, modifiers[i].key, modifiers[i].mod, true, false);
		send_key_event(&root, modifiers[i].key, modifiers[i].mod, true, true); // Windows 按住不放时重复发送
		send_key_event(&root, modifiers[i].key, 0, false, false);
		assert(keys_are(expected));
	}
	key_handled = false;
	send_key_event(&root, SDLK_LSHIFT, SDL_KMOD_LSHIFT, true, false);
	assert(keys_are("im1 om1 "));
	key_handled = true;

	// 大写锁定每按一次只改变一次。Wayland 在松开时才知道新的状态。
	send_key_event(&root, SDLK_CAPSLOCK, SDL_KMOD_CAPS, true, false);
	send_key_event(&root, SDLK_CAPSLOCK, SDL_KMOD_CAPS, false, false);
	assert(keys_are("im8192 "));
	send_key_event(&root, SDLK_CAPSLOCK, 0, true, false);
	send_key_event(&root, SDLK_CAPSLOCK, 0, false, false);
	assert(keys_are("im0 "));
	send_key_event(&root, SDLK_CAPSLOCK, 0, true, false);
	send_key_event(&root, SDLK_CAPSLOCK, SDL_KMOD_CAPS, false, false);
	assert(keys_are("im0 im8192 "));

	// 按住时换了第一响应者，松开发送给新的。
	send_key_event(&root, SDLK_A, 0, true, false);
	view_become_first_responder(&other);
	send_key_event(&root, SDLK_A, 0, false, false);
	assert(keys_are("id97 ou97 "));

	// 自己画的菜单打开时都不发送，关闭之后恢复。
	view_become_first_responder(&inner);
	Menu *menu = menu_create();
	menu_add_item(menu, "a", NULL, 0);
	menu_pop_up(menu, &root, (SDL_FPoint){10, 10});
	send_key_event(&root, SDLK_A, 0, false, false);
	send_key_event(&root, SDLK_LSHIFT, SDL_KMOD_LSHIFT, true, false);
	assert(keys_are(""));
	menu_destroy(menu);
	send_key_event(&root, SDLK_A, 0, false, false);
	assert(keys_are("iu97 "));

	// 在回调中销毁自己，不再交给外层。
	key_handled = false;
	key_doomed = &inner;
	send_key_event(&root, SDLK_A, 0, false, false);
	assert(keys_are("iu97 ") && !outer.first_child);
	view_destroy(&root);
	printf("PASS: %s\n", __func__);
}
