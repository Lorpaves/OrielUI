#include "ControlDraw.h"
#include "Graphics/Renderer.h"
#include "View/ImageDraw.h"
#include "View/PathDraw.h"
#include <math.h>

// 以下从 macOS 27 的 NSButton、NSPopUpButton 和 NSSegmentedControl 的图层读取。
const ControlBezelMetrics *control_get_bezel_metrics(ControlSize size) {
	static const ControlBezelMetrics metrics[CONTROL_SIZE_COUNT] = {
		[CONTROL_SIZE_REGULAR] = {24, 6, 12, 13, 16, 5}, [CONTROL_SIZE_SMALL] = {20, 5, 10, 11, 14, 5}, [CONTROL_SIZE_MINI] = {16, 4, 8, 9, 11, 4},
		[CONTROL_SIZE_LARGE] = {28, 14, 14, 13, 16, 6}, [CONTROL_SIZE_EXTRA_LARGE] = {36, 18, 18, 13, 16, 12}
	};
	return &metrics[size];
}

float control_get_vertical_padding(ControlSize size, TTF_Font *font) {
	const ControlBezelMetrics *bezel = control_get_bezel_metrics(size);
	const float line = font ? (float)TTF_GetFontLineSkip(font) : 0;
	return SDL_max((bezel->height - SDL_max(line, bezel->icon_size)) / 2, 0); // 图标可能更高
}

void control_set_icon_size(View *icon, ControlSize size) {
	icon->sizing_rule_horizontal = icon->sizing_rule_vertical = SIZING_RULE_FIXED;
	icon->width = icon->height = control_get_bezel_metrics(size)->icon_size;
}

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

bool control_draw_symbol(ControlSymbol *symbol, SDL_FRect rect, SDL_Color color, struct PathCache **cache, ViewDrawContext *ctx) {
	if (!symbol->path) symbol->path = path_create_svg(symbol->data);
	if (!*cache) *cache = SDL_calloc(1, sizeof **cache);
	if (!symbol->path || !*cache) return false;
	const StrokeStyle style = {.width = symbol->stroke, .cap = LINE_CAP_ROUND, .join = LINE_JOIN_ROUND, .trim_end = 1};
	const View area = {.x = rect.x, .y = rect.y, .width = rect.w, .height = rect.h};
	const SDL_FRect view_box = {0, 0, symbol->size.width, symbol->size.height};
	SDL_FRect shown;
	if (!path_cache_update(*cache, symbol->path, &area, view_box, symbol->stroke > 0 ? &style : NULL, false, ctx, &shown)) return false;
	return !(*cache)->mask.surface || image_draw_mask(ctx, (*cache)->mask.surface, shown, color);
}

void control_clear_symbol(struct PathCache **cache) {
	if (*cache) path_cache_clear(*cache);
	SDL_free(*cache);
	*cache = NULL;
}

bool control_draw_disclosure(SDL_FPoint center, bool expanded, SDL_Color color, struct PathCache **cache, ViewDrawContext *ctx) {
	// 系统图标 chevron.right 和 chevron.down 的轮廓，9.5 磅，粗体，坐标为两倍。
	static ControlSymbol arrows[2] = {
		{.data = "M10.077 8.489C10.072 8.025 9.912 7.652 9.531 7.278L2.519 .418C2.238 .132 1.902 0 1.495 0C.671 0 0 .659 0 1.473C0 1.875 .171 2.253 .477 2.56L6.591 8.483L.477 14.417C.176 14.724 0 15.097 0 15.51"
			"C0 16.324 .671 16.983 1.495 16.983C1.897 16.983 2.238 16.851 2.519 16.565L9.531 9.699C9.917 9.325 10.077 8.947 10.077 8.489Z", .size = {10.077f, 16.983f}},
		{.data = "M8.501 10.084C8.965 10.079 9.346 9.91 9.717 9.534L16.572 2.517C16.853 2.236 16.991 1.902 16.991 1.495C16.991 .67 16.331 0 15.518 0C15.116 0 14.732 .169 14.429 .477L8.5 6.6L2.567 .477C2.265 .174 1.89 0 1.478 0"
			"C.665 0 0 .67 0 1.495C0 1.897 .145 2.23 .42 2.518L7.286 9.535C7.661 9.916 8.036 10.084 8.501 10.084Z", .size = {16.991f, 10.084f}}
	};
	ControlSymbol *arrow = &arrows[expanded];
	const float width = arrow->size.width / 2, height = arrow->size.height / 2;
	return control_draw_symbol(arrow, (SDL_FRect){center.x - width / 2, center.y - height / 2, width, height}, color, cache, ctx);
}
