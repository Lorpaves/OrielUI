#pragma once
#include "Controls/Image.h"
#include "Graphics/Renderer.h"
#include "Controls/Shape.h"
#include "test_animation.h"
#include <assert.h>
#include <stdio.h>

// 蒙版中被盖住的面积，用完释放。
static double take_area(PathMask *mask) {
	double area = 0;
	for (int y = 0; mask->surface && y < mask->surface->h; y++) {
		const Uint8 *pixel = (const Uint8 *)mask->surface->pixels + (size_t)y * (size_t)mask->surface->pitch;
		for (int x = 0; x < mask->surface->w; x++) area += pixel[x * 4 + 3] / 255.0;
	}
	SDL_DestroySurface(mask->surface);
	mask->surface = NULL;
	return area;
}

static double fill_area(const Path *path, float scale, bool even_odd) {
	PathMask mask;
	bool ok = path_fill_mask(path, scale, (SDL_FPoint){0.3f, 0.6f}, even_odd, NULL, &mask);
	assert(ok);
	return take_area(&mask);
}

static double stroke_area(const Path *path, StrokeStyle style) {
	PathMask mask;
	bool ok = path_stroke_mask(path, 1, (SDL_FPoint){0.3f, 0.6f}, &style, NULL, &mask);
	assert(ok);
	return take_area(&mask);
}

static double svg_area(const char *data) {
	Path *path = path_create_svg(data);
	assert(path);
	double area = fill_area(path, 1, false);
	path_destroy(path);
	return area;
}

static void test_path_fill(void) {
	Path *path = path_create();
	assert(fill_area(path, 1, false) == 0);
	path_add_rect(path, (SDL_FRect){3.25f, 4.5f, 20.5f, 10.25f}, 0);
	assert(is_close((float)fill_area(path, 1, false), 20.5f * 10.25f, 0.3f));
	SDL_FRect bounds = path_get_bounds(path);
	assert(bounds.x == 3.25f && bounds.y == 4.5f && bounds.w == 20.5f && bounds.h == 10.25f);
	Uint32 version = path_get_version(path);
	path_clear(path);
	assert(path_get_version(path) != version);
	path_add_ellipse(path, (SDL_FRect){0, 0, 60, 40});
	assert(is_close((float)fill_area(path, 1, false), SDL_PI_F * 30 * 20, 2.5f));
	assert(is_close((float)fill_area(path, 3, false), SDL_PI_F * 30 * 20 * 9, 8));
	path_clear(path);
	path_add_rect(path, (SDL_FRect){0, 0, 50, 30}, 10);
	assert(is_close((float)fill_area(path, 1, false), 1500 - (4 - SDL_PI_F) * 100, 1));
	path_clear(path);
	path_move_to(path, 20, 20);
	path_add_arc(path, 20, 20, 20, 0, 90); // 四分之一圆
	path_close(path);
	assert(is_close((float)fill_area(path, 1, false), SDL_PI_F * 100, 0.6f));

	// 重叠的部分：默认都填充，even_odd 时挖空。
	path_clear(path);
	path_add_rect(path, (SDL_FRect){0, 0, 40, 40}, 0);
	path_add_rect(path, (SDL_FRect){10, 10, 20, 20}, 0);
	assert(is_close((float)fill_area(path, 1, false), 1600, 1) && is_close((float)fill_area(path, 1, true), 1200, 1));
	// 只生成一部分时，这部分与完整的相同。
	PathMask whole, part;
	const SDL_Rect region = {7, 12, 20, 9};
	bool ok = path_fill_mask(path, 1, (SDL_FPoint){0.4f, 0.7f}, true, NULL, &whole) &&
		path_fill_mask(path, 1, (SDL_FPoint){0.4f, 0.7f}, true, &region, &part);
	assert(ok && SDL_RectsEqual(&part.rect, &region));
	for (int y = 0; y < region.h; y++) {
		for (int x = 0; x < region.w; x++) {
			const Uint8 *a = (const Uint8 *)whole.surface->pixels + (y + region.y - whole.rect.y) * whole.surface->pitch + (x + region.x - whole.rect.x) * 4;
			const Uint8 *b = (const Uint8 *)part.surface->pixels + y * part.surface->pitch + x * 4;
			assert(SDL_abs(a[3] - b[3]) <= 1);
		}
	}
	take_area(&whole);
	take_area(&part);
	path_destroy(path);
	printf("PASS: %s\n", __func__);
}

