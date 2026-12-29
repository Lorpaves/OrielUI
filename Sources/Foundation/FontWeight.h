#pragma once

typedef enum FontWeight {
	FONT_WEIGHT_REGULAR,
	FONT_WEIGHT_LIGHT, // 中文字体没有细体时（如冬青黑体），与 REGULAR 相同
	FONT_WEIGHT_BOLD
} FontWeight;
