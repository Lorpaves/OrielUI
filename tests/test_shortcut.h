#pragma once
#include "Controls/MainMenu.h"
#include "test_menu.h"

#ifdef SDL_PLATFORM_APPLE
#define TEST_COMMAND SDL_KMOD_LGUI
#else
#define TEST_COMMAND SDL_KMOD_LCTRL
#endif

static const Menu *shortcut_menu;
static View *shortcut_view;
static int menu_update_count;

static void SDLCALL record_shortcut(MenuItem *item) {
	last_choice = menu_item_get_title(item);
	shortcut_menu = item->menu;
	shortcut_view = item->menu->view;
	choice_count++;
}

static void SDLCALL count_menu_update(Menu *menu) {
	(void)menu;
	menu_update_count++;
}

static MenuItem *add_shortcut(Menu *menu, char *title, SDL_Keycode key, SDL_Keymod extra) {
	MenuItem *item = menu_add_item(menu, title, record_shortcut, key);
	item->key_equivalent_modifiers |= extra;
	return item;
}

static bool send_shortcut(View *root, SDL_Keycode key, SDL_Scancode scancode, SDL_Keymod mod, bool repeats) {
	SDL_Event event = {.key = {.type = SDL_EVENT_KEY_DOWN, .key = key, .scancode = scancode, .mod = mod, .repeat = repeats, .down = true}};
	last_choice = NULL;
	return view_handle_event(root, &event);
}

static bool triggers(View *root, SDL_Keycode key, SDL_Scancode scancode, SDL_Keymod mod, const char *expected) {
	send_shortcut(root, key, scancode, mod, false);
	bool same = expected ? last_choice && SDL_strcmp(last_choice, expected) == 0 : !last_choice;
	if (!same) printf("执行了 %s，应为 %s\n", last_choice ? last_choice : "无", expected ? expected : "无");
	return same;
}