static void test_path_stroke(void) {
	const StrokeStyle line = {.width = 4, .trim_end = 1};
	Path *path = path_create();
	path_move_to(path, 10, 10);
	path_line_to(path, 60, 10);
	StrokeStyle style = line;
	assert(is_close((float)stroke_area(path, style), 200, 0.5f));
	style.cap = LINE_CAP_SQUARE;
	assert(is_close((float)stroke_area(path, style), 216, 0.5f));
	style.cap = LINE_CAP_ROUND;
	assert(is_close((float)stroke_area(path, style), 200 + SDL_PI_F * 4, 0.5f));
	style = line;
	style.trim_start = 0.25f;
	style.trim_end = 0.75f;
	assert(is_close((float)stroke_area(path, style), 100, 0.5f));
	style.trim_end = 0.25f;
	assert(stroke_area(path, style) == 0);
	style = line;
	style.dash = 6;
	style.gap = 4;
	assert(is_close((float)stroke_area(path, style), 120, 0.5f)); // 5 段
	style.dash_phase = 3;
	assert(is_close((float)stroke_area(path, style), 120, 0.5f));

	// 直角的三种拐角。
	path_line_to(path, 60, 60);
	style = line;
	assert(is_close((float)stroke_area(path, style), 400, 0.5f));
	style.join = LINE_JOIN_BEVEL;
	assert(is_close((float)stroke_area(path, style), 398, 0.5f));
	style.join = LINE_JOIN_ROUND;
	assert(is_close((float)stroke_area(path, style), 396 + SDL_PI_F, 0.5f));
	// 闭合的方框没有端点，圆环的内侧不会重叠。
	path_clear(path);
	path_add_rect(path, (SDL_FRect){10, 10, 40, 40}, 0);
	assert(is_close((float)stroke_area(path, line), 44 * 44 - 36 * 36, 0.5f));
	path_clear(path);
	path_add_ellipse(path, (SDL_FRect){10, 10, 40, 40});
	style = line;
	style.width = 10;
	assert(is_close((float)stroke_area(path, style), SDL_PI_F * (25 * 25 - 15 * 15), 2.5f));
	// 只有一个点时，圆头显示为圆点。
	path_clear(path);
	path_move_to(path, 20, 20);
	path_line_to(path, 20, 20);
	assert(stroke_area(path, line) == 0);
	style.cap = LINE_CAP_ROUND;
	assert(is_close((float)stroke_area(path, style), SDL_PI_F * 25, 0.8f));
	path_destroy(path);
	printf("PASS: %s\n", __func__);
}

