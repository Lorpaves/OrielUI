#pragma once
#include <SDL3/SDL.h>

// 滤镜，处理整个视图画完之后的样子，相当于 CIFilter，用于 View 的 content_filters。
//
//	static const Filter dimmed[] = {FILTER_BLUR(8), FILTER_SATURATION(0.2f), FILTER_BRIGHTNESS(-0.1f)};
//	card->content_filters = FILTERS(dimmed);
//
// 依次起作用。无论有多少个，都只需要模糊一次、调整一次颜色。
typedef enum FilterType {
	FILTER_TYPE_BLUR,
	FILTER_TYPE_BRIGHTNESS,
	FILTER_TYPE_CONTRAST,
	FILTER_TYPE_SATURATION,
	FILTER_TYPE_GRAYSCALE,
	FILTER_TYPE_HUE_ROTATION,
	FILTER_TYPE_COLOR_INVERT,
	FILTER_TYPE_COLOR_MULTIPLY
} FilterType;

typedef struct Filter {
	FilterType type;
	float amount;
	SDL_Color color; // 只用于 FILTER_TYPE_COLOR_MULTIPLY
} Filter;

// 名称和参数与 SwiftUI 相同。
#define FILTER_BLUR(radius) {.type = FILTER_TYPE_BLUR, .amount = (radius)} // 模糊的标准差，逻辑单位
#define FILTER_BRIGHTNESS(value) {.type = FILTER_TYPE_BRIGHTNESS, .amount = (value)} // 0 不变，-1 全黑，1 全白
#define FILTER_CONTRAST(value) {.type = FILTER_TYPE_CONTRAST, .amount = (value)} // 1 不变，0 为灰色
#define FILTER_SATURATION(value) {.type = FILTER_TYPE_SATURATION, .amount = (value)} // 1 不变，0 没有颜色，大于 1 更鲜艳
#define FILTER_GRAYSCALE(value) {.type = FILTER_TYPE_GRAYSCALE, .amount = (value)} // 0 不变，1 没有颜色
#define FILTER_HUE_ROTATION(degrees) {.type = FILTER_TYPE_HUE_ROTATION, .amount = (degrees)}
#define FILTER_COLOR_INVERT {.type = FILTER_TYPE_COLOR_INVERT}
#define FILTER_COLOR_MULTIPLY(...) {.type = FILTER_TYPE_COLOR_MULTIPLY, .color = __VA_ARGS__} // 如 FILTER_COLOR_MULTIPLY({255, 200, 120, 255})

// 与以上几个宏相同，用于赋值和看不到宏的其他语言。
static inline Filter filter_blur(float radius) { return (Filter)FILTER_BLUR(radius); }
static inline Filter filter_brightness(float value) { return (Filter)FILTER_BRIGHTNESS(value); }
static inline Filter filter_contrast(float value) { return (Filter)FILTER_CONTRAST(value); }
static inline Filter filter_saturation(float value) { return (Filter)FILTER_SATURATION(value); }
static inline Filter filter_grayscale(float value) { return (Filter)FILTER_GRAYSCALE(value); }
static inline Filter filter_hue_rotation(float degrees) { return (Filter)FILTER_HUE_ROTATION(degrees); }
static inline Filter filter_color_invert(void) { return (Filter)FILTER_COLOR_INVERT; }
static inline Filter filter_color_multiply(SDL_Color color) { return (Filter){.type = FILTER_TYPE_COLOR_MULTIPLY, .color = color}; }

// 一组滤镜，借用，可以由多个视图共用。count 为 0 时没有。在运行时生成的用 view_set_content_filters 设置，会复制一份。
typedef struct FilterList {
	const Filter *items;
	int count;
} FilterList;

#define FILTERS(array) ((FilterList){(array), (int)SDL_arraysize(array)})

// 一组滤镜合在一起的效果。先模糊，再调整颜色。
typedef struct FilterEffect {
	float blur;
	float matrix[3][4]; // 依次为结果的红、绿、蓝，每行为原来的红、绿、蓝各占多少，以及增加的数值
	float opacity;
} FilterEffect;

FilterEffect filter_resolve(FilterList filters, bool dark); // dark 用于动态颜色
bool filter_is_identity(const FilterEffect *effect);        // 什么也不改变
bool filter_changes_color(const FilterEffect *effect);
