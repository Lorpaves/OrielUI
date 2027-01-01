#pragma once
#include <SDL3/SDL.h>

// 有名称的颜色，由 ColorPencilView 和 ColorPaletteView 共用。
typedef struct NamedColor {
	const char *english, *chinese;
	Uint32 rgb; // 0xRRGGBB
} NamedColor;

enum { PENCIL_COUNT = 48, STANDARD_COLOR_COUNT = 11 };
extern const NamedColor pencil_colors[PENCIL_COUNT];            // 四行，每行 12 种，最后面的一行在前
extern const NamedColor standard_colors[STANDARD_COLOR_COUNT];

const char *named_color_get_name(const NamedColor *color); // 按系统的语言
static inline SDL_Color named_color_get_color(const NamedColor *color) {
	return (SDL_Color){(Uint8)(color->rgb >> 16), (Uint8)(color->rgb >> 8), (Uint8)color->rgb, 255};
}