// 期望的结果由 NSMenu 的 performKeyEquivalent: 得到。
static void test_shortcut_matching(void) {
	View root;
	view_init(&root);
	const SDL_Keymod cmd = TEST_COMMAND, shift = SDL_KMOD_LSHIFT, alt = SDL_KMOD_RALT;
	const SDL_Scancode n = SDL_SCANCODE_N, equals = SDL_SCANCODE_EQUALS;

	// 没有主菜单时什么也不做。
	assert(triggers(&root, SDLK_N, n, cmd, NULL));
	Menu *menu = menu_create();
	menu_set_main_menu(menu);
	assert(menu_get_main_menu() == menu);
	add_shortcut(menu, "n", SDLK_N, 0);
	assert(triggers(&root, SDLK_N, n, cmd, "n") && triggers(&root, SDLK_N, n, cmd | SDL_KMOD_CAPS | SDL_KMOD_NUM, "n"));
	assert(triggers(&root, SDLK_N, n, 0, NULL) && triggers(&root, SDLK_N, n, cmd | shift, NULL) && triggers(&root, SDLK_N, n, cmd | alt, NULL));
	send_shortcut(&root, SDLK_N, n, cmd, true);
	assert(last_choice); // 按住不放时重复执行
	add_shortcut(menu, "shift n", SDLK_N, SDL_KMOD_SHIFT);
	add_shortcut(menu, "alt n", SDLK_N, SDL_KMOD_ALT);
	assert(triggers(&root, SDLK_N, n, cmd, "n") && triggers(&root, SDLK_N, n, cmd | shift, "shift n") && triggers(&root, SDLK_N, n, cmd | alt, "alt n"));
	menu_remove_all_items(menu);
	add_shortcut(menu, "N", 'N', 0);
	assert(triggers(&root, SDLK_N, n, cmd | shift, "N") && triggers(&root, SDLK_N, n, cmd, NULL));

	// 需要按住 Shift 才能输入的字符，以及小键盘。
	menu_remove_all_items(menu);
	add_shortcut(menu, "+", SDLK_PLUS, 0);
	add_shortcut(menu, "-", SDLK_MINUS, 0);
	add_shortcut(menu, "?", SDLK_QUESTION, 0);
	add_shortcut(menu, "1", SDLK_1, 0);
	add_shortcut(menu, "return", SDLK_RETURN, 0);
	assert(triggers(&root, SDLK_EQUALS, equals, cmd, NULL) && triggers(&root, SDLK_EQUALS, equals, cmd | shift, "+"));
	assert(triggers(&root, SDLK_KP_PLUS, SDL_SCANCODE_KP_PLUS, cmd, "+") && triggers(&root, SDLK_KP_MINUS, SDL_SCANCODE_KP_MINUS, cmd, "-"));
	assert(triggers(&root, SDLK_MINUS, SDL_SCANCODE_MINUS, cmd, "-") && triggers(&root, SDLK_MINUS, SDL_SCANCODE_MINUS, cmd | shift, NULL));
	assert(triggers(&root, SDLK_SLASH, SDL_SCANCODE_SLASH, cmd | shift, "?") && triggers(&root, SDLK_SLASH, SDL_SCANCODE_SLASH, cmd, NULL));
	assert(triggers(&root, SDLK_1, SDL_SCANCODE_1, cmd, "1") && triggers(&root, SDLK_KP_1, SDL_SCANCODE_KP_1, cmd, "1"));
	assert(triggers(&root, SDLK_RETURN, SDL_SCANCODE_RETURN, cmd, "return") && triggers(&root, SDLK_KP_ENTER, SDL_SCANCODE_KP_ENTER, cmd, NULL));
	add_shortcut(menu, "=", SDLK_EQUALS, 0);
	assert(triggers(&root, SDLK_EQUALS, equals, cmd, "=") && triggers(&root, SDLK_EQUALS, equals, cmd | shift, "+"));
	menu_remove_all_items(menu);
	add_shortcut(menu, "shift +", SDLK_PLUS, SDL_KMOD_SHIFT);
	assert(triggers(&root, SDLK_EQUALS, equals, cmd | shift, "shift +"));
	menu_remove_all_items(menu);
	add_shortcut(menu, "shift =", SDLK_EQUALS, SDL_KMOD_SHIFT);
	assert(triggers(&root, SDLK_EQUALS, equals, cmd | shift, "shift ="));

	// 中文输入法的标点。
	menu_remove_all_items(menu);
	add_shortcut(menu, ",", SDLK_COMMA, 0);
	add_shortcut(menu, "[", SDLK_LEFTBRACKET, 0);
	assert(triggers(&root, 0xff0c, SDL_SCANCODE_COMMA, cmd, ",") && triggers(&root, 0x3010, SDL_SCANCODE_LEFTBRACKET, cmd, "["));
	assert(triggers(&root, SDLK_COMMA, SDL_SCANCODE_COMMA, cmd, ",") && triggers(&root, 0x3002, SDL_SCANCODE_PERIOD, cmd, NULL));

	// 两项相同时执行第一个可用的。
	for (int i = 0; i < 6; i++) {
		static const char *const expected[] = {"first", "second", NULL, "second", NULL, "first"};
		menu_remove_all_items(menu);
		MenuItem *first = add_shortcut(menu, "first", SDLK_K, 0), *second = add_shortcut(menu, "second", SDLK_K, 0);
		first->enabled = i != 1 && i != 2;
		second->enabled = i != 2;
		first->hidden = i >= 3;
		second->hidden = i >= 4;
		first->allows_key_equivalent_when_hidden = i == 5;
		assert(triggers(&root, SDLK_K, SDL_SCANCODE_K, cmd, expected[i]));
	}

	// 子菜单，每次都先更新全部菜单。
	menu_remove_all_items(menu);
	Menu *child = menu_create(), *grandchild = menu_create();
	menu->needs_update = child->needs_update = grandchild->needs_update = count_menu_update;
	MenuItem *parent = menu_add_item(menu, "parent", NULL, 0);
	parent->submenu = child;
	menu_add_item(child, "parent", NULL, 0)->submenu = grandchild;
	add_shortcut(grandchild, "deep", SDLK_J, 0);
	add_shortcut(menu, "outer", SDLK_J, 0);
	menu_update_count = 0;
	assert(triggers(&root, SDLK_J, SDL_SCANCODE_J, cmd, "deep") && menu_update_count == 3 && shortcut_menu == grandchild && shortcut_view == &root);
	assert(triggers(&root, SDLK_U, SDL_SCANCODE_U, cmd, NULL) && menu_update_count == 6);
	parent->hidden = true;
	assert(triggers(&root, SDLK_J, SDL_SCANCODE_J, cmd, "deep"));
	parent->enabled = false;
	assert(triggers(&root, SDLK_J, SDL_SCANCODE_J, cmd, "outer") && menu_update_count == 12);

	menu_destroy(menu);
	assert(!menu_get_main_menu() && triggers(&root, SDLK_J, SDL_SCANCODE_J, cmd, NULL));
	view_destroy(&root);
	printf("PASS: %s\n", __func__);
}

