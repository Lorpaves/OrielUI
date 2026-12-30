#pragma once
#include <SDL3/SDL.h>

// 随外观变化的颜色，与 NSColor 相同：绘制时按视图的外观（见 View 的 appearance）换成浅色或深色的数值。
// 可以用在 View 和控件的任何颜色中，包括渐变，切换外观时不需要重新设置，也可以带动画。
//
//	label->text_color = COLOR_SECONDARY_LABEL;
//	card->background = background_color(color_create_dynamic((SDL_Color){255, 250, 235, 255}, (SDL_Color){50, 45, 35, 255}));
//
// 它不是真正的颜色，需要数值时使用 color_resolve，改变不透明度时使用 color_with_alpha。把 a 设为 0 就不再显示。
typedef enum SystemColor {
	SYSTEM_COLOR_LABEL, SYSTEM_COLOR_SECONDARY_LABEL, SYSTEM_COLOR_TERTIARY_LABEL, SYSTEM_COLOR_QUATERNARY_LABEL,
	SYSTEM_COLOR_TEXT, SYSTEM_COLOR_PLACEHOLDER_TEXT, SYSTEM_COLOR_LINK, SYSTEM_COLOR_SEPARATOR,
	SYSTEM_COLOR_WINDOW_BACKGROUND, SYSTEM_COLOR_UNDER_PAGE_BACKGROUND, SYSTEM_COLOR_FILL, SYSTEM_COLOR_UNEMPHASIZED_SELECTION,
	SYSTEM_COLOR_RED, SYSTEM_COLOR_ORANGE, SYSTEM_COLOR_YELLOW, SYSTEM_COLOR_GREEN, SYSTEM_COLOR_MINT, SYSTEM_COLOR_TEAL, SYSTEM_COLOR_CYAN,
	SYSTEM_COLOR_BLUE, SYSTEM_COLOR_INDIGO, SYSTEM_COLOR_PURPLE, SYSTEM_COLOR_PINK, SYSTEM_COLOR_BROWN, SYSTEM_COLOR_GRAY,
	SYSTEM_COLOR_FIXED_COUNT,
	// 以下跟随系统的强调色
	SYSTEM_COLOR_ACCENT = SYSTEM_COLOR_FIXED_COUNT, SYSTEM_COLOR_SELECTED_CONTENT, SYSTEM_COLOR_SELECTED_TEXT,
	SYSTEM_COLOR_COUNT
} SystemColor;

enum { DYNAMIC_COLOR_G = 0x43, DYNAMIC_COLOR_B = 0x56, DYNAMIC_COLOR_A = 1, DYNAMIC_COLOR_CUSTOM = 128 }; // 用来识别，r 为编号
#define SYSTEM_COLOR(name) ((SDL_Color){SYSTEM_COLOR_##name, DYNAMIC_COLOR_G, DYNAMIC_COLOR_B, DYNAMIC_COLOR_A})

#define COLOR_LABEL SYSTEM_COLOR(LABEL)                     // 主要的文字
#define COLOR_SECONDARY_LABEL SYSTEM_COLOR(SECONDARY_LABEL) // 说明文字
#define COLOR_TERTIARY_LABEL SYSTEM_COLOR(TERTIARY_LABEL)
#define COLOR_QUATERNARY_LABEL SYSTEM_COLOR(QUATERNARY_LABEL)
#define COLOR_TEXT SYSTEM_COLOR(TEXT)                       // 纯黑或纯白，Label 默认使用
#define COLOR_PLACEHOLDER_TEXT SYSTEM_COLOR(PLACEHOLDER_TEXT)
#define COLOR_LINK SYSTEM_COLOR(LINK)
#define COLOR_SEPARATOR SYSTEM_COLOR(SEPARATOR)             // 分隔线
#define COLOR_WINDOW_BACKGROUND SYSTEM_COLOR(WINDOW_BACKGROUND)
#define COLOR_UNDER_PAGE_BACKGROUND SYSTEM_COLOR(UNDER_PAGE_BACKGROUND)
#define COLOR_FILL SYSTEM_COLOR(FILL)                       // 按钮等的底色
#define COLOR_UNEMPHASIZED_SELECTION SYSTEM_COLOR(UNEMPHASIZED_SELECTION) // 没有焦点时选中的背景
#define COLOR_ACCENT SYSTEM_COLOR(ACCENT)                   // 系统的强调色
#define COLOR_SELECTED_CONTENT SYSTEM_COLOR(SELECTED_CONTENT) // 选中的行和菜单项的背景，上面的文字用白色
#define COLOR_SELECTED_TEXT SYSTEM_COLOR(SELECTED_TEXT)     // 选中的文字的背景

// 自己的一对颜色，相当于 NSColor 的 colorWithName:dynamicProvider:。相同的一对只占用一个，最多 128 个，超出时返回 light。
SDL_Color color_create_dynamic(SDL_Color light, SDL_Color dark);
// 与 NSColor 的 colorWithAlphaComponent: 相同，动态颜色仍然是动态的。alpha 为 0–1。
SDL_Color color_with_alpha(SDL_Color color, float alpha);
// 换成实际的颜色，不是动态颜色时原样返回。
SDL_Color color_resolve(SDL_Color color, bool dark);

static inline bool color_is_dynamic(SDL_Color color) {
	return color.a == DYNAMIC_COLOR_A && color.g == DYNAMIC_COLOR_G && color.b == DYNAMIC_COLOR_B;
}
