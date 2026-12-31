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

// MARK: ---自己创建的颜色---
// 前一半一直有效，后一半用于动画途中。两个数值依次为浅色和深色，广色域的颜色两者相同。
enum { CUSTOM_COUNT = (256 - DYNAMIC_COLOR_CUSTOM) * DYNAMIC_COLOR_PAGES / 2 };
static SDL_FColor custom_colors[CUSTOM_COUNT * 2][2];
static int custom_count, temporary_count;

static SDL_Color get_reference(int index) {
	const int size = 256 - DYNAMIC_COLOR_CUSTOM;
	return (SDL_Color){(Uint8)(DYNAMIC_COLOR_CUSTOM + index % size), DYNAMIC_COLOR_G, (Uint8)(DYNAMIC_COLOR_B + index / size), DYNAMIC_COLOR_A};
}

static SDL_FColor to_components(SDL_Color color) {
	return (SDL_FColor){color.r / 255.0f, color.g / 255.0f, color.b / 255.0f, color.a / 255.0f};
}

static Uint8 to_byte(float value) {
	return (Uint8)SDL_lroundf(SDL_clamp(value, 0.0f, 1.0f) * 255);
}

static SDL_Color to_bytes(SDL_FColor color) {
	return (SDL_Color){to_byte(color.r), to_byte(color.g), to_byte(color.b), to_byte(color.a)};
}

bool color_is_wide(SDL_FColor c) {
	const float low = -0.002f, high = 1.002f; // 相差半个数值以内看不出来
	return c.a > 0 && (c.r < low || c.g < low || c.b < low || c.r > high || c.g > high || c.b > high);
}

static SDL_Color create_custom(SDL_FColor light, SDL_FColor dark) {
	const SDL_FColor pair[2] = {light, dark};
	int index = 0;
	while (index < custom_count && SDL_memcmp(custom_colors[index], pair, sizeof pair) != 0) index++;
	if (index == CUSTOM_COUNT) return to_bytes(light);
	if (index == custom_count) SDL_memcpy(custom_colors[custom_count++], pair, sizeof pair);
	return get_reference(index);
}

SDL_Color color_create_dynamic(SDL_Color light, SDL_Color dark) {
	return create_custom(color_get_components(light, false), color_get_components(dark, true));
}

// P3 与 sRGB 的曲线相同，只有基色不同。范围以外的数值对称延伸。
static float to_linear(float value) {
	float c = SDL_fabsf(value);
	return SDL_copysignf(c <= 0.04045f ? c / 12.92f : SDL_powf((c + 0.055f) / 1.055f, 2.4f), value);
}

static float from_linear(float value) {
	float c = SDL_fabsf(value);
	return SDL_copysignf(c <= 0.0031308f ? c * 12.92f : 1.055f * SDL_powf(c, 1 / 2.4f) - 0.055f, value);
}

float color_get_luminance(SDL_Color color) {
	SDL_FColor c = to_components(color);
	return 0.2126f * to_linear(c.r) + 0.7152f * to_linear(c.g) + 0.0722f * to_linear(c.b);
}

SDL_FColor color_to_p3(SDL_FColor color) {
	float r = to_linear(color.r), g = to_linear(color.g), b = to_linear(color.b);
	return (SDL_FColor){
		from_linear(SDL_clamp(0.8224621f * r + 0.1775380f * g, 0.0f, 1.0f)), from_linear(SDL_clamp(0.0331941f * r + 0.9668058f * g, 0.0f, 1.0f)),
		from_linear(SDL_clamp(0.0170827f * r + 0.0723974f * g + 0.9105199f * b, 0.0f, 1.0f)), color.a
	};
}

SDL_FColor color_from_p3(SDL_FColor p3) {
	float r = to_linear(SDL_clamp(p3.r, 0.0f, 1.0f)), g = to_linear(SDL_clamp(p3.g, 0.0f, 1.0f)), b = to_linear(SDL_clamp(p3.b, 0.0f, 1.0f));
	return (SDL_FColor){
		from_linear(1.2249401f * r - 0.2249404f * g), from_linear(-0.0420569f * r + 1.0420571f * g),
		from_linear(-0.0196376f * r - 0.0786361f * g + 1.0982735f * b), SDL_clamp(p3.a, 0.0f, 1.0f)
	};
}

SDL_Color color_create_display_p3(float red, float green, float blue, float alpha) {
	SDL_FColor color = color_from_p3((SDL_FColor){red, green, blue, alpha});
	return color_is_wide(color) ? create_custom(color, color) : to_bytes(color);
}

SDL_Color color_with_alpha(SDL_Color color, float alpha) {
	Uint8 value = to_byte(alpha);
	if (!color_is_dynamic(color)) return (SDL_Color){color.r, color.g, color.b, value};
	SDL_FColor light = color_get_components(color, false), dark = color_get_components(color, true);
	light.a = dark.a = value / 255.0f;
	return create_custom(light, dark);
}

SDL_Color color_create_temporary(SDL_FColor color) {
	if (!color_is_wide(color) || temporary_count == CUSTOM_COUNT) return to_bytes(color);
	int index = CUSTOM_COUNT + temporary_count++;
	custom_colors[index][0] = custom_colors[index][1] = color;
	return get_reference(index);
}

void color_clear_temporary(void) {
	temporary_count = 0;
}

// MARK: ---数值---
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

SDL_FColor color_get_components(SDL_Color color, bool dark) {
	if (!color_is_dynamic(color)) return to_components(color);
	const int size = 256 - DYNAMIC_COLOR_CUSTOM, index = color.r - DYNAMIC_COLOR_CUSTOM + (color.b - DYNAMIC_COLOR_B) * size;
	if (color.r >= DYNAMIC_COLOR_CUSTOM) {
		bool exists = index < custom_count || (index >= CUSTOM_COUNT && index < CUSTOM_COUNT + temporary_count);
		return exists ? custom_colors[index][dark] : (SDL_FColor){0};
	}
	if (color.r >= SYSTEM_COLOR_COUNT || color.b != DYNAMIC_COLOR_B) return (SDL_FColor){0};
	return to_components(color.r >= SYSTEM_COLOR_FIXED_COUNT ? get_accent_color((SystemColor)color.r, dark) : system_colors[color.r].colors[dark]);
}

SDL_Color color_resolve(SDL_Color color, bool dark) {
	return color_is_dynamic(color) ? to_bytes(color_get_components(color, dark)) : color;
}

SDL_Color color_get_fixed(SDL_Color color, bool dark) {
	if (!color_is_dynamic(color)) return color;
	SDL_FColor components = color_get_components(color, dark);
	return color_is_wide(components) ? create_custom(components, components) : to_bytes(components);
}
