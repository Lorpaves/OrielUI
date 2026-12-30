#pragma once
#include "Foundation/math.h"
#include "Graphics/ImageLoader.h"
#include "Graphics/SystemColor.h"
#include "test_transform.h"

static bool components_are(SDL_FColor color, float r, float g, float b, float a) {
	return is_close(color.r, r, 1e-3f) && is_close(color.g, g, 1e-3f) && is_close(color.b, b, 1e-3f) && is_close(color.a, a, 1e-3f);
}

static void test_display_p3(void) {
	// 数值由 NSColor 的 colorWithDisplayP3Red:green:blue:alpha: 换成 extendedSRGBColorSpace 得到。
	const struct { float p3[3], srgb[3]; } known[] = {
		{{1, 0, 0}, {1.093091f, -0.226840f, -0.150080f}}, {{0, 1, 0}, {-0.511642f, 1.018272f, -0.310624f}}, {{0, 0, 1}, {-0.000352f, 0.000277f, 1.042006f}},
		{{0.2f, 0.5f, 0.8f}, {-0.083250f, 0.508153f, 0.824205f}}, {{1, 0.5f, 0}, {1.074066f, 0.462494f, -0.210438f}}
	};
	for (size_t i = 0; i < SDL_arraysize(known); i++) {
		SDL_Color color = color_create_display_p3(known[i].p3[0], known[i].p3[1], known[i].p3[2], 0.5f), same = color_create_display_p3(known[i].p3[0], known[i].p3[1], known[i].p3[2], 0.5f);
		SDL_FColor components = color_get_components(color, false);
		assert(color.a && color_is_dynamic(color) && color_is_wide(components) && SDL_memcmp(&color, &same, sizeof color) == 0);
		assert(components_are(components, known[i].srgb[0], known[i].srgb[1], known[i].srgb[2], 0.5f) && components_are(color_get_components(color, true), components.r, components.g, components.b, 0.5f));
	}
	// 没有超出 sRGB 时就是普通的颜色，范围以外的数值会截断。
	SDL_Color white = color_create_display_p3(1, 1, 1, 1), gray = color_create_display_p3(0.5f, 0.5f, 0.5f, 1), over = color_create_display_p3(1.5f, -1, 0, 1);
	assert(!color_is_dynamic(white) && white.r == 255 && white.b == 255 && !color_is_dynamic(gray) && gray.g == 128);
	assert(components_are(color_get_components(over, false), 1.0931f, -0.2268f, -0.1501f, 1));

	// 换成普通的颜色时丢掉范围以外的部分，改变不透明度时保留。
	SDL_Color red = color_create_display_p3(1, 0, 0, 1), resolved = color_resolve(red, false), faint = color_with_alpha(red, 0.2f);
	assert(resolved.r == 255 && resolved.g == 0 && resolved.b == 0 && resolved.a == 255);
	assert(components_are(color_get_components(faint, false), 1.0931f, -0.2268f, -0.1501f, 0.2f));
	// 可以作为动态颜色的一种。固定下来之后不再随外观变化，仍然是广色域。
	SDL_Color dynamic = color_create_dynamic((SDL_Color){10, 20, 30, 255}, red), fixed = color_get_fixed(dynamic, true);
	assert(color_resolve(dynamic, false).g == 20 && color_is_wide(color_get_components(dynamic, true)) && !color_is_wide(color_get_components(dynamic, false)));
	assert(color_is_wide(color_get_components(fixed, false)) && !color_is_dynamic(color_get_fixed(dynamic, false)) && color_get_fixed(dynamic, false).b == 30);
	printf("PASS: %s\n", __func__);
}

// 用完编号之后仍然能显示，只是不再是广色域。放在最后运行，会占满编号。
static void test_color_capacity(void) {
	int wide = 0, plain = 0;
	for (int i = 0; i < 1200; i++) {
		SDL_Color color = color_create_display_p3(1, (float)i / 12000, 0, 1);
		if (color_is_dynamic(color)) wide++;
		else plain++, assert(color.r == 255 && color.a == 255);
	}
	assert(wide > 900 && wide <= 1024 && plain == 1200 - wide);
	SDL_Color light = {1, 2, 3, 255}, dynamic = color_create_dynamic(light, (SDL_Color){4, 5, 6, 255});
	assert(!color_is_dynamic(dynamic) && dynamic.b == 3);
	printf("PASS: %s\n", __func__);
}

