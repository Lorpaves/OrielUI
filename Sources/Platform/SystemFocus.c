// Linux 和 Windows 上，Tab 总是可以切换到按钮，不需要在系统设置中打开。
#include "SystemFocus.h"

#ifdef SDL_PLATFORM_WINDOWS
#include <windows.h>

// 系统设置中选择的主题色。
static SDL_Color get_accent(void) {
	DWORD value, size = sizeof value; // 从低到高依次为红、绿、蓝、透明度
	if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\DWM", L"AccentColor",
			RRF_RT_REG_DWORD, NULL, &value, &size) != ERROR_SUCCESS) return (SDL_Color){0, 120, 212, 255};
	return (SDL_Color){(Uint8)value, (Uint8)(value >> 8), (Uint8)(value >> 16), 255};
}
#else
// Linux 各桌面没有统一的读取方式，使用常见的蓝色。
static SDL_Color get_accent(void) {
	return (SDL_Color){0, 103, 220, 255};
}
#endif

// 与白色混合。
static Uint8 lighten(Uint8 value, float amount) {
	return (Uint8)SDL_lroundf(255 - (255 - (float)value) * amount);
}

FocusPreferences focus_get_preferences(void) {
	// 与 macOS 相同：焦点框为一半透明，选中的背景含有三成主题色。
	SDL_Color accent = get_accent();
	return (FocusPreferences){
		.keyboard_navigation = true,
		.ring_color = {accent.r, accent.g, accent.b, 127},
		.caret_color = accent,
		.selection_color = {lighten(accent.r, 0.3f), lighten(accent.g, 0.3f), lighten(accent.b, 0.3f), 255}
	};
}