static void test_path_svg(void) {
	// 绝对和相对坐标，省略重复的命令，数字之间没有分隔。
	const char *const squares[] = {
		"M10 10H30V30H10Z", "m10,10h20v20h-20z", "M10 10 30 10 30 30 10 30z", "m10 10 20 0 0 20-20 0z",
		"M10 10L30 10L30 30L10 30", "M1e1 10h2.0E1v20h-20z", "\n M 10 , 10 h 20 v 20 h -20 Z "
	};
	for (size_t i = 0; i < SDL_arraysize(squares); i++) assert(is_close((float)svg_area(squares[i]), 400, 0.5f));
	assert(is_close((float)svg_area("M.5.5h10v10h-10z"), 100, 0.3f));
	// 圆弧：两个半圆组成圆，标志可以连在一起。大弧和小弧合起来也是一个圆。
	assert(is_close((float)svg_area("M10 30a20 20 0 1 0 40 0a20 20 0 1 0-40 0z"), SDL_PI_F * 400, 2.5f));
	assert(is_close((float)svg_area("M10 30a20 20 0 1140 0a20 20 0 11-40 0"), SDL_PI_F * 400, 2.5f));
	double small = svg_area("M20 20A20 20 0 0 1 40 40z"), large = svg_area("M20 20A20 20 0 1 0 40 40z");
	assert(is_close((float)small, SDL_PI_F * 100 - 200, 0.6f) && is_close((float)(small + large), SDL_PI_F * 400, 2.5f));
	assert(is_close((float)svg_area("M0 20a40 20 0 0 1 80 0z"), SDL_PI_F * 40 * 20 / 2, 1.5f));
	assert(is_close((float)svg_area("M0 0A1 1 0 0 1 40 0z"), SDL_PI_F * 200, 1)); // 半径太小时放大
	// S 和 T 使用上一个控制点的对称点。
	assert(is_close((float)svg_area("M0 20C0 0 20 0 20 20S40 40 40 20V60H0z"), (float)svg_area("M0 20C0 0 20 0 20 20C20 40 40 40 40 20V60H0z"), 0.01f));
	assert(is_close((float)svg_area("M0 20Q10 0 20 20T40 20V60H0z"), (float)svg_area("M0 20Q10 0 20 20Q30 40 40 20V60H0z"), 0.01f));
	const char *const invalid[] = {"10 10", "L10 10", "M10", "M10 10 L", "M10 10 X5", "M10 10a5 5 0 2 0 10 10", "M10 10z5 5", "M10 10h--5"};
	for (size_t i = 0; i < SDL_arraysize(invalid); i++) assert(!path_create_svg(invalid[i]));
	Path *empty = path_create_svg("");
	assert(empty && path_get_bounds(empty).w == 0);
	path_destroy(empty);
	printf("PASS: %s\n", __func__);
}

static void test_shape(void) {
	Path *path = path_create_svg("M4 4h16v8h-16z");
	Shape shape;
	shape_init(&shape, path);
	View root;
	init_box(&root, 200, 200);
	view_add_subview(&root, &shape.base);
	view_layout(&root);
	assert(shape.base.width == 20 && shape.base.height == 12);
	shape.view_box = (SDL_FRect){0, 0, 24, 24};
	view_layout(&root);
	assert(shape.base.width == 24 && shape.base.height == 24);
	// 等比例缩放并居中，线宽一起缩放。
	shape.base.sizing_rule_horizontal = shape.base.sizing_rule_vertical = SIZING_RULE_FIXED;
	shape.base.width = 96;
	shape.base.height = 48;
	view_layout(&root);
	SDL_FRect bounds = shape_get_drawn_bounds(&shape);
	assert(bounds.x == 32 && bounds.y == 8 && bounds.w == 32 && bounds.h == 16);
	shape.stroke_color = (SDL_Color){255, 0, 0, 255};
	shape.stroke.width = 1.5f;
	assert(shape_get_drawn_bounds(&shape).x == 32 - 6);

	// 在裁剪范围以外绘制，不需要 GPU 也会生成蒙版。改变颜色和位置时重复使用。
	Renderer r = {0};
	ViewDrawContext ctx = {.renderer = &r, .scale = 2, .opacity = 1, .clip = {-100, -100, 1, 1}, .limit = {-100, -100, 1, 1}};
	bool ok = shape.base.view_class->draw_content(&shape.base, &ctx);
	const SDL_Surface *fill = shape.fill_mask.mask.surface, *stroke = shape.stroke_mask.mask.surface;
	assert(ok && fill && stroke && fill->w == 64 && fill->h == 32 && shape.fill_mask.mask.rect.x == 64 && shape.fill_mask.mask.rect.y == 16);
	shape.fill_color = (SDL_Color){0, 255, 0, 255};
	shape.base.x += 37.3f;
	ok = shape.base.view_class->draw_content(&shape.base, &ctx);
	assert(ok && shape.fill_mask.mask.surface == fill && shape.stroke_mask.mask.surface == stroke);
	shape.stroke.trim_end = 0.5f;
	ok = shape.base.view_class->draw_content(&shape.base, &ctx);
	assert(ok && shape.fill_mask.mask.surface == fill && shape.stroke_mask.key.style.trim_end == 0.5f);
	path_line_to(path, 0, 0);
	ok = shape.base.view_class->draw_content(&shape.base, &ctx);
	assert(ok && shape.fill_mask.mask.rect.x == 48);
	renderer_deinit(&r);
	view_destroy(&root);
	path_destroy(path);
	printf("PASS: %s\n", __func__);
}

