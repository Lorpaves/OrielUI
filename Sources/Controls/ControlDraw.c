#include "ControlDraw.h"
#include "Graphics/Renderer.h"
#include <math.h>

static View create_shape(SDL_FRect rect, float radius, Background background) {
	View shape;
	view_init(&shape);
	shape.x = rect.x;
	shape.y = rect.y;
	shape.width = rect.w;
	shape.height = rect.h;
	shape.background = background;
	shape.corner_radius = (CornerRadii){radius, radius, radius, radius};
	return shape;
}

bool control_draw_shape(SDL_FRect rect, float corner_radius, SDL_Color color, ViewDrawContext *ctx) {
	View shape = create_shape(rect, corner_radius, background_color(color));
	return view_draw_background(&shape, ctx);
}

// 系统的阴影为正态分布，deviation 为标准差，换算为相同宽度的 smoothstep。
// 形状比模糊的范围还小时，smoothstep 会偏深，这里让正中的深浅与正态分布相同。
static Shadow create_shadow(SDL_FRect rect, float deviation, float offset, float opacity) {
	const float radius = deviation * 2.236f, unit = deviation * SDL_sqrtf(2);
	float expected = erff(rect.w / 2 / unit) * erff(rect.h / 2 / unit);
	float inside = SDL_min(0.5f + SDL_min(rect.w, rect.h) / 4 / radius, 1), actual = inside * inside * (3 - 2 * inside);
	return (Shadow){.color = {0, 0, 0, 255}, .radius = radius, .offset_y = offset, .opacity = opacity * SDL_min(expected / actual, 1)};
}

bool control_draw_knob(const ControlKnob *knob, ViewDrawContext *ctx) {
	// 白色的滑钮和玻璃叠在一起，同时变大，一个淡出，另一个淡入。
	float lift = renderer_supports_liquid(ctx->renderer) ? SDL_clamp(knob->lift, 0.0f, 1.0f) : 0;
	float width = knob->size.width + (knob->lifted_size.width - knob->size.width) * lift;
	float height = knob->size.height + (knob->lifted_size.height - knob->size.height) * lift;
	SDL_FRect rect = {knob->center.x - width / 2, knob->center.y - height / 2, width, height};
	float radius = SDL_min(width, height) / 2;
	if (lift < 1) {
		View shape = create_shape(rect, radius, background_color((SDL_Color){255, 255, 255, 255}));
		shape.opacity = 1 - lift;
		const Shadow shadows[] = {create_shadow(rect, 12, 3, 0.1f), create_shadow(rect, 2, 1, 0.1f)};
		for (size_t i = 0; i < SDL_arraysize(shadows); i++) {
			shape.shadow = shadows[i];
			if (!view_draw_shadow(&shape, ctx)) return false;
		}
		if (!view_draw_background(&shape, ctx)) return false;
	}
	if (lift <= 0) return true;
	static const GlassEffect glass = {.style = GLASS_STYLE_LENS};
	View shape = create_shape(rect, radius, background_glass(&glass));
	ViewDrawContext above = *ctx;
	above.opacity *= lift; // 不用视图的 opacity，否则玻璃会先画到离屏纹理，看不到后面的轨道
	return view_draw_tree(&shape, &above);
}
