#include "SystemMenu.h"
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

// 菜单的句柄中保存 SystemMenuSource 使用的指针，每一项保存 SystemMenuItem 的 item。
enum { FIRST_COMMAND = 0x1000, LAST_COMMAND = 0xefff, TICK_TIMER = 0x4356, TICK_INTERVAL = 16 };
static const wchar_t original_property[] = L"OrielUIMenuOriginalProc";

static const SystemMenuSource *source;
static bool shows_bar;
static UINT open_message;
static struct { HWND window; const void *menu; POINT point; HMENU shown; Uint32 serial; } popup; // menu 没有时为 NULL

// MARK: ---内容---
static HMENU create_menu(const void *owner) {
	HMENU menu = CreatePopupMenu();
	MENUINFO info = {.cbSize = sizeof info, .fMask = MIM_MENUDATA, .dwMenuData = (ULONG_PTR)owner};
	if (menu) SetMenuInfo(menu, &info);
	return menu;
}

static const void *get_owner(HMENU menu) {
	MENUINFO info = {.cbSize = sizeof info, .fMask = MIM_MENUDATA};
	return GetMenuInfo(menu, &info) ? (const void *)info.dwMenuData : NULL;
}

// 标题和快捷键用制表符隔开。& 会让下一个字母带下划线，写两个才显示它自己。用 SDL_free 释放。
static wchar_t *create_title(const SystemMenuItem *item) {
	const char *title = item->title ? item->title : "";
	size_t size = SDL_strlen(title) * 2 + SDL_strlen(item->shortcut) + 2, length = 0;
	char *text = SDL_malloc(size);
	if (!text) return NULL;
	for (; *title; title++) {
		text[length++] = *title;
		if (*title == '&') text[length++] = '&';
	}
	text[length] = '\0';
	if (*item->shortcut) {
		SDL_strlcat(text, "\t", size);
		SDL_strlcat(text, item->shortcut, size);
	}
	int count = MultiByteToWideChar(CP_UTF8, 0, text, -1, NULL, 0);
	wchar_t *wide = count > 0 ? SDL_malloc((size_t)count * sizeof *wide) : NULL;
	if (wide) MultiByteToWideChar(CP_UTF8, 0, text, -1, wide, count);
	SDL_free(text);
	return wide;
}

static void add_item(HMENU menu, const SystemMenuItem *item) {
	static UINT next_command = FIRST_COMMAND;
	MENUITEMINFOW info = {.cbSize = sizeof info, .fMask = MIIM_FTYPE | MIIM_STATE | MIIM_ID | MIIM_DATA | MIIM_STRING, .fType = MFT_STRING};
	info.wID = next_command;
	next_command = next_command == LAST_COMMAND ? FIRST_COMMAND : next_command + 1;
	info.dwItemData = (ULONG_PTR)item->item;
	info.fState = (item->enabled ? MFS_ENABLED : MFS_DISABLED) | (item->state ? MFS_CHECKED : MFS_UNCHECKED);
	if (item->state < 0) info.fType |= MFT_RADIOCHECK; // 没有横线，用圆点表示只有一部分打开
	if (item->submenu) {
		info.fMask |= MIIM_SUBMENU;
		info.hSubMenu = create_menu(item->submenu); // 打开时再填写内容
	}
	info.dwTypeData = create_title(item);
	if (info.dwTypeData && !InsertMenuItemW(menu, (UINT)GetMenuItemCount(menu), TRUE, &info) && info.hSubMenu) DestroyMenu(info.hSubMenu);
	SDL_free(info.dwTypeData);
}

static void reload(HMENU menu, const void *owner) {
	while (GetMenuItemCount(menu) > 0) DeleteMenu(menu, 0, MF_BYPOSITION);
	SystemMenuItem item;
	bool separated = false; // 开头、末尾和连着的分隔线不显示
	for (int i = 0; source->get_item(owner, i, &item); i++) {
		if (item.hidden) continue;
		if (item.is_separator) {
			separated = GetMenuItemCount(menu) > 0;
			continue;
		}
		if (separated) AppendMenuW(menu, MF_SEPARATOR, 0, NULL);
		separated = false;
		add_item(menu, &item);
	}
}

// 按编号查找，包括子菜单里的。
static void choose(HMENU menu, UINT command) {
	MENUITEMINFOW info = {.cbSize = sizeof info, .fMask = MIIM_DATA};
	if (GetMenuItemInfoW(menu, command, FALSE, &info) && info.dwItemData) source->choose((const void *)info.dwItemData);
}

// MARK: ---窗口---
static void CALLBACK tick(HWND window, UINT message, UINT_PTR timer, DWORD time) {
	(void)window;
	(void)message;
	(void)timer;
	(void)time;
	source->tick();
}

// 直到菜单关闭才返回。
static void open_popup(HWND window) {
	const void *owner = popup.menu;
	Uint32 serial = popup.serial;
	if (!owner || popup.window != window || popup.shown) return; // 已经取消
	HMENU menu = create_menu(owner);
	if (menu) {
		popup.shown = menu;
		reload(menu, owner); // 没有内容时不会显示，也就收不到 WM_INITMENUPOPUP
		POINT point = popup.point;
		ClientToScreen(window, &point);
		SetForegroundWindow(window); // 否则点击其他窗口时不会关闭
		UINT command = (UINT)TrackPopupMenuEx(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON | TPM_LEFTALIGN | TPM_TOPALIGN, point.x, point.y, window, NULL);
		PostMessageW(window, WM_NULL, 0, 0);
		if (command && popup.serial == serial) choose(menu, command);
		DestroyMenu(menu);
	}
	if (popup.serial != serial) return;
	popup.menu = NULL;
	popup.shown = NULL;
	source->close();
}