// 与着色器相同的公式，返回 0–255。
static void get_gradient_color(const Gradient *g, float u, float v, float out[4]) {
	float dx = g->end.x - g->start.x, dy = g->end.y - g->start.y, x = u - g->start.x, y = v - g->start.y;
	float t = g->type == GRADIENT_CONIC ? (SDL_atan2f(y * 60, x * 120) - SDL_atan2f(dy, dx)) / (2 * SDL_PI_F) // area 为 120 × 60
		: g->type == GRADIENT_RADIAL ? SDL_sqrtf(x * x / (dx * dx) + y * y / (dy * dy)) : (x * dx + y * dy) / (dx * dx + dy * dy);
	if (g->type == GRADIENT_CONIC) t -= SDL_floorf(t);
	for (int i = 0; i < g->stop_count; i++) {
		float from = i ? gradient_get_position(g, i - 1) : 0, to = gradient_get_position(g, i);
		float amount = !i ? 1 : to > from ? SDL_clamp((t - from) / (to - from), 0.0f, 1.0f) : (float)(t >= to);
		const Uint8 color[4] = {g->stops[i].color.r, g->stops[i].color.g, g->stops[i].color.b, g->stops[i].color.a};
		for (int j = 0; j < 4; j++) out[j] = i ? out[j] + (color[j] - out[j]) * amount : color[j];
	}
}

// 三角形正好铺满矩形，每一处的颜色都与视图的背景渐变相同。
static void test_gradient_mesh(void) {
	const SDL_FRect area = {10, 20, 120, 60}, rect = {5, 30, 100, 45};
	const Gradient gradients[] = {
		{.start = {0, 0.2f}, .end = {1, 0.9f}, .stop_count = 2, .stops = {{.color = {255, 0, 0, 255}}, {.color = {0, 0, 255, 40}}}},
		{.start = {0.7f, 0}, .end = {0.3f, 0}, .stop_count = 4, .stops = {
			{{255, 0, 0, 255}, 0.1f}, {{0, 255, 0, 255}, 0.4f}, {{0, 0, 255, 255}, 0.4f}, {{255, 255, 255, 255}, 0.9f}}}, // 0.4 处直接切换
		{.type = GRADIENT_RADIAL, .start = {0.4f, 0.5f}, .end = {0.9f, 1}, .stop_count = 3, .stops = {
			{.color = {255, 255, 0, 255}}, {.color = {255, 0, 80, 200}}, {.color = {0, 0, 0, 0}}}},
		{.type = GRADIENT_RADIAL, .start = {1.4f, -0.5f}, .end = {0.4f, 0.8f}, .stop_count = 2, .stops = {
			{.color = {0, 40, 255, 255}}, {.color = {255, 200, 0, 255}}}}, // 中心在外面
		{.type = GRADIENT_CONIC, .start = {0.5f, 0.5f}, .end = {0.5f, 0}, .stop_count = 3, .stops = {
			{{255, 0, 0, 255}, 0.2f}, {{0, 255, 0, 255}, 0.5f}, {{0, 0, 255, 0}, 0.9f}}},
		{.type = GRADIENT_CONIC, .start = {1.3f, 0.4f}, .end = {2, 0.9f}, .stop_count = 2, .stops = {{.color = {255, 0, 0, 255}}, {.color = {0, 0, 255, 255}}}}
	};
	for (size_t n = 0; n < SDL_arraysize(gradients); n++) {
		GradientMesh result = {0};
		bool ok = gradient_add_mesh(&result, &gradients[n], rect, area, 2);
		const GradientVertex *mesh = result.vertices;
		int count = result.count;
		assert(ok && count && count % 3 == 0);
		float covered = 0;
		for (int i = 0; i < count; i += 3) {
			SDL_FPoint a = mesh[i].pos, b = mesh[i + 1].pos, c = mesh[i + 2].pos;
			float size = SDL_fabsf((b.x - a.x) * (c.y - a.y) - (c.x - a.x) * (b.y - a.y)) / 2;
			covered += size;
			if (size < 0.5f) continue;
			// 三角形的中心，颜色为三个顶点的平均。
			SDL_FPoint middle = {(a.x + b.x + c.x) / 3, (a.y + b.y + c.y) / 3};
			SDL_FColor single = gradient_get_color(&gradients[n], area, middle);
			float expected[4];
			get_gradient_color(&gradients[n], ((a.x + b.x + c.x) / 3 - area.x) / area.w, ((a.y + b.y + c.y) / 3 - area.y) / area.h, expected);
			assert(is_close(single.r * 255, expected[0], 0.1f) && is_close(single.b * 255, expected[2], 0.1f) && is_close(single.a * 255, expected[3], 0.1f));
			const SDL_FColor *x = &mesh[i].color, *y = &mesh[i + 1].color, *z = &mesh[i + 2].color;
			assert(is_close((x->r + y->r + z->r) * 85, expected[0], 0.6f) && is_close((x->g + y->g + z->g) * 85, expected[1], 0.6f));
			assert(is_close((x->b + y->b + z->b) * 85, expected[2], 0.6f) && is_close((x->a + y->a + z->a) * 85, expected[3], 0.6f));
		}
		assert(is_close(covered, rect.w * rect.h, 0.5f));
		SDL_free(result.vertices);
	}
	// 很小的矩形只需要整圈中的一小段，如一个字。
	for (size_t n = 2; n < SDL_arraysize(gradients); n++) {
		GradientMesh result = {0};
		bool ok = gradient_add_mesh(&result, &gradients[n], (SDL_FRect){12, 70, 6, 6}, area, 2);
		assert(ok && result.count && result.count < 300);
		SDL_free(result.vertices);
	}
	const Gradient invalid = {.stop_count = 1};
	assert(!gradient_add_mesh(&(GradientMesh){0}, &invalid, rect, area, 1));
	printf("PASS: %s\n", __func__);
}

