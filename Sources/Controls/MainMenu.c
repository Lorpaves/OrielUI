#include "MainMenu.h"
#include "MenuSource.h"
#include "Foundation/utils.h"

static Menu *main_menu;
// 没有提供时自动补上的菜单，没有菜单栏时都为 NULL。
static Menu *standard_application, *standard_windows;

// MARK: ---标准动作---
static SDL_Window *get_window(void) {
	SDL_Window *window = SDL_GetKeyboardFocus();
	if (window) return window;
	SDL_Window **windows = SDL_GetWindows(NULL); // 没有激活时使用第一个看得见的
	for (int i = 0; windows && windows[i] && !window; i++) {
		if (!(SDL_GetWindowFlags(windows[i]) & SDL_WINDOW_HIDDEN)) window = windows[i];
	}
	SDL_free(windows);
	return window;
}

void SDLCALL application_terminate(MenuItem *item) {
	(void)item;
	SDL_PushEvent(&(SDL_Event){.quit = {.type = SDL_EVENT_QUIT, .timestamp = SDL_GetTicksNS()}});
}

void SDLCALL application_hide(MenuItem *item) {
	(void)item;
	system_application_perform(SYSTEM_APPLICATION_HIDE);
}

void SDLCALL application_hide_others(MenuItem *item) {
	(void)item;
	system_application_perform(SYSTEM_APPLICATION_HIDE_OTHERS);
}

void SDLCALL application_unhide_all(MenuItem *item) {
	(void)item;
	system_application_perform(SYSTEM_APPLICATION_UNHIDE_ALL);
}

void SDLCALL application_show_about_panel(MenuItem *item) {
	(void)item;
	system_application_perform(SYSTEM_APPLICATION_SHOW_ABOUT_PANEL);
}

void SDLCALL application_arrange_in_front(MenuItem *item) {
	(void)item;
	system_application_perform(SYSTEM_APPLICATION_ARRANGE_IN_FRONT);
}

void SDLCALL window_perform_close(MenuItem *item) {
	SDL_Window *window = get_window();
	if (!window) return;
	SDL_PushEvent(&(SDL_Event){.window = {.type = SDL_EVENT_WINDOW_CLOSE_REQUESTED, .timestamp = SDL_GetTicksNS(), .windowID = SDL_GetWindowID(window)}});
	// 与 SDL 相同，关闭最后一个窗口时退出。
	int count = 0;
	SDL_free(SDL_GetWindows(&count));
	if (count <= 1 && SDL_GetHintBoolean(SDL_HINT_QUIT_ON_LAST_WINDOW_CLOSE, true)) application_terminate(item);
}

void SDLCALL window_perform_miniaturize(MenuItem *item) {
	(void)item;
	SDL_MinimizeWindow(get_window());
}

void SDLCALL window_perform_zoom(MenuItem *item) {
	(void)item;
	SDL_Window *window = get_window();
	if (!window) return;
	if (SDL_GetWindowFlags(window) & SDL_WINDOW_MAXIMIZED) SDL_RestoreWindow(window);
	else SDL_MaximizeWindow(window);
}

void SDLCALL window_toggle_full_screen(MenuItem *item) {
	(void)item;
	SDL_Window *window = get_window();
	if (window) SDL_SetWindowFullscreen(window, !(SDL_GetWindowFlags(window) & SDL_WINDOW_FULLSCREEN));
}

// MARK: ---标准菜单---
// 文字与系统的应用一致，中文和英文。
static char *translate(char *english, char *chinese) {
	return prefers_chinese() ? chinese : english;
}

#ifdef SDL_PLATFORM_APPLE
static void add_command(Menu *menu, char *title, void (SDLCALL *action)(MenuItem *item), SDL_Keycode key, SDL_Keymod extra) {
	MenuItem *item = menu_add_item(menu, title, action, key);
	if (item) item->key_equivalent_modifiers |= extra;
}
#endif

static void write_title(char *out, size_t size, char *english, char *chinese, const char *name) {
	bool uses_chinese = prefers_chinese();
	SDL_snprintf(out, size, uses_chinese || !*name ? "%s%s" : "%s %s", uses_chinese ? chinese : english, name);
}

