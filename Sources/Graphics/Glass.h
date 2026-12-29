#pragma once
#include <SDL3/SDL.h>

// 液态玻璃的样子，由 GlassEffectView 使用，数值与 macOS 的 NSGlassEffectView 一致。

typedef enum GlassStyle {
	GLASS_STYLE_REGULAR, // 文字看得更清楚，适合工具栏、按钮和面板
	GLASS_STYLE_CLEAR    // 更透明，适合放在照片和视频上面
} GlassStyle;

typedef struct GlassEffect {
	GlassStyle style;
	SDL_Color tint_color; // 染色，与 NSGlassEffectView 的 tintColor 相同，用于强调最重要的按钮。a 为 0 时不染色
	// 0 最透明，折射最明显，1 接近毛玻璃，与系统设置“外观”中液态玻璃的滑块相同。
	float tint_amount;
	bool dark;
} GlassEffect;

// 着色器使用的参数，与 LiquidUniform 对应。
typedef struct GlassValues {
	float refraction, height, blur_near, blur_far;
	float depth, lighten, darken, frost;
	float black, white, saturation, dark; // dark 为 1、0，Clear 不区分深浅色，为 -1
	float fill, fill_opacity, frosted, highlight;
	float lift, contrast, chroma;
	float shadow_opacity, shadow_radius; // 外面的阴影，向下偏移 GLASS_SHADOW_OFFSET
} GlassValues;

#define GLASS_BLUR 10.0f        // 略微模糊的画面，标准差，逻辑单位。系统的参数为 5 和 8，实测的标准差约为 2 倍
#define GLASS_FROST_BLUR 17.0f  // 磨砂的画面
#define GLASS_SHADOW_OFFSET 8.0f
#define GLASS_SMOOTHNESS 8.0f   // 相邻的玻璃融合的范围

// 同一种样式，大的比小的更厚重：折射、模糊和阴影都随大小改变。active 为窗口是否激活，没有激活时没有高光和阴影。
GlassValues glass_get_values(const GlassEffect *effect, float width, float height, bool active);

// 染色随玻璃的明暗变化：low 用于最暗的地方，high 用于最亮的地方，中间按亮度混合。直接作为 P3 的数值使用，与系统相同。
void glass_get_tint(SDL_Color color, bool dark, SDL_FColor *low, SDL_FColor *high);