static bool SDLCALL perform_local(View *view, const KeyPress *press) {
	return menu_perform_key_equivalent(view->menu, view, press);
}

// 按住 Command 时先于第一响应者，其他按键在它之后。
static void test_shortcut_order(void) {
	View root, panel;
	view_init(&root);
	root.sizing_rule_horizontal = root.sizing_rule_vertical = SIZING_RULE_FIXED;
	root.width = root.height = 300;
	view_init(&panel);
	TextField field;
	text_field_init(&field, "hello");
	view_add_subview(&root, &field.base);
	view_add_subview(&root, &panel);
	view_layout(&root);

	Menu *menu = menu_create();
	menu_set_main_menu(menu);
	add_shortcut(menu, "all", SDLK_A, 0);
	add_shortcut(menu, "delete", SDLK_BACKSPACE, 0)->key_equivalent_modifiers = SDL_KMOD_NONE;
	add_shortcut(menu, "f5", SDLK_F5, 0)->key_equivalent_modifiers = SDL_KMOD_NONE;
	add_shortcut(menu, "d", SDLK_D, 0)->key_equivalent_modifiers = SDL_KMOD_NONE;

	view_become_first_responder(&field.base);
	text_field_select(&field, field.length, field.length);
	assert(triggers(&root, SDLK_A, SDL_SCANCODE_A, TEST_COMMAND, "all") && field.anchor == field.caret && shortcut_view == &field.base);
	assert(triggers(&root, SDLK_BACKSPACE, SDL_SCANCODE_BACKSPACE, 0, NULL) && SDL_strcmp(field.text, "hell") == 0);
	assert(triggers(&root, SDLK_D, SDL_SCANCODE_D, 0, NULL) && triggers(&root, SDLK_F5, SDL_SCANCODE_F5, 0, "f5"));
	menu->first_item->enabled = false; // 关闭后交给输入框，全选
	assert(triggers(&root, SDLK_A, SDL_SCANCODE_A, TEST_COMMAND, NULL) && field.anchor != field.caret);
	menu->first_item->enabled = true;
	view_end_editing(&root);
	assert(triggers(&root, SDLK_BACKSPACE, SDL_SCANCODE_BACKSPACE, 0, "delete") && SDL_strcmp(field.text, "hell") == 0 && shortcut_view == &root);
	assert(triggers(&root, SDLK_D, SDL_SCANCODE_D, 0, "d"));

	// 视图自己的快捷键优先于主菜单，隐藏后无效。
	static const ViewResponder responder = {.perform_key_equivalent = perform_local};
	Menu *local = panel.menu = menu_create();
	add_shortcut(local, "local", SDLK_A, 0);
	assert(triggers(&root, SDLK_A, SDL_SCANCODE_A, TEST_COMMAND, "all"));
	panel.responder = &responder;
	assert(triggers(&root, SDLK_A, SDL_SCANCODE_A, TEST_COMMAND, "local") && shortcut_view == &panel);
	panel.hidden = true;
	assert(triggers(&root, SDLK_A, SDL_SCANCODE_A, TEST_COMMAND, "all"));

	// 右键菜单打开时，主菜单不响应。
	add_shortcut(local, "open", SDLK_O, 0);
	menu_pop_up(local, &root, (SDL_FPoint){10, 10});
	assert(local->is_open && triggers(&root, SDLK_F5, SDL_SCANCODE_F5, 0, NULL) && local->is_open);
	assert(triggers(&root, SDLK_O, SDL_SCANCODE_O, TEST_COMMAND, "open") && !local->is_open);
	menu_set_main_menu(NULL);
	assert(triggers(&root, SDLK_A, SDL_SCANCODE_A, TEST_COMMAND, NULL));
	menu_destroy(local);
	menu_destroy(menu);
	view_destroy(&root);
	printf("PASS: %s\n", __func__);
}