Menu *menu_create_application_menu(void (SDLCALL *show_about)(MenuItem *item), void (SDLCALL *show_settings)(MenuItem *item)) {
	static char titles[3][128]; // 应用的名称在运行中不变，可以共用
	char name[96] = "";
	const char *chosen = SDL_GetStringProperty(SDL_GetGlobalProperties(), SDL_PROP_APP_METADATA_NAME_STRING, NULL);
	if (chosen) SDL_strlcpy(name, chosen, sizeof name);
	else if (!system_application_get_name(name, sizeof name)) *name = '\0';
	write_title(titles[0], sizeof titles[0], "About", "关于", name);
	write_title(titles[1], sizeof titles[1], "Hide", "隐藏", name);
	write_title(titles[2], sizeof titles[2], "Quit", "退出", name);

	Menu *menu = menu_create();
	if (!menu) return NULL;
	menu->role = MENU_ROLE_APPLICATION;
#ifdef SDL_PLATFORM_MACOS
	if (!show_about) show_about = application_show_about_panel;
#endif
	if (show_about) menu_add_item(menu, titles[0], show_about, 0);
	if (show_about) menu_add_separator(menu);
	if (show_settings) menu_add_item(menu, translate("Settings…", "设置…"), show_settings, SDLK_COMMA);
	if (show_settings) menu_add_separator(menu);
#ifdef SDL_PLATFORM_MACOS
	Menu *services = menu_create();
	MenuItem *item = services ? menu_add_item(menu, translate("Services", "服务"), NULL, 0) : NULL;
	if (item) {
		services->role = MENU_ROLE_SERVICES;
		item->submenu = services;
		menu_add_separator(menu);
	} else {
		menu_destroy(services);
	}
	add_command(menu, titles[1], application_hide, SDLK_H, 0);
	add_command(menu, translate("Hide Others", "隐藏其他"), application_hide_others, SDLK_H, SDL_KMOD_ALT);
	menu_add_item(menu, translate("Show All", "全部显示"), application_unhide_all, 0);
	menu_add_separator(menu);
#endif
	menu_add_item(menu, titles[2], application_terminate, SDLK_Q);
	return menu;
}

Menu *menu_create_edit_menu(void) {
	Menu *menu = menu_create();
	if (!menu) return NULL;
	menu_add_command(menu, translate("Undo", "撤销"), COMMAND_UNDO, SDLK_Z);
#ifdef SDL_PLATFORM_WINDOWS
	menu_add_command(menu, translate("Redo", "重做"), COMMAND_REDO, SDLK_Y);
#else
	menu_add_command(menu, translate("Redo", "重做"), COMMAND_REDO, 'Z');
#endif
	menu_add_separator(menu);
	menu_add_command(menu, translate("Cut", "剪切"), COMMAND_CUT, SDLK_X);
	menu_add_command(menu, translate("Copy", "拷贝"), COMMAND_COPY, SDLK_C);
	menu_add_command(menu, translate("Paste", "粘贴"), COMMAND_PASTE, SDLK_V);
	MenuItem *plain = menu_add_command(menu, translate("Paste and Match Style", "粘贴并匹配样式"), COMMAND_PASTE_AND_MATCH_STYLE, 'V');
#ifdef SDL_PLATFORM_APPLE
	if (plain) plain->key_equivalent_modifiers |= SDL_KMOD_ALT;
#else
	(void)plain;
#endif
	menu_add_command(menu, translate("Delete", "删除"), COMMAND_DELETE, 0);
	menu_add_command(menu, translate("Select All", "全选"), COMMAND_SELECT_ALL, SDLK_A);
	return menu;
}

// menu 中是否已经有这个动作，不包括 excluded。
static bool has_action(const Menu *menu, const Menu *excluded, void (SDLCALL *action)(MenuItem *item)) {
	for (const MenuItem *item = menu && menu != excluded ? menu->first_item : NULL; item; item = item->next) {
		if (item->submenu ? has_action(item->submenu, excluded, action) : item->action == action) return true;
	}
	return false;
}

static void SDLCALL update_windows_menu(Menu *menu) {
	SDL_Window *window = get_window();
	SDL_WindowFlags flags = window ? SDL_GetWindowFlags(window) : 0;
	bool resizable = flags & SDL_WINDOW_RESIZABLE, full = flags & SDL_WINDOW_FULLSCREEN;
	for (MenuItem *item = menu->first_item; item; item = item->next) {
		if (item->action == window_perform_close || item->action == window_toggle_full_screen) item->hidden = has_action(main_menu, menu, item->action);
		if (item->action == window_perform_close || item->action == application_arrange_in_front) item->enabled = window;
		if (item->action == window_perform_miniaturize) item->enabled = window && !full && !(flags & SDL_WINDOW_UTILITY); // 工具面板不能最小化
		if (item->action == window_perform_zoom) item->enabled = window && resizable && !full;
		if (item->action != window_toggle_full_screen) continue;
		item->enabled = window && (resizable || full);
		menu_item_set_title(item, full ? translate("Exit Full Screen", "退出全屏幕") : translate("Enter Full Screen", "进入全屏幕"));
	}
}

