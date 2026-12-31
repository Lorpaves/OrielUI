#include "Glass.h"
#include "Platform/SystemGlass.h"
#include "SystemColor.h"

static float mix(float a, float b, float amount) {
	return a + (b - a) * amount;
}

GlassEffect glass_resolve(GlassEffect effect) {
	if (effect.tint_amount < 0) effect.tint_amount = system_glass_get_tint_amount();
	return effect;
}

SDL_Color glass_get_content_color(const GlassEffect *effect) {
	SDL_Color tint = effect->tint_color;
	Uint8 level = effect->dark ? 255 : 0;
	if (tint.a) level = color_get_luminance(tint) > 0.5f ? 0 : 255;
	return (SDL_Color){level, level, level, tint.a ? 239 : 255};
}

float glass_get_press_scale(float width, float height) {
	float longest = SDL_max(width, height), shortest = SDL_min(width, height);
	if (longest <= 0) return 0;
	float growth = longest <= 110 ? 2.5f : SDL_clamp(2.4f - shortest * 0.0025f, 2.0f, 2.25f);
	return growth / longest;
}

// 参数与系统的 glassBackground 滤镜的 inputKeyFillHighlight 系列相同，angle 为 inputKeyFillHighlightSpreadSDR，shade 为 ColorBias 的相反数。
static void set_rim(GlassValues *values, float width, float angle, float amount, float shade) {
	values->rim_width = width;
	values->rim_threshold = SDL_cosf(angle);
	values->rim_curve = 1 / amount - 2;
	values->rim_shade = shade;
}

GlassValues glass_get_values(const GlassEffect *effect, float width, float height, bool active) {
	float half = SDL_min(width, height) / 2, frosted = SDL_clamp(glass_resolve(*effect).tint_amount, 0.0f, 1.0f);
	bool clear = effect->style == GLASS_STYLE_CLEAR, dark = effect->dark;
	GlassValues values = {.depth = SDL_max(half, 1), .frosted = frosted, .highlight = active ? 1.5f : 0};
	if (effect->style == GLASS_STYLE_LENS) {
		values.refraction = -half / 2; // 往外取，后面的画面看起来变小
		values.height = half * 2;
		values.dark = -1;
		values.white = values.saturation = 1;
		values.lift = 0.1471f;
		values.contrast = 0.9118f;
		values.chroma = 1.1765f;
		set_rim(&values, 1, 2.0944f, 0.5f, 0.3f);
		return values;
	}
	if (clear) {
		values.refraction = SDL_min(half * 1.3f, 60);
		values.height = SDL_min(half * 0.72f, 20);
		values.dark = -1;
		values.black = active ? 0.125f : 0.2f;
		values.white = active ? 1.08f : 0.95f;
		values.saturation = active ? 1.06f : 1;
		values.fill = 1;
		values.fill_opacity = active ? 0 : 0.1f;
		values.frost = SDL_max(0, frosted * 2 - 1);
		values.lift = 0.2f;
		values.contrast = 1.2667f;
		values.chroma = 1.3334f;
		set_rim(&values, 0.5f, 1.309f, 0.4f, 0.25f);
		return values;
	}
	// 边长一半在 32 到 80 之间时逐渐变厚。
	float thick = SDL_clamp((half - 32) / 48, 0.0f, 1.0f);
	values.refraction = SDL_min(half, 60);
	values.height = SDL_min(half / 2, 20);
	values.blur_near = values.blur_far = 0.8f * thick;
	float cover = SDL_min(0.675f + frosted * 0.45f, 0.9f);
	values.lighten = dark ? 0 : cover;
	values.darken = dark ? cover : 0;
	values.frost = frosted;
	values.dark = dark;
	values.black = dark ? (active ? 0.125f : 0.08f) : 0.4f;
	values.white = dark ? 1.125f : active ? 1.03f : 0.96f;
	values.saturation = dark ? 1.3f : 1.2f;
	values.fill = dark ? 0.125f : 1;
	// 深色时只有色调超过一半才盖上灰色，之前只压暗大块玻璃的亮处。深色的玻璃在更小的时候就完全变厚。
	values.fill_opacity = dark ? SDL_max(0, frosted - 0.5f) : frosted < 0.5f ? frosted * 0.4f : mix(0.2f, 0.5f, frosted * 2 - 1);
	values.thickness = dark ? SDL_clamp((half - 27) / 29, 0.0f, 1.0f) : thick;
	values.damping = dark ? values.thickness * 0.2f * (1 - SDL_fabsf(frosted * 2 - 1)) : 0;
	values.lift = 0.1471f;
	values.contrast = 0.9118f;
	values.chroma = 1.1765f;
	values.shadow_opacity = active ? mix(0.04f, dark ? 0.6f : 0.4f, thick) * 0.3f : 0;
	values.shadow_radius = 4 + 20 * thick;
	values.shadow_offset = 8;
	if (active) set_rim(&values, 0.5f, dark ? 1.309f : 1.85f, 0.4f, 0.25f);
	else set_rim(&values, 0.5f, 2.0944f, 0.5f, 0.1875f);
	return values;
}

// 改变颜色的亮度（最大和最小分量的平均）和彩度（两者的差），色相不变。
static SDL_FColor adjust(const float color[3], float light, float ratio, float new_light, float alpha) {
	return (SDL_FColor){
		new_light + (color[0] - light) * ratio, new_light + (color[1] - light) * ratio, new_light + (color[2] - light) * ratio, alpha
	};
}

void glass_get_tint(SDL_Color color, bool dark, SDL_FColor *low, SDL_FColor *high) {
	const float c[3] = {color.r / 255.0f, color.g / 255.0f, color.b / 255.0f};
	float top = SDL_max(c[0], SDL_max(c[1], c[2])), bottom = SDL_min(c[0], SDL_min(c[1], c[2])), alpha = color.a / 255.0f;
	float light = (top + bottom) / 2, chroma = top - bottom, room = 1 - SDL_fabsf(2 * light - 1); // 这个亮度最多能有多少彩度
	if (chroma < 0.01f) { // 灰色
		float level = light * 1.1875f - 0.25f;
		*low = (SDL_FColor){level, level, level, alpha};
		*high = (SDL_FColor){level + 0.3125f, level + 0.3125f, level + 0.3125f, alpha};
		return;
	}
	if (dark) {
		float lights[2] = {light * 0.975f, SDL_min(light * 1.1417f, 1)}, scales[2] = {1.0135f, 0.925f};
		SDL_FColor *results[2] = {low, high};
		for (int i = 0; i < 2; i++) *results[i] = adjust(c, light, (1 - SDL_fabsf(2 * lights[i] - 1)) / room * scales[i], lights[i], alpha);
		return;
	}
	// 浅色时暗的地方压暗并更鲜艳，最亮的地方就是原来的颜色。
	float wanted = light <= 0.5f ? 0.6705f * chroma : chroma / room * (0.6705f + 2.0475f * (light - 0.5f));
	*low = adjust(c, light, wanted / chroma, light * 0.5294f, alpha);
	float keep = SDL_clamp((light - 0.5f) * 3, 0.0f, 0.45f), *parts[3] = {&low->r, &low->g, &low->b};
	for (int i = 0; i < 3; i++) {
		if (*parts[i] < 0) *parts[i] *= keep;
	}
	*high = (SDL_FColor){c[0], c[1], c[2], alpha};
}