static const MenuItem *find_action(const Menu *menu, void (SDLCALL *action)(MenuItem *item)) {
	for (const MenuItem *item = menu->first_item; item; item = item->next) {
		if (item->action == action) return item;
	}
	return NULL;
}

static bool has_event(Uint32 type) {
	SDL_PumpEvents();
	bool found = SDL_HasEvent(type);
	SDL_FlushEvent(type);
	return found;
}

// 标准的应用菜单和“窗口”菜单。没有菜单栏时，只有自己放进主菜单才有效。
static void test_standard_menus(void) {
	View root;
	view_init(&root);
	assert(SDL_InitSubSystem(SDL_INIT_EVENTS));
	SDL_SetAppMetadata("Tester", NULL, NULL);
	Menu *menu = menu_create(), *file = menu_create(), *application = menu_create_application_menu(record_shortcut, record_shortcut), *windows = menu_create_windows_menu();
	assert(application->role == MENU_ROLE_APPLICATION && windows->role == MENU_ROLE_WINDOWS);
	const MenuItem *quit = find_action(application, application_terminate);
	assert(quit && quit == application->last_item && quit->key_equivalent == SDLK_Q && SDL_strstr(menu_item_get_title(quit), "Tester"));
	assert(application->first_item->action == record_shortcut && SDL_strstr(menu_item_get_title(application->first_item), "Tester"));
#ifdef SDL_PLATFORM_MACOS
	const MenuItem *others = find_action(application, application_hide_others);
	assert(find_action(application, application_hide)->key_equivalent == SDLK_H && others->key_equivalent_modifiers & SDL_KMOD_ALT);
	Menu *plain = menu_create_application_menu(NULL, NULL); // 默认使用系统的“关于”窗口，没有设置
	assert(plain->first_item->action == application_show_about_panel && !find_action(plain, record_shortcut));
	menu_destroy(plain);
#endif
	const MenuItem *close = find_action(windows, window_perform_close);
	assert(close && !close->enabled && !find_action(windows, window_toggle_full_screen)->enabled); // 没有窗口

	// 在窗口里弹出时没有“服务”，也不留下连着的分隔线。
	root.sizing_rule_horizontal = root.sizing_rule_vertical = SIZING_RULE_FIXED;
	root.width = root.height = 500;
	view_layout(&root);
	menu_pop_up(application, &root, (SDL_FPoint){10, 10});
	bool separated = true;
	int row_count = 0;
	for (const View *row = get_menu_scroll(&root, 0)->base.first_child; row; row = row->next_sibling, row_count++) {
		bool is_line = row->height < 20;
		assert(!(is_line && separated));
		separated = is_line;
	}
	assert(!separated && row_count >= 4);
	menu_cancel_tracking();

	menu_add_item(menu, "app", NULL, 0)->submenu = application;
	menu_add_item(menu, "file", NULL, 0)->submenu = file;
	menu_add_item(menu, "window", NULL, 0)->submenu = windows;
	menu_set_main_menu(menu);
	choice_count = 0;
	send_shortcut(&root, SDLK_COMMA, SDL_SCANCODE_COMMA, TEST_COMMAND, false);
	assert(choice_count == 1 && shortcut_menu == application);
	SDL_FlushEvent(SDL_EVENT_QUIT);
	send_shortcut(&root, SDLK_Q, SDL_SCANCODE_Q, TEST_COMMAND, false);
	assert(has_event(SDL_EVENT_QUIT));

	// 应用自己的菜单中已经有“关闭”时，“窗口”菜单中不再重复。
	assert(!close->hidden);
	menu_add_item(file, "close", window_perform_close, SDLK_W);
	windows->needs_update(windows);
	assert(close->hidden);
	menu_perform_action(file->first_item, &root); // 没有窗口时什么也不做
	assert(!has_event(SDL_EVENT_WINDOW_CLOSE_REQUESTED) && !has_event(SDL_EVENT_QUIT));
	file->first_item->enabled = false;
	menu_perform_action(file->first_item, &root);
	menu_destroy(menu);
	assert(!menu_get_main_menu());
	SDL_QuitSubSystem(SDL_INIT_EVENTS);
	view_destroy(&root);
	printf("PASS: %s\n", __func__);
}