static float shown_trim, shown_width;
static SDL_Color shown_color, shown_tint;
static Gradient shown_fill, shown_stroke; // 没有渐变时 stop_count 为 0
static float shown_fill_weights[GRADIENT_TYPE_COUNT];

static bool SDLCALL record_shape(const View *view, ViewDrawContext *ctx) {
	(void)ctx;
	const Shape *shape = TO_VIEW(view, Shape);
	shown_trim = shape->stroke.trim_end;
	shown_width = shape->stroke.width;
	shown_color = shape->stroke_color;
	shown_fill = shape->fill_gradient ? *shape->fill_gradient : (Gradient){0};
	shown_stroke = shape->stroke_gradient ? *shape->stroke_gradient : (Gradient){0};
	animation_get_gradients(view, shape->fill_gradient, shown_fill_weights);
	return true;
}

static bool SDLCALL record_tint(const View *view, ViewDrawContext *ctx) {
	(void)ctx;
	shown_tint = TO_VIEW(view, Image)->tint_color;
	return true;
}

static void test_shape_animation(void) {
	AnimationStage stage;
	stage_init(&stage);
	Shape shape;
	Image image;
	shape_init(&shape, NULL);
	image_init(&image, NULL);
	image.tinted = true;
	override_class(&shape.base)->draw_content = record_shape;
	override_class(&image.base)->draw_content = record_tint;
	View *views[] = {&shape.base, &image.base};
	for (int i = 0; i < 2; i++) {
		views[i]->sizing_rule_horizontal = views[i]->sizing_rule_vertical = SIZING_RULE_FIXED;
		views[i]->width = views[i]->height = 20;
		view_add_subview(&stage.root, views[i]);
	}
	const SDL_Color red = {255, 0, 0, 255}, blue = {0, 0, 255, 255};
	shape.stroke_color = image.tint_color = red;
	shape.stroke.trim_end = 0;
	stage_draw(&stage, 0);
	animation_begin(&stage.root, ANIMATION_LINEAR(1));
	shape.stroke_color = image.tint_color = blue;
	shape.stroke.trim_end = 1;
	shape.stroke.width = 5;
	animation_end();
	stage_draw(&stage, 1);
	stage_draw(&stage, 1.5);
	assert(is_close(shown_trim, 0.5f, 1e-3f) && is_close(shown_width, 3, 1e-3f));
	assert(is_color(shown_color, 140, 83, 162, 255) && is_color(shown_tint, 140, 83, 162, 255));
	stage_draw(&stage, 2.1);
	assert(shown_trim == 1 && shown_tint.b == 255 && !shape.base.internal.animator);
	stage_destroy(&stage);
	printf("PASS: %s\n", __func__);
}