static SDL_FColor shown_wide;

static bool SDLCALL record_wide(const View *view, ViewDrawContext *ctx) {
	shown_wide = color_get_components(view->background.color, ctx->dark);
	return true;
}

static void test_wide_drawing(void) {
	Renderer *r = renderer_create();
	View root, box;
	init_box(&root, 200, 200);
	init_box(&box, 100, 100);
	override_class(&box)->draw_content = record_wide;
	view_add_subview(&root, &box);
	view_layout(&root);
	bool ok = view_prepare_draw(&root, r);
	assert(ok && !r->list.has_deep_color); // 都是普通颜色时不需要浮点输出
	const SDL_Color red = color_create_display_p3(1, 0, 0, 1), green = color_create_display_p3(0, 1, 0, 1);
	box.background = background_color(red);
	ok = view_prepare_draw(&root, r);
	assert(ok && r->list.has_deep_color && is_close(r->views[1].color[0], 1.0931f, 1e-3f) && is_close(r->views[1].color[1], -0.2268f, 1e-3f));
	box.opacity = 0; // 看不见的不算
	ok = view_prepare_draw(&root, r);
	assert(ok && !r->list.has_deep_color);
	box.opacity = 1;
	const Gradient gradient = {.end = {1, 0}, .stop_count = 2, .stops = {{.color = {255, 255, 255, 255}}, {.color = red}}};
	box.background = background_gradient(&gradient);
	ok = view_prepare_draw(&root, r);
	assert(ok && r->list.has_deep_color && r->list.gradients[0].wide && is_close(r->list.gradients[0].colors[1][0], 1, 1e-3f) && is_close(r->list.gradients[0].colors[1][1], 0, 1e-3f));
	SDL_FColor middle = gradient_get_color(&gradient, (SDL_FRect){0, 0, 100, 100}, (SDL_FPoint){50, 0});
	SDL_FColor half = color_get_components(color_create_display_p3(1, 0.5f, 0.5f, 1), false); // 与系统相同，在 P3 中插值
	assert(components_are(middle, half.r, half.g, half.b, 1));
	// 切成三角形之后，每个顶点的颜色相同。
	GradientMesh mesh = {0};
	ok = gradient_add_mesh(&mesh, &gradient, (SDL_FRect){0, 0, 100, 20}, (SDL_FRect){0, 0, 100, 20}, 2);
	assert(ok && mesh.count > 60);
	for (int i = 0; i < mesh.count; i++) {
		SDL_FColor exact = gradient_get_color(&gradient, (SDL_FRect){0, 0, 100, 20}, mesh.vertices[i].pos);
		assert(components_are(mesh.vertices[i].color, exact.r, exact.g, exact.b, 1));
	}
	SDL_free(mesh.vertices);

	// 途中的颜色也可以超出 sRGB，结束后不占用编号。
	box.background = background_color(red);
	mask_draw(&root, r, 0);
	animation_begin(&root, ANIMATION_LINEAR(1));
	box.background = background_color(green);
	animation_end();
	mask_draw(&root, r, 1);
	assert(components_are(shown_wide, 1.0931f, -0.2268f, -0.1501f, 1));
	mask_draw(&root, r, 1.02);
	assert(color_is_wide(shown_wide) && shown_wide.r < 1.0931f && SDL_memcmp(&box.background.color, &green, sizeof green) == 0);
	mask_draw(&root, r, 1.98);
	assert(color_is_wide(shown_wide) && shown_wide.r < 0 && r->list.has_deep_color);
	mask_draw(&root, r, 3);
	assert(components_are(shown_wide, -0.5116f, 1.0183f, -0.3106f, 1) && !box.internal.animator);
	view_destroy(&root);
	renderer_destory(r);
	printf("PASS: %s\n", __func__);
}

