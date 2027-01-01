#include "SystemPopup.h"

#ifdef SDL_PLATFORM_WINDOWS
#include <windows.h>

// 以下来自 dwmapi.h，较早的 SDK 没有。
#define DARK_MODE 20         // DWMWA_USE_IMMERSIVE_DARK_MODE
#define CORNER_PREFERENCE 33 // DWMWA_WINDOW_CORNER_PREFERENCE
#define CORNER_ROUND 2       // DWMWCP_ROUND
#define CORNER_RADIUS 8.0f

typedef HRESULT (WINAPI *SetAttribute)(HWND window, DWORD attribute, LPCVOID value, DWORD size);

float system_popup_set_corner_radius(SDL_Window *window, float radius, bool dark) {
	(void)radius;
	static SetAttribute set_attribute;
	static bool loaded;
	if (!loaded) {
		SDL_SharedObject *library = SDL_LoadObject("dwmapi.dll"); // 一直保留
		if (library) set_attribute = (SetAttribute)SDL_LoadFunction(library, "DwmSetWindowAttribute");
		loaded = true;
	}
	HWND handle = SDL_GetPointerProperty(SDL_GetWindowProperties(window), SDL_PROP_WINDOW_WIN32_HWND_POINTER, NULL);
	const DWORD preference = CORNER_ROUND;
	const BOOL uses_dark = dark;
	if (set_attribute && handle) set_attribute(handle, DARK_MODE, &uses_dark, sizeof uses_dark); // 决定边框的颜色，失败也没有关系
	bool rounded = set_attribute && handle && SUCCEEDED(set_attribute(handle, CORNER_PREFERENCE, &preference, sizeof preference));
	return rounded ? CORNER_RADIUS : 0;
}
#else
float system_popup_set_corner_radius(SDL_Window *window, float radius, bool dark) {
	(void)window;
	(void)radius;
	(void)dark;
	return 0;
}
#endif

bool system_popup_supports_shape(void) {
	return false;
}

bool system_popup_set_shape(SDL_Window *window, const SystemPathElement *elements, int count, bool dark) {
	(void)window, (void)elements, (void)count, (void)dark;
	return false;
}

void system_popup_set_scale(SDL_Window *window, float scale, SDL_FPoint center) {
	(void)window, (void)scale, (void)center;
}

void system_popup_ignore_mouse(SDL_Window *window) {
	(void)window;
}

void system_popup_make_key(SDL_Window *window) {
	(void)window;
}