// 填充和描边的渐变各自变化，互不影响，也不影响背景的渐变。
static void test_shape_gradient_animation(void) {
	AnimationStage stage;
	stage_init(&stage);
	Shape shape;
	shape_init(&shape, NULL);
	override_class(&shape.base)->draw_content = record_shape;
	shape.base.sizing_rule_horizontal = shape.base.sizing_rule_vertical = SIZING_RULE_FIXED;
	shape.base.width = shape.base.height = 20;
	view_add_subview(&stage.root, &shape.base);
	const SDL_Color red = {255, 0, 0, 255}, blue = {0, 0, 255, 255};
	const Gradient linear = {.end = {1, 0}, .stop_count = 2, .stops = {{.color = red}, {.color = blue}}};
	const Gradient radial = {.type = GRADIENT_RADIAL, .start = {0.5f, 0.5f}, .end = {1, 1}, .stop_count = 2, .stops = {{.color = blue}, {.color = red}}};
	shape.fill_color = red;
	shape.stroke_gradient = &linear;
	stage_draw(&stage, 0);
	assert(!shown_fill.stop_count && shown_stroke.stop_count == 2);

	// 纯色变为渐变，只有后面的颜色改变。描边没有改变，仍然使用原来的。
	animation_begin(&stage.root, ANIMATION_LINEAR(1));
	shape.fill_gradient = &linear;
	animation_end();
	stage_draw(&stage, 1);
	stage_draw(&stage, 1.5);
	assert(shown_fill.stop_count == GRADIENT_MAX_STOPS && shown_fill.end.x == 1 && shown_fill_weights[GRADIENT_RADIAL] == 0);
	assert(is_color(shown_fill.stops[0].color, 255, 0, 0, 255) && is_color(shown_fill.stops[1].color, 140, 83, 162, 255));
	assert(shown_stroke.stop_count == 2 && shape.fill_gradient == &linear && shape.stroke_gradient == &linear);
	stage_draw(&stage, 2.1);
	assert(shown_fill.stop_count == 2 && !animation_is_active(&shape.base));

	// 线性变为径向，两种按比例混合。描边同时变为没有渐变。
	animation_begin(&stage.root, ANIMATION_LINEAR(1));
	shape.fill_gradient = &radial;
	shape.stroke_gradient = NULL;
	shape.stroke_color = blue;
	animation_end();
	stage_draw(&stage, 3);
	stage_draw(&stage, 3.25);
	assert(is_close(shown_fill_weights[GRADIENT_RADIAL], 0.25f, 1e-3f) && shown_fill.type == GRADIENT_LINEAR && shown_stroke.stop_count == GRADIENT_MAX_STOPS);
	stage_draw(&stage, 3.75);
	assert(is_close(shown_fill_weights[GRADIENT_RADIAL], 0.75f, 1e-3f) && shown_fill.type == GRADIENT_RADIAL && shown_fill.start.x == 0.5f);
	stage_draw(&stage, 4.1);
	assert(shown_fill.stop_count == 2 && shown_fill_weights[GRADIENT_RADIAL] == 1 && !shown_stroke.stop_count && shape.fill_gradient == &radial);
	stage_destroy(&stage);
	printf("PASS: %s\n", __func__);
}
