#pragma once
#include "test_shortcut.h"

static void system_mouse(View *root, SDL_Window *window, Uint32 type, float x, float y) {
	SDL_Event event = {.type = type};
	if (type == SDL_EVENT_MOUSE_MOTION) {
		event.motion.windowID = SDL_GetWindowID(window);
		event.motion.x = x;
		event.motion.y = y;
	} else {
		event.button.windowID = SDL_GetWindowID(window);
		event.button.button = SDL_BUTTON_RIGHT;
		event.button.x = x;
		event.button.y = y;
	}
	view_handle_event(root, &event);
}

static void system_right_click(View *root, SDL_Window *window) {
	system_mouse(root, window, SDL_EVENT_MOUSE_BUTTON_DOWN, 50, 50);
	system_mouse(root, window, SDL_EVENT_MOUSE_BUTTON_UP, 50, 50);
}

#ifdef SDL_PLATFORM_WINDOWS
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

static bool win32_title_is(HMENU menu, int index, const wchar_t *expected) {
	wchar_t title[96] = L"";
	GetMenuStringW(menu, (UINT)index, title, SDL_arraysize(title), MF_BYPOSITION);
	return SDL_wcscmp(title, expected) == 0;
}

// 真正的 Win32 菜单栏：标题、快捷键、对勾，以及选择之后执行。
static void check_win32_menu_bar(View *root, SDL_Window *window) {
	HWND handle = (HWND)SDL_GetPointerProperty(SDL_GetWindowProperties(window), SDL_PROP_WINDOW_WIN32_HWND_POINTER, NULL);
	int width, height, new_width, new_height;
	SDL_GetWindowSize(window, &width, &height);
	Menu *menu = menu_create(), *file = menu_create();
	menu_add_item(menu, "File", NULL, 0)->submenu = file;
	add_shortcut(file, "New & Open", SDLK_N, 0);
	menu_add_separator(file);
	menu_add_item(file, "hidden", record_shortcut, 0)->hidden = true;
	menu_add_separator(file);
	menu_add_item(file, "Checked", record_shortcut, 0)->state = MENU_ITEM_ON;
	menu_add_item(file, "Disabled", record_shortcut, 0)->enabled = false;
	file->needs_update = count_menu_update;
	menu_set_main_menu(menu);

	HMENU bar = GetMenu(handle), sub = bar ? GetSubMenu(bar, 0) : NULL;
	assert(bar && sub && GetMenuItemCount(bar) == 1 && win32_title_is(bar, 0, L"File"));
	SDL_SyncWindow(window);
	SDL_GetWindowSize(window, &new_width, &new_height);
	assert(new_width == width && new_height == height); // 菜单栏不占用内容的大小
	menu_update_count = 0;
	SendMessageW(handle, WM_INITMENUPOPUP, (WPARAM)sub, 0);
	assert(menu_update_count == 1 && GetMenuItemCount(sub) == 4 && win32_title_is(sub, 0, L"New && Open\tCtrl+N"));
	assert(GetMenuState(sub, 1, MF_BYPOSITION) & MF_SEPARATOR);
	assert(GetMenuState(sub, 2, MF_BYPOSITION) & MF_CHECKED && GetMenuState(sub, 3, MF_BYPOSITION) & MF_GRAYED);

	choice_count = 0;
	SendMessageW(handle, WM_COMMAND, GetMenuItemID(sub, 0), 0);
	assert(choice_count == 0); // 回到主循环再执行
	for (SDL_Event event; SDL_PollEvent(&event);) view_handle_event(root, &event);
	assert(choice_count == 1 && shortcut_menu == file);
	menu_destroy(menu);
	assert(!GetMenu(handle));
}
#endif

// 有窗口时使用系统的菜单，Linux 自己画。测试中在显示之前就取消，不会真的打开。
static void test_system_menu(void) {
	SDL_SetHint(SDL_HINT_MAC_BACKGROUND_APP, "1");
	bool ready = SDL_InitSubSystem(SDL_INIT_VIDEO);
	SDL_Window *window = ready ? SDL_CreateWindow("menu", 300, 200, SDL_WINDOW_HIDDEN | SDL_WINDOW_RESIZABLE) : NULL;
	if (!window) {
		printf("SKIP: %s，没有可用的窗口\n", __func__);
		if (ready) SDL_QuitSubSystem(SDL_INIT_VIDEO);
		return;
	}
#if defined(SDL_PLATFORM_MACOS) || defined(SDL_PLATFORM_WINDOWS)
	const bool has_system = true;
#else
	const bool has_system = false;
#endif
	View root, child;
	view_init(&root);
	view_init(&child);
	view_add_subview(&root, &child);
	root.sizing_rule_horizontal = root.sizing_rule_vertical = SIZING_RULE_FIXED;
	root.width = 300;
	root.height = 200;
	view_layout(&root);
	Menu *menu = root.menu = menu_create();
	add_shortcut(menu, "item", SDLK_N, SDL_KMOD_SHIFT);
	menu->did_close = record_close;
	close_count = 0;

	char text[48];
	menu_write_shortcut(menu->first_item, text, sizeof text);
#ifdef SDL_PLATFORM_APPLE
	assert(SDL_strstr(text, "⌘") && SDL_strstr(text, "⇧") && SDL_strstr(text, "N"));
#else
	assert(SDL_strcmp(text, "Ctrl+Shift+N") == 0);
#endif

	assert(!view_get_window(&root)); // 收到第一个事件之后才知道
	system_mouse(&root, window, SDL_EVENT_MOUSE_MOTION, 40, 40);
	assert(view_get_window(&root) == window && view_get_window(&child) == window);
	system_right_click(&root, window);
	assert(menu->is_open && menu->view == &root && !get_menu_panel(&root, 0) == has_system);
	menu_cancel_tracking();
	assert(!menu->is_open && close_count == 1);
	SDL_PumpEvents();
	menu_pop_up(menu, &child, (SDL_FPoint){10, 10});
	assert(menu->is_open && menu->view == &child);
	menu_cancel_tracking();
	assert(!menu->is_open && close_count == 2);

	SDL_SetHint("ORIELUI_SYSTEM_MENU", "0"); // 总是自己画
	menu_pop_up(menu, &root, (SDL_FPoint){10, 10});
	assert(menu->is_open && get_menu_panel(&root, 0));
	menu_cancel_tracking();
	SDL_ResetHint("ORIELUI_SYSTEM_MENU");

	menu_pop_up(menu, &root, (SDL_FPoint){10, 10});
	root.menu = NULL;
	menu_destroy(menu); // 还没有显示就销毁
	for (SDL_Event event; SDL_PollEvent(&event);) view_handle_event(&root, &event);
#ifdef SDL_PLATFORM_WINDOWS
	check_win32_menu_bar(&root, window);
#endif
	view_destroy(&root);
	SDL_DestroyWindow(window);
	SDL_QuitSubSystem(SDL_INIT_VIDEO);
	SDL_ResetHint(SDL_HINT_MAC_BACKGROUND_APP);
	printf("PASS: %s\n", __func__);
}
