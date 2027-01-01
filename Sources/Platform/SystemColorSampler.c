#include "SystemColorSampler.h"

#ifdef SDL_PLATFORM_WINDOWS
#include <windows.h>

// 截住下一次点击，取指针下面的像素。在安装它的线程，也就是主线程中调用。
static HHOOK mouse_hook, key_hook;
static void (*handler)(void *context, const SDL_Color *color);
static void *handler_context;

static void finish(const SDL_Color *color) {
	void (*done)(void *context, const SDL_Color *color) = handler;
	handler = NULL;
	if (done) done(handler_context, color);
}

static void remove_hooks(void) {
	if (mouse_hook) UnhookWindowsHookEx(mouse_hook);
	if (key_hook) UnhookWindowsHookEx(key_hook);
	mouse_hook = key_hook = NULL;
}

static LRESULT CALLBACK handle_mouse(int code, WPARAM message, LPARAM data) {
	if (code < 0 || (message != WM_LBUTTONDOWN && message != WM_LBUTTONUP)) return CallNextHookEx(NULL, code, message, data);
	if (message == WM_LBUTTONDOWN) return 1; // 下面的窗口不会收到这次点击
	const POINT point = ((const MSLLHOOKSTRUCT *)data)->pt;
	HDC screen = GetDC(NULL);
	const COLORREF found = GetPixel(screen, point.x, point.y);
	ReleaseDC(NULL, screen);
	remove_hooks();
	finish(found == CLR_INVALID ? NULL : &(SDL_Color){GetRValue(found), GetGValue(found), GetBValue(found), 255});
	return 1;
}

static LRESULT CALLBACK handle_key(int code, WPARAM message, LPARAM data) {
	if (code < 0 || message != WM_KEYDOWN || ((const KBDLLHOOKSTRUCT *)data)->vkCode != VK_ESCAPE) return CallNextHookEx(NULL, code, message, data);
	remove_hooks();
	finish(NULL);
	return 1;
}

bool system_color_sampler_is_available(void) {
	return true;
}

bool system_color_sampler_show(void (*done)(void *context, const SDL_Color *color), void *context) {
	if (handler) return false;
	handler = done;
	handler_context = context;
	mouse_hook = SetWindowsHookExW(WH_MOUSE_LL, handle_mouse, GetModuleHandleW(NULL), 0);
	key_hook = SetWindowsHookExW(WH_KEYBOARD_LL, handle_key, GetModuleHandleW(NULL), 0);
	if (mouse_hook) return true;
	remove_hooks();
	handler = NULL;
	return false;
}
#else
bool system_color_sampler_is_available(void) {
	return false;
}

bool system_color_sampler_show(void (*done)(void *context, const SDL_Color *color), void *context) {
	(void)done, (void)context;
	return false;
}
#endif
