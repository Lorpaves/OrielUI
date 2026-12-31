#pragma once
#include <SDL3/SDL.h>

// SDL_Color 装不下的颜色，与 NSColor 相同，可以用在 View 和控件的任何颜色中，包括渐变，也可以带动画：
//
//	- 随外观变化的颜色：绘制时按视图的外观（见 View 的 appearance）换成浅色或深色的数值，切换外观时不需要重新设置。
//	- 广色域的颜色：比 sRGB 更鲜艳，在支持 P3 的屏幕上才能看出来，其他屏幕上显示为最接近的颜色。
//
//	label->text_color = COLOR_SECONDARY_LABEL;
//	card->background = background_color(color_create_dynamic((SDL_Color){255, 250, 235, 255}, (SDL_Color){50, 45, 35, 255}));
//	badge->background = background_color(color_create_display_p3(1, 0.2f, 0.1f, 1));
//
// SDL_Color 中只保存编号，需要数值时使用 color_get_components 或 color_resolve，改变不透明度时使用 color_with_alpha。
// 把 a 设为 0 就不再显示。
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

// 用来识别。r 为编号，自己创建的从 DYNAMIC_COLOR_CUSTOM 开始，用完之后 b 加 1。
enum { DYNAMIC_COLOR_G = 0x43, DYNAMIC_COLOR_B = 0x56, DYNAMIC_COLOR_A = 1, DYNAMIC_COLOR_CUSTOM = 128, DYNAMIC_COLOR_PAGES = 16 };
#define SYSTEM_COLOR(name) ((SDL_Color){SYSTEM_COLOR_##name, DYNAMIC_COLOR_G, DYNAMIC_COLOR_B, DYNAMIC_COLOR_A})
// 与 SYSTEM_COLOR 和下面的 COLOR_LABEL 等相同，如 color_system(SYSTEM_COLOR_LABEL)，用于变量和看不到宏的其他语言。
static inline SDL_Color color_system(SystemColor name) {
	return (SDL_Color){(Uint8)name, DYNAMIC_COLOR_G, DYNAMIC_COLOR_B, DYNAMIC_COLOR_A};
}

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

// 自己的一对颜色，相当于 NSColor 的 colorWithName:dynamicProvider:。相同的一对只占用一个，与下面的合计最多 1024 个，超出时返回 light。
SDL_Color color_create_dynamic(SDL_Color light, SDL_Color dark);
// Display P3 色域的颜色，与 NSColor 的 colorWithDisplayP3Red:green:blue:alpha: 相同，都为 0–1。没有超出 sRGB 时就是普通的颜色。
// 窗口中有广色域的颜色时，整个窗口改为浮点输出，会多用一些显存。
SDL_Color color_create_display_p3(float red, float green, float blue, float alpha);
// 与 NSColor 的 colorWithAlphaComponent: 相同，动态颜色仍然是动态的。alpha 为 0–1。
SDL_Color color_with_alpha(SDL_Color color, float alpha);
// 换成实际的颜色，普通的颜色原样返回。超出 sRGB 的部分会丢掉，绘制时使用 color_get_components。
SDL_Color color_resolve(SDL_Color color, bool dark);
// 实际的数值，按 sRGB 的基色和曲线表示。广色域的颜色有的数值小于 0 或大于 1。
SDL_FColor color_get_components(SDL_Color color, bool dark);
// 固定为浅色或深色时的样子，不再随外观变化，仍然可以超出 sRGB。
SDL_Color color_get_fixed(SDL_Color color, bool dark);
bool color_is_wide(SDL_FColor components); // 超出 sRGB
float color_get_luminance(SDL_Color color);  // 看起来有多亮，0–1，用来决定上面的文字用黑色还是白色。先用 color_resolve 换算动态颜色
// 在 color_get_components 的数值和 Display P3 的数值之间换算。毛玻璃、液态玻璃和广色域的渐变在 P3 中计算。
SDL_FColor color_to_p3(SDL_FColor components);
SDL_FColor color_from_p3(SDL_FColor p3);

// 由编号表示，不是普通的颜色。
static inline bool color_is_dynamic(SDL_Color color) {
	return color.a == DYNAMIC_COLOR_A && color.g == DYNAMIC_COLOR_G && (Uint8)(color.b - DYNAMIC_COLOR_B) < DYNAMIC_COLOR_PAGES;
}

// 动画途中的颜色，由 Animation 使用，下一次 color_clear_temporary 之前有效。
SDL_Color color_create_temporary(SDL_FColor components);
void color_clear_temporary(void);
