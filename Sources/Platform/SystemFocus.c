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

// 与 base 混合，amount 为 value 所占的比例。
static Uint8 blend(Uint8 value, Uint8 base, float amount) {
	return (Uint8)SDL_lroundf((float)base + ((float)value - (float)base) * amount);
}

static SDL_Color blend_color(SDL_Color color, Uint8 base, float amount) {
	return (SDL_Color){blend(color.r, base, amount), blend(color.g, base, amount), blend(color.b, base, amount), 255};
}

FocusPreferences focus_get_preferences(bool dark) {
	// 与 macOS 相同：焦点框为一半透明；选中的文字的背景，浅色时含有三成主题色，深色时含有四成；选中的行略暗。
	SDL_Color accent = get_accent();
	return (FocusPreferences){
		.keyboard_navigation = true,
		.ring_color = {accent.r, accent.g, accent.b, 127},
		.caret_color = accent,
		.selection_color = dark ? blend_color(accent, 70, 0.4f) : blend_color(accent, 255, 0.3f),
		.accent_color = accent,
		.selected_content_color = blend_color(accent, 0, 0.8f)
	};
}

void focus_set_secure_input(bool secure) {
	(void)secure;
}
