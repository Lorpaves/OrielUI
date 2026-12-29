#include "SystemColor.h"
#include "Platform/SystemFocus.h"

typedef struct ColorPair {
	SDL_Color colors[2]; // 浅色、深色
} ColorPair;

// 从 macOS 27 的 NSColor 读取。
static const ColorPair system_colors[SYSTEM_COLOR_FIXED_COUNT] = {
	[SYSTEM_COLOR_LABEL] = {{{0, 0, 0, 216}, {255, 255, 255, 216}}},
	[SYSTEM_COLOR_SECONDARY_LABEL] = {{{0, 0, 0, 127}, {255, 255, 255, 140}}},
	[SYSTEM_COLOR_TERTIARY_LABEL] = {{{0, 0, 0, 66}, {255, 255, 255, 63}}},
	[SYSTEM_COLOR_QUATERNARY_LABEL] = {{{0, 0, 0, 25}, {255, 255, 255, 25}}},
	[SYSTEM_COLOR_TEXT] = {{{0, 0, 0, 255}, {255, 255, 255, 255}}},
	[SYSTEM_COLOR_PLACEHOLDER_TEXT] = {{{0, 0, 0, 127}, {255, 255, 255, 140}}},
	[SYSTEM_COLOR_LINK] = {{{0, 104, 218, 255}, {65, 156, 255, 255}}},
	[SYSTEM_COLOR_SEPARATOR] = {{{0, 0, 0, 25}, {255, 255, 255, 25}}},
	[SYSTEM_COLOR_WINDOW_BACKGROUND] = {{{255, 255, 255, 255}, {30, 30, 30, 255}}},
	[SYSTEM_COLOR_UNDER_PAGE_BACKGROUND] = {{{246, 246, 246, 255}, {40, 40, 40, 255}}},
	[SYSTEM_COLOR_FILL] = {{{0, 0, 0, 20}, {255, 255, 255, 20}}},
	[SYSTEM_COLOR_UNEMPHASIZED_SELECTION] = {{{220, 220, 220, 255}, {70, 70, 70, 255}}},
	[SYSTEM_COLOR_RED] = {{{255, 56, 60, 255}, {255, 66, 69, 255}}},
	[SYSTEM_COLOR_ORANGE] = {{{255, 141, 40, 255}, {255, 146, 48, 255}}},
	[SYSTEM_COLOR_YELLOW] = {{{255, 204, 0, 255}, {255, 214, 0, 255}}},
	[SYSTEM_COLOR_GREEN] = {{{52, 199, 89, 255}, {48, 209, 88, 255}}},
	[SYSTEM_COLOR_MINT] = {{{0, 200, 179, 255}, {0, 218, 195, 255}}},
	[SYSTEM_COLOR_TEAL] = {{{0, 195, 208, 255}, {0, 210, 224, 255}}},
	[SYSTEM_COLOR_CYAN] = {{{0, 192, 232, 255}, {60, 211, 254, 255}}},
	[SYSTEM_COLOR_BLUE] = {{{0, 136, 255, 255}, {0, 145, 255, 255}}},
	[SYSTEM_COLOR_INDIGO] = {{{97, 85, 245, 255}, {109, 124, 255, 255}}},
	[SYSTEM_COLOR_PURPLE] = {{{203, 48, 224, 255}, {219, 52, 242, 255}}},
	[SYSTEM_COLOR_PINK] = {{{255, 45, 85, 255}, {255, 55, 95, 255}}},
	[SYSTEM_COLOR_BROWN] = {{{172, 127, 94, 255}, {183, 138, 102, 255}}},
	[SYSTEM_COLOR_GRAY] = {{{142, 142, 147, 255}, {152, 152, 157, 255}}}
};

static ColorPair custom_colors[256 - DYNAMIC_COLOR_CUSTOM];
static int custom_count;

SDL_Color color_create_dynamic(SDL_Color light, SDL_Color dark) {
	light = color_resolve(light, false);
	dark = color_resolve(dark, true);
	const ColorPair pair = {{light, dark}};
	int index = 0;
	while (index < custom_count && SDL_memcmp(&custom_colors[index], &pair, sizeof pair) != 0) index++;
	if (index == (int)SDL_arraysize(custom_colors)) return light;
	if (index == custom_count) custom_colors[custom_count++] = pair;
	return (SDL_Color){(Uint8)(DYNAMIC_COLOR_CUSTOM + index), DYNAMIC_COLOR_G, DYNAMIC_COLOR_B, DYNAMIC_COLOR_A};
}

SDL_Color color_with_alpha(SDL_Color color, float alpha) {
	Uint8 value = (Uint8)SDL_lroundf(SDL_clamp(alpha, 0.0f, 1.0f) * 255);
	if (!color_is_dynamic(color)) return (SDL_Color){color.r, color.g, color.b, value};
	SDL_Color light = color_resolve(color, false), dark = color_resolve(color, true);
	light.a = dark.a = value;
	return color_create_dynamic(light, dark);
}

// 强调色由用户在系统设置中选择，每半秒最多读取一次。
static SDL_Color get_accent_color(SystemColor name, bool dark) {
	static struct { Uint64 time; FocusPreferences preferences; } cache[2];
	Uint64 now = SDL_GetTicks() + 1;
	if (!cache[dark].time || now - cache[dark].time > 500) {
		cache[dark].time = now;
		cache[dark].preferences = focus_get_preferences(dark);
	}
	const FocusPreferences *preferences = &cache[dark].preferences;
	if (name == SYSTEM_COLOR_SELECTED_CONTENT) return preferences->selected_content_color;
	return name == SYSTEM_COLOR_SELECTED_TEXT ? preferences->selection_color : preferences->accent_color;
}

SDL_Color color_resolve(SDL_Color color, bool dark) {
	if (!color_is_dynamic(color)) return color;
	if (color.r >= DYNAMIC_COLOR_CUSTOM) return color.r - DYNAMIC_COLOR_CUSTOM < custom_count ? custom_colors[color.r - DYNAMIC_COLOR_CUSTOM].colors[dark] : (SDL_Color){0};
	if (color.r >= SYSTEM_COLOR_COUNT) return (SDL_Color){0};
	return color.r >= SYSTEM_COLOR_FIXED_COUNT ? get_accent_color((SystemColor)color.r, dark) : system_colors[color.r].colors[dark];
}
