#pragma once
#include "Glass.h"
#include "Gradient.h"
#include "Material.h"
#include <SDL3/SDL.h>

// 视图的背景，纯色、渐变、毛玻璃和液态玻璃中的一种。全部为 0 时没有背景。
//
//	card->background = background_color(COLOR_WINDOW_BACKGROUND);
//	card->background = background_gradient(&sunset);
//	panel->background = background_material(material_get_dynamic(MATERIAL_MENU));
//	panel->background = background_glass(&effect); // 一般使用 GlassEffectView
//
// 除了颜色都是借用，可以由多个视图共用。纯色和渐变之间可以带动画，换成毛玻璃和液态玻璃时直接切换。
typedef enum BackgroundType {
	BACKGROUND_COLOR,
	BACKGROUND_GRADIENT,
	BACKGROUND_MATERIAL,   // 模糊后面已经画好的内容。只包括同一个窗口中的，不包括窗口后面的桌面
	BACKGROUND_GLASS,
	BACKGROUND_GLASS_GROUP // 把里面的液态玻璃画成一个整体，靠近时连在一起，由 GlassEffectContainerView 使用
} BackgroundType;

// 毛玻璃和液态玻璃每一块都需要单独取出后面的画面，不要在列表的每一行中使用。
typedef struct Background {
	BackgroundType type;
	union {
		SDL_Color color; // a 为 0 时没有背景
		const Gradient *gradient;
		const Material *material;
		const GlassEffect *glass;
		float glass_spacing; // 相距多少时开始互相靠拢，一半时连上
	};
} Background;

static inline Background background_color(SDL_Color color) {
	return (Background){.type = BACKGROUND_COLOR, .color = color};
}

// 为 NULL 时没有背景，以下相同。
static inline Background background_gradient(const Gradient *gradient) {
	return gradient ? (Background){.type = BACKGROUND_GRADIENT, .gradient = gradient} : (Background){0};
}

static inline Background background_material(const Material *material) {
	return material ? (Background){.type = BACKGROUND_MATERIAL, .material = material} : (Background){0};
}

static inline Background background_glass(const GlassEffect *glass) {
	return glass ? (Background){.type = BACKGROUND_GLASS, .glass = glass} : (Background){0};
}