Menu *menu_create_windows_menu(void) {
	Menu *menu = menu_create();
	if (!menu) return NULL;
	menu->role = MENU_ROLE_WINDOWS;
	menu->needs_update = update_windows_menu;
	menu_add_item(menu, translate("Close", "关闭"), window_perform_close, SDLK_W);
#ifdef SDL_PLATFORM_MACOS
	menu_add_item(menu, translate("Minimize", "最小化"), window_perform_miniaturize, SDLK_M);
	menu_add_item(menu, translate("Zoom", "缩放"), window_perform_zoom, 0);
	add_command(menu, NULL, window_toggle_full_screen, SDLK_F, SDL_KMOD_CTRL);
	menu_add_separator(menu);
	menu_add_item(menu, translate("Bring All to Front", "前置全部窗口"), application_arrange_in_front, 0);
#else
	menu_add_item(menu, translate("Minimize", "最小化"), window_perform_miniaturize, 0);
	menu_add_item(menu, translate("Zoom", "缩放"), window_perform_zoom, 0);
	MenuItem *item = menu_add_item(menu, NULL, window_toggle_full_screen, SDLK_F11);
	if (item) item->key_equivalent_modifiers = SDL_KMOD_NONE;
#endif
	update_windows_menu(menu);
	return menu;
}

// MARK: ---菜单栏---
static bool contains(const void *target) {
	return menu_source_contains(standard_application, target) || menu_source_contains(main_menu, target) || menu_source_contains(standard_windows, target);
}

static bool fill_submenu(SystemMenuItem *out, const Menu *menu, const char *title) {
	*out = (SystemMenuItem){.title = title, .enabled = true, .submenu = menu, .role = menu->role};
	return true;
}

// 依次为应用菜单、应用自己的菜单、“窗口”，“帮助”始终在最后。
static bool get_top_item(int index, SystemMenuItem *out) {
	if (!main_menu) return false;
	if (standard_application && index-- == 0) return fill_submenu(out, standard_application, "");
	bool placed = !standard_windows;
	char *title = translate("Window", "窗口");
	for (const MenuItem *item = main_menu->first_item; item; item = item->next) {
		if (!item->submenu) continue;
		if (!placed && item->submenu->role == MENU_ROLE_HELP) {
			placed = true;
			if (index-- == 0) return fill_submenu(out, standard_windows, title);
		}
		if (index-- > 0) continue;
		menu_source_fill_item(out, item);
		return true;
	}
	return !placed && index == 0 && fill_submenu(out, standard_windows, title);
}

// 顺序与菜单栏中相同。
static bool SDLCALL perform_key_equivalent(View *view, const KeyPress *press) {
	return menu_perform_key_equivalent(standard_application, view, press) || menu_perform_key_equivalent(main_menu, view, press) ||
		menu_perform_key_equivalent(standard_windows, view, press);
}

#ifdef SDL_PLATFORM_MACOS
static bool has_role(const Menu *menu, MenuRole role) {
	for (const MenuItem *item = menu->first_item; item; item = item->next) {
		if (item->submenu && item->submenu->role == role) return true;
	}
	return false;
}
#endif

void menu_set_main_menu(Menu *menu) {
	static const MainMenuSource source = {
		.get_menu = menu_get_main_menu, .get_item = get_top_item, .contains = contains, .perform_key_equivalent = perform_key_equivalent
	};
	Menu *old[] = {standard_application, standard_windows};
	main_menu = menu;
	standard_application = standard_windows = NULL;
#ifdef SDL_PLATFORM_MACOS
	if (menu && !has_role(menu, MENU_ROLE_APPLICATION)) standard_application = menu_create_application_menu(NULL, NULL);
	if (menu && !has_role(menu, MENU_ROLE_WINDOWS)) standard_windows = menu_create_windows_menu();
#endif
	if (!menu_source_show_main(&source, menu)) { // 没有菜单栏时，只有自己的快捷键
		menu_destroy(standard_application);
		menu_destroy(standard_windows);
		standard_application = standard_windows = NULL;
	}
	for (int i = 0; i < 2; i++) menu_destroy(old[i]);
}

Menu *menu_get_main_menu(void) {
	return main_menu;
}