static LRESULT CALLBACK handle_message(HWND window, UINT message, WPARAM wparam, LPARAM lparam) {
	WNDPROC original = (WNDPROC)(void *)GetPropW(window, original_property);
	if (!original) return DefWindowProcW(window, message, wparam, lparam);
	if (message == open_message) {
		open_popup(window);
		return 0;
	}
	switch (message) {
		case WM_INITMENUPOPUP: { // 与 menuNeedsUpdate: 相同，打开每一级之前
			const void *owner = HIWORD(lparam) ? NULL : get_owner((HMENU)wparam); // 高位表示窗口左上角的系统菜单
			if (!owner) break;
			source->update(owner);
			reload((HMENU)wparam, owner);
			return 0;
		}
		case WM_ENTERMENULOOP:
			if (!wparam && shows_bar) source->begin_tracking();
			SetTimer(window, TICK_TIMER, TICK_INTERVAL, tick);
			break;
		case WM_EXITMENULOOP:
			KillTimer(window, TICK_TIMER);
			SDL_ResetKeyboard(); // 松开按键的消息已经被菜单取走，否则 SDL 一直认为还按着
			break;
		case WM_COMMAND: // 在菜单栏中选择
			if (lparam || HIWORD(wparam) || !shows_bar || !GetMenu(window)) break;
			choose(GetMenu(window), LOWORD(wparam));
			return 0;
		case WM_NCDESTROY:
			SetWindowLongPtrW(window, GWLP_WNDPROC, (LONG_PTR)original);
			RemovePropW(window, original_property);
			break;
		default: break;
	}
	return CallWindowProcW(original, window, message, wparam, lparam);
}

// 菜单的消息发送给窗口，在 SDL 之前处理。
static HWND attach(SDL_Window *window) {
	HWND handle = window ? (HWND)SDL_GetPointerProperty(SDL_GetWindowProperties(window), SDL_PROP_WINDOW_WIN32_HWND_POINTER, NULL) : NULL;
	if (!handle || GetPropW(handle, original_property)) return handle;
	if (!open_message) open_message = RegisterWindowMessageW(L"OrielUIOpenMenu");
	LONG_PTR original = GetWindowLongPtrW(handle, GWLP_WNDPROC);
	if (!open_message || !original || !SetPropW(handle, original_property, (HANDLE)original)) return NULL;
	SetWindowLongPtrW(handle, GWLP_WNDPROC, (LONG_PTR)handle_message);
	return handle;
}

// MARK: ---Public---
static bool show_in_window(SDL_Window *window, bool shown) {
	HWND handle = shown || shows_bar ? attach(window) : NULL;
	HMENU menu = handle && shown ? CreateMenu() : NULL;
	if (!handle || (shown && !menu)) return false;
	if (menu) reload(menu, NULL);
	HMENU old = GetMenu(handle);
	int width, height;
	SDL_GetWindowSize(window, &width, &height);
	SetMenu(handle, menu);
	if (old) DestroyMenu(old);
	// 菜单栏占用窗口里面的位置，把窗口变高，内容仍为原来的大小。
	if (!old != !menu && !(SDL_GetWindowFlags(window) & (SDL_WINDOW_MAXIMIZED | SDL_WINDOW_FULLSCREEN))) SDL_SetWindowSize(window, width, height);
	return true;
}

bool system_menu_show(const SystemMenuSource *new_source) {
	if (new_source) source = new_source;
	if (new_source) SDL_SetHint(SDL_HINT_WINDOWS_ENABLE_MENU_MNEMONICS, "1"); // 按 Alt 打开菜单栏
	bool shown = false;
	SDL_Window **windows = SDL_GetWindows(NULL);
	for (int i = 0; windows && windows[i]; i++) shown |= show_in_window(windows[i], new_source);
	SDL_free(windows);
	shows_bar = new_source && shown;
	return shows_bar;
}

bool system_menu_can_position_item(void) {
	return false;
}

// 系统没有提供深色的菜单，也不能设置宽度。
bool system_menu_pop_up(const SystemMenuSource *new_source, SDL_Window *window, const void *menu, const SystemMenuPlacement *placement) {
	HWND handle = attach(window);
	if (!handle) return false;
	system_menu_cancel();
	source = new_source;
	popup.window = handle;
	popup.menu = menu;
	popup.point = (POINT){SDL_lroundf(placement->point.x), SDL_lroundf(placement->point.y)};
	// 现在正在处理事件，回到 SDL_PumpEvents 中再打开。
	if (PostMessageW(handle, open_message, 0, 0)) return true;
	popup.menu = NULL;
	return false;
}

void system_menu_cancel(void) {
	if (!popup.menu) return;
	if (popup.shown) EndMenu();
	popup.menu = NULL;
	popup.shown = NULL;
	popup.serial++;
}

// 以下只有 macOS 有。
void system_application_perform(SystemApplicationAction action) {
	(void)action;
}

bool system_application_get_name(char *name, size_t size) {
	(void)name;
	(void)size;
	return false;
}

void system_menu_attach_key(SDL_Window *window) {
	(void)window;
}

bool system_menu_is_key(const SDL_KeyboardEvent *key) {
	const SDL_Keymod others = SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI;
	if (key->type != SDL_EVENT_KEY_DOWN || key->mod & others) return false;
	return key->key == SDLK_APPLICATION || key->key == SDLK_MENU || (key->key == SDLK_F10 && key->mod & SDL_KMOD_SHIFT);
}
