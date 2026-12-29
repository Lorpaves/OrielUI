#pragma once

// 与后面的画面怎样混合，名称、顺序和结果与 macOS 的 CGBlendMode、SwiftUI 的 blendMode 相同。
typedef enum BlendMode {
	BLEND_MODE_NORMAL,
	BLEND_MODE_MULTIPLY,    // 正片叠底，变暗，白色不起作用
	BLEND_MODE_SCREEN,      // 滤色，变亮，黑色不起作用
	BLEND_MODE_OVERLAY,     // 叠加，亮的更亮，暗的更暗
	BLEND_MODE_DARKEN,
	BLEND_MODE_LIGHTEN,
	BLEND_MODE_COLOR_DODGE, // 颜色减淡
	BLEND_MODE_COLOR_BURN,  // 颜色加深
	BLEND_MODE_SOFT_LIGHT,  // 柔光
	BLEND_MODE_HARD_LIGHT,  // 强光
	BLEND_MODE_DIFFERENCE,  // 差值，用白色可以得到反色
	BLEND_MODE_EXCLUSION,   // 排除
	BLEND_MODE_HUE,         // 以下只使用自己的色相、饱和度、颜色或亮度，其余来自后面的画面
	BLEND_MODE_SATURATION,
	BLEND_MODE_COLOR,
	BLEND_MODE_LUMINOSITY,
	BLEND_MODE_PLUS_DARKER,
	BLEND_MODE_PLUS_LIGHTER
} BlendMode;
