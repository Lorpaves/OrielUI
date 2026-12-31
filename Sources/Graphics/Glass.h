#pragma once
#include <SDL3/SDL.h>

// 液态玻璃的样子，由 GlassEffectView 等作为背景使用，数值与 macOS 的 NSGlassEffectView 一致。

typedef enum GlassStyle {
	GLASS_STYLE_REGULAR, // 文字看得更清楚，适合工具栏、按钮和面板
	GLASS_STYLE_CLEAR,   // 更透明，适合放在照片和视频上面
	GLASS_STYLE_LENS     // 像放大镜，只有折射、高光和边缘的暗边，不改变颜色。用于按住的滑块，系统没有公开这一种
} GlassStyle;

#define GLASS_TINT_SYSTEM -1.0f

// 按下时的变化，由 view_press_glass 填写。
typedef struct GlassPress {
	float scale;      // 放大的比例，0 为没有放大
	float glow;       // 手指处的光
	float shade;      // 整体变亮多少，负数为变暗
	SDL_FPoint point; // 手指的位置，相对于视图的中心
} GlassPress;

typedef struct GlassEffect {
	GlassStyle style;
	SDL_Color tint_color; // 染色，与 NSGlassEffectView 的 tintColor 相同，用于强调最重要的按钮。a 为 0 时不染色
	// 0 最透明，折射最明显，1 接近毛玻璃，与系统设置“外观”中液态玻璃的滑块相同。
	// 为负数（GLASS_TINT_SYSTEM）时跟随这个设置。
	float tint_amount;
	bool dark; // 总是深色。为 false 时由视图的 appearance 决定
	GlassPress press; // 由控件填写，不需要设置
} GlassEffect;

// 着色器使用的参数，与 LiquidUniform 对应。
typedef struct GlassValues {
	float refraction, height, blur_near, blur_far;
	float depth, lighten, darken, frost;
	float black, white, saturation, dark; // dark 为 1、0，Clear 不区分深浅色，为 -1
	float fill, fill_opacity, frosted, highlight;
	float lift, contrast, chroma;
	float thickness, damping; // 大块的玻璃为 1，小块为 0；亮的地方再压暗多少
	float shadow_opacity, shadow_radius, shadow_offset; // 外面的阴影，向下偏移多少
	// 紧贴着边缘外面的一圈暗边，左右最深：宽度，边缘朝向左右多少时才有，过渡的快慢，以及压暗多少。
	float rim_width, rim_threshold, rim_curve, rim_shade;
} GlassValues;

#define GLASS_BLUR 10.0f        // 略微模糊的画面，标准差，逻辑单位。系统的参数为 5 和 8，实测的标准差约为 2 倍
#define GLASS_FROST_BLUR 17.0f  // 磨砂的画面

// 同一种样式，大的比小的更厚重：折射、模糊和阴影都随大小改变。active 为窗口是否激活，没有激活时没有高光和阴影，暗边连成一圈。
GlassValues glass_get_values(const GlassEffect *effect, float width, float height, bool active);

// 染色随玻璃的明暗变化：low 用于最暗的地方，high 用于最亮的地方，中间按亮度混合。直接作为 P3 的数值使用，与系统相同。
void glass_get_tint(SDL_Color color, bool dark, SDL_FColor *low, SDL_FColor *high);

// 把跟随系统的色调换成现在的数值，之后就可以带动画。
GlassEffect glass_resolve(GlassEffect effect);
// 玻璃上的文字和图标应该使用的颜色，规则与 macOS 的玻璃按钮相同：
// 染色时由染色的亮度决定用白色还是黑色，没有染色时浅色用黑色，深色用白色。
SDL_Color glass_get_content_color(const GlassEffect *effect);

#define GLASS_PRESS_SHADE 0.0784f // 按下玻璃按钮时，浅色的变暗、深色的变亮多少
#define GLASS_PRESS_GLOW 0.02f    // 按下时手指处的光
// 按下时放大的比例。小的明显，大的只放大两个多点。
float glass_get_press_scale(float width, float height);