// 两个像素的 PNG，带有 Display P3 的色彩配置，依次为纯红和灰色。
static const Uint8 wide_png[] = {
	137,80,78,71,13,10,26,10,0,0,0,13,73,72,68,82,0,0,0,2,0,0,0,1,8,2,0,0,0,123,64,232,
	221,0,0,1,99,105,67,67,80,107,67,71,67,111,108,111,114,83,112,97,99,101,68,105,115,112,108,97,121,80,51,0,
	0,40,145,125,144,177,75,195,80,16,198,191,86,165,160,117,16,29,28,28,50,137,67,148,146,10,186,56,180,21,68,113,
	8,85,193,234,148,190,166,169,144,198,71,146,34,5,55,255,129,130,255,129,10,206,110,22,135,58,58,56,8,162,147,232,
	230,228,164,224,162,229,121,47,137,164,34,122,143,227,126,124,239,187,227,56,32,57,110,112,110,247,3,168,59,190,91,92,
	202,43,155,165,45,37,245,140,4,189,32,12,230,241,156,174,175,74,254,174,63,227,253,62,244,222,78,203,89,191,255,255,
	141,193,138,233,49,170,159,148,25,198,93,31,72,168,196,250,158,207,37,239,19,143,185,180,20,113,75,178,21,242,137,228,
	114,200,231,129,103,189,88,32,190,38,86,88,205,168,16,191,16,171,229,30,221,234,225,186,221,96,209,14,114,251,180,233,
	108,172,201,57,148,19,88,196,14,60,112,216,48,208,132,2,29,217,63,252,179,129,191,128,93,114,55,225,82,159,133,26,
	124,234,201,145,34,39,152,196,203,112,192,48,3,149,88,67,134,82,147,119,142,238,119,23,221,79,141,181,131,39,96,161,
	35,132,184,136,181,149,14,112,54,71,39,107,199,218,212,60,48,50,4,92,181,185,225,26,129,212,71,153,172,86,129,215,
	83,96,184,4,140,222,80,207,182,87,205,106,225,246,233,60,48,240,40,196,219,36,144,58,4,186,45,33,62,142,132,232,
	30,83,243,3,112,233,124,1,3,167,98,19,164,150,14,91,0,0,0,4,99,73,67,80,12,13,0,1,110,3,227,239,
	0,0,0,56,101,88,73,102,77,77,0,42,0,0,0,8,0,1,135,105,0,4,0,0,0,1,0,0,0,26,0,0,
	0,0,0,2,160,2,0,4,0,0,0,1,0,0,0,2,160,3,0,4,0,0,0,1,0,0,0,1,0,0,0,0,
	137,112,228,64,0,0,0,15,73,68,65,84,8,29,99,252,207,192,208,216,208,0,0,9,11,2,130,178,158,121,58,0,
	0,0,0,73,69,78,68,174,66,96,130,
};

static void test_wide_image(void) {
	LoadedImage image;
	bool ok = image_load_memory(wide_png, sizeof wide_png, 0, &image);
	assert(ok && image.width == 2 && image.height == 1);
#ifdef SDL_PLATFORM_APPLE
	// 其他系统还不能读取色彩配置，按 sRGB 显示。
	const Uint16 *pixels = image.surface->pixels;
	assert(image.surface->format == SDL_PIXELFORMAT_RGBA64_FLOAT);
	assert(is_close(half_to_float(pixels[0]), 1.0931f, 2e-3f) && is_close(half_to_float(pixels[1]), -0.2268f, 2e-3f) && is_close(half_to_float(pixels[2]), -0.1501f, 2e-3f));
	assert(is_close(half_to_float(pixels[4]), 128 / 255.0f, 2e-3f));
	assert(SDL_GetFloatProperty(SDL_GetSurfaceProperties(image.surface), SDL_PROP_SURFACE_HDR_HEADROOM_FLOAT, 0) == 1); // 更鲜艳，不是更亮
#endif
	SDL_DestroySurface(image.surface);
	printf("PASS: %s\n", __func__);
}
