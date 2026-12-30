#include "Filter.h"
#include "SystemColor.h"

static const FilterEffect identity = {.matrix = {{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}}, .opacity = 1};
static const float luminance[3] = {0.2126f, 0.7152f, 0.0722f}; // 与 QuartzCore 的 CAColorMatrixMakeSaturation 相同

// 红、绿、蓝各自乘以 scale 再加上 offset。
static void set_scale(float matrix[3][4], const float scale[3], float offset) {
	for (int i = 0; i < 3; i++) {
		matrix[i][i] = scale[i];
		matrix[i][3] = offset;
	}
}

static void set_saturation(float matrix[3][4], float amount) {
	for (int i = 0; i < 3; i++) {
		for (int j = 0; j < 3; j++) matrix[i][j] = luminance[j] * (1 - amount) + (i == j ? amount : 0);
	}
}

// 绕着灰色旋转，亮度不变，与 SVG 和 CSS 的 hue-rotate 相同。
static void set_hue(float matrix[3][4], float degrees) {
	static const float sines[3][3] = {{-0.2126f, -0.7152f, 0.9278f}, {0.143f, 0.14f, -0.283f}, {-0.7874f, 0.7152f, 0.0722f}};
	float angle = degrees * SDL_PI_F / 180, cosine = SDL_cosf(angle), sine = SDL_sinf(angle);
	for (int i = 0; i < 3; i++) {
		for (int j = 0; j < 3; j++) matrix[i][j] = luminance[j] * (1 - cosine) + (i == j ? cosine : 0) + sines[i][j] * sine;
	}
}

// 在 effect 之后再乘以 matrix。
static void concat(FilterEffect *effect, float matrix[3][4]) {
	float result[3][4];
	for (int i = 0; i < 3; i++) {
		for (int j = 0; j < 4; j++) {
			result[i][j] = j == 3 ? matrix[i][3] : 0;
			for (int k = 0; k < 3; k++) result[i][j] += matrix[i][k] * effect->matrix[k][j];
		}
	}
	SDL_memcpy(effect->matrix, result, sizeof result);
}

FilterEffect filter_resolve(FilterList filters, bool dark) {
	FilterEffect effect = identity;
	for (int i = 0; i < filters.count; i++) {
		const Filter *filter = &filters.items[i];
		float matrix[3][4], amount = filter->amount;
		SDL_memcpy(matrix, identity.matrix, sizeof matrix);
		switch (filter->type) {
			case FILTER_TYPE_BLUR: // 模糊两次，相当于一次更宽的
				effect.blur = SDL_sqrtf(effect.blur * effect.blur + amount * amount);
				continue;
			case FILTER_TYPE_BRIGHTNESS: set_scale(matrix, (float[3]){1, 1, 1}, amount); break;
			case FILTER_TYPE_CONTRAST: set_scale(matrix, (float[3]){amount, amount, amount}, (1 - amount) / 2); break;
			case FILTER_TYPE_SATURATION: set_saturation(matrix, SDL_max(amount, 0)); break;
			case FILTER_TYPE_GRAYSCALE: set_saturation(matrix, 1 - SDL_clamp(amount, 0.0f, 1.0f)); break;
			case FILTER_TYPE_HUE_ROTATION: set_hue(matrix, amount); break;
			case FILTER_TYPE_COLOR_INVERT: set_scale(matrix, (float[3]){-1, -1, -1}, 1); break;
			case FILTER_TYPE_COLOR_MULTIPLY: {
				SDL_Color color = color_resolve(filter->color, dark);
				set_scale(matrix, (float[3]){color.r / 255.0f, color.g / 255.0f, color.b / 255.0f}, 0);
				effect.opacity *= color.a / 255.0f;
				break;
			}
		}
		concat(&effect, matrix);
	}
	return effect;
}

bool filter_changes_color(const FilterEffect *effect) {
	return effect->opacity != 1 || SDL_memcmp(effect->matrix, identity.matrix, sizeof identity.matrix) != 0;
}

bool filter_is_identity(const FilterEffect *effect) {
	return effect->blur <= 0 && !filter_changes_color(effect);
}
