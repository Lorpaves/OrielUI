#pragma once
#include "Foundation/math.h"
#include "test_wide_color.h"

// 不打开窗口，直接检查画出来的像素。没有显卡的机器上跳过，返回 NULL。
static Renderer *create_offscreen(void) {
	SDL_SetHint(SDL_HINT_MAC_BACKGROUND_APP, "1"); // 不出现在程序坞，也不抢走焦点
	static const char *const drivers[] = {NULL, "offscreen"}; // 没有桌面时用 offscreen
	for (size_t i = 0; i < SDL_arraysize(drivers); i++) {
		SDL_SetHint(SDL_HINT_VIDEO_DRIVER, drivers[i]);
		if (!SDL_InitSubSystem(SDL_INIT_VIDEO)) continue;
		Renderer *r = renderer_create();
		if (renderer_init(r, NULL)) return r;
		renderer_destory(r);
		SDL_QuitSubSystem(SDL_INIT_VIDEO);
	}
	SDL_ResetHint(SDL_HINT_VIDEO_DRIVER);
	SDL_ResetHint(SDL_HINT_MAC_BACKGROUND_APP);
	return NULL;
}

static void destroy_offscreen(Renderer *r) {
	renderer_destory(r);
	SDL_QuitSubSystem(SDL_INIT_VIDEO);
	SDL_ResetHint(SDL_HINT_VIDEO_DRIVER);
	SDL_ResetHint(SDL_HINT_MAC_BACKGROUND_APP);
}

static SDL_FColor get_pixel(const SDL_Surface *surface, int x, int y) {
	const Uint8 *row = (const Uint8 *)surface->pixels + (size_t)y * (size_t)surface->pitch;
	if (surface->format == SDL_PIXELFORMAT_RGBA64_FLOAT) {
		const Uint16 *half = (const Uint16 *)row + x * 4;
		return (SDL_FColor){half_to_float(half[0]), half_to_float(half[1]), half_to_float(half[2]), half_to_float(half[3])};
	}
	assert(surface->format == SDL_PIXELFORMAT_RGBA32);
	row += x * 4;
	return (SDL_FColor){row[0] / 255.0f, row[1] / 255.0f, row[2] / 255.0f, row[3] / 255.0f};
}

// 数值为 0–255，可以相差 1。
static bool pixel_is(const SDL_Surface *surface, int x, int y, float r, float g, float b, float a) {
	SDL_FColor color = get_pixel(surface, x, y);
	const float limit = 1.01f / 255;
	return is_close(color.a, a / 255, limit) && (a == 0 || (is_close(color.r, r / 255, limit) && is_close(color.g, g / 255, limit) && is_close(color.b, b / 255, limit)));
}

static bool same_pixels(const SDL_Surface *a, const SDL_Surface *b) {
	if (a->w != b->w || a->h != b->h || a->format != b->format) return false;
	size_t size = (size_t)a->w * SDL_BYTESPERPIXEL(a->format);
	for (int y = 0; y < a->h; y++) {
		if (SDL_memcmp((Uint8 *)a->pixels + y * a->pitch, (Uint8 *)b->pixels + y * b->pitch, size)) return false;
	}
	return true;
}

static void test_capture_pixels(void) {
	Renderer *r = create_offscreen();
	if (!r) {
		printf("SKIP: %s，没有可用的显卡\n", __func__);
		return;
	}
	const SDL_Color red = {255, 0, 0, 255}, blue = {0, 0, 255, 255}, faint = {200, 100, 50, 128};
	View root, card, inner, clear;
	init_box(&root, 300, 200);
	root.padding = (EdgeInset){.top = 30, .left = 40};
	init_box(&card, 40, 20);
	card.background = background_color(red);
	card.axis = AXIS_HORIZONTAL;
	init_box(&inner, 10, 20);
	inner.background = background_color(blue);
	init_box(&clear, 10, 20);
	clear.background = background_color(faint);
	view_add_subview(&root, &card);
	view_add_subview(&card, &inner);
	view_add_subview(&card, &clear);
	view_layout(&root);
	assert(card.x == 40 && card.y == 30);

	// 只有 card 的范围，按倍数重新画。
	SDL_Surface *image = view_cache_display(&card, r, 2);
	assert(image && image->w == 80 && image->h == 40 && image->format == SDL_PIXELFORMAT_RGBA32);
	assert(pixel_is(image, 0, 0, 0, 0, 255, 255) && pixel_is(image, 19, 39, 0, 0, 255, 255) && pixel_is(image, 40, 0, 255, 0, 0, 255) && pixel_is(image, 79, 39, 255, 0, 0, 255));
	SDL_DestroySurface(image);
	image = view_cache_display(&card, r, 0); // 没有窗口时为 1 倍
	assert(image && image->w == 40 && image->h == 20);
	SDL_DestroySurface(image);
	image = view_cache_display(&card, r, 1.5f);
	assert(image && image->w == 60 && image->h == 30 && pixel_is(image, 59, 29, 255, 0, 0, 255));
	SDL_DestroySurface(image);

	// 没有内容的地方是透明的，半透明的颜色不变。圆角外面也是透明的。
	card.background = background_color((SDL_Color){0});
	image = view_cache_display(&card, r, 2);
	assert(pixel_is(image, 0, 0, 0, 0, 255, 255) && pixel_is(image, 30, 20, 200, 100, 50, 128) && pixel_is(image, 60, 20, 0, 0, 0, 0));
	SDL_DestroySurface(image);
	inner.hidden = clear.hidden = true;
	card.background = background_color(red);
	card.corner_radius = (CornerRadii){10, 10, 10, 10};
	image = view_cache_display(&card, r, 2);
	assert(pixel_is(image, 0, 0, 0, 0, 0, 0) && pixel_is(image, 79, 39, 0, 0, 0, 0) && pixel_is(image, 40, 20, 255, 0, 0, 255));
	bool smooth = false; // 边缘是半透明的红色，不会发黑
	for (int x = 0; x < 20; x++) {
		SDL_FColor color = get_pixel(image, x, 2);
		if (color.a <= 0.1f || color.a >= 0.9f) continue;
		smooth = true;
		assert(color.r > 0.97f && color.g < 0.01f);
	}
	assert(smooth);
	SDL_DestroySurface(image);

	// 自己的 hidden、opacity 和 transform 不起作用，之后都恢复原样。子视图的照常。
	inner.hidden = false;
	inner.opacity = 0.5f;
	card.corner_radius = (CornerRadii){0};
	root.hidden = card.hidden = true;
	card.opacity = 0.25f;
	card.blend_mode = BLEND_MODE_MULTIPLY;
	card.transform.rotation = 1;
	card.transform.translation = (SDL_FPoint){500, 500};
	View before = card;
	image = view_cache_display(&card, r, 1);
	assert(image && pixel_is(image, 5, 10, 128, 0, 128, 255) && pixel_is(image, 30, 10, 255, 0, 0, 255));
	assert(card.hidden && card.opacity == 0.25f && card.blend_mode == BLEND_MODE_MULTIPLY && card.parent == &root);
	assert(SDL_memcmp(&card.transform, &before.transform, sizeof card.transform) == 0);
	SDL_DestroySurface(image);

	// 可以比视图大，也可以只取一部分。
	image = view_cache_display_in_rect(&card, (SDL_FRect){card.x - 6, card.y - 4, 50, 30}, r, 1);
	assert(image && image->w == 50 && image->h == 30 && pixel_is(image, 5, 3, 0, 0, 0, 0) && pixel_is(image, 45, 10, 255, 0, 0, 255) && pixel_is(image, 46, 10, 0, 0, 0, 0) && pixel_is(image, 30, 24, 0, 0, 0, 0));
	SDL_DestroySurface(image);
	image = view_cache_display_in_rect(&card, (SDL_FRect){card.x + 8, card.y, 4, 4}, r, 1);
	assert(image && image->w == 4 && pixel_is(image, 1, 0, 128, 0, 128, 255) && pixel_is(image, 2, 0, 255, 0, 0, 255));
	SDL_DestroySurface(image);

	// 没有添加到窗口中的视图，可以很大。
	View poster;
	init_box(&poster, 5000, 100);
	poster.background = background_color(blue);
	view_layout(&poster);
	image = view_cache_display(&poster, r, 1);
	assert(image && image->w == 5000 && pixel_is(image, 4999, 99, 0, 0, 255, 255));
	SDL_DestroySurface(image);

	// 出错时返回 NULL，之后仍然可以使用。
	image = view_cache_display(&poster, r, 4);
	assert(!image && SDL_strstr(SDL_GetError(), "16384"));
	image = view_cache_display_in_rect(&poster, (SDL_FRect){0, 0, 0, 10}, r, 1);
	assert(!image);
	image = view_cache_display(NULL, r, 1);
	assert(!image);
	image = view_cache_display(&poster, NULL, 1);
	assert(!image && view_is_drawing_to_screen());
	image = view_cache_display(&poster, r, 0.5f);
	assert(image && image->w == 2500);
	SDL_DestroySurface(image);
	view_destroy(&poster);
	view_destroy(&root);
	destroy_offscreen(r);
	printf("PASS: %s\n", __func__);
}

static bool drew_to_screen;

static bool SDLCALL record_screen(const View *view, ViewDrawContext *ctx) {
	(void)view;
	(void)ctx;
	drew_to_screen = view_is_drawing_to_screen();
	return true;
}

// 不改变窗口中正在显示的内容，也不推进动画。
static void test_capture_state(void) {
	Renderer *r = create_offscreen();
	if (!r) {
		printf("SKIP: %s，没有可用的显卡\n", __func__);
		return;
	}
	View root, box, probe;
	TextField field;
	init_box(&root, 200, 100);
	init_box(&box, 20, 20);
	box.background = background_color((SDL_Color){0, 0, 255, 255});
	init_box(&probe, 1, 1);
	override_class(&probe)->draw_content = record_screen;
	text_field_init(&field, "");
	view_add_subview(&root, &box);
	view_add_subview(&root, &probe);
	view_add_subview(&root, &field.base);
	view_layout(&root);

	// 焦点框和光标只在窗口中显示。
	SDL_Surface *before = view_cache_display(&root, r, 1);
	assert(before && !drew_to_screen);
	view_become_first_responder(&field.base);
	view_prepare_draw(&root, r);
	assert(drew_to_screen && r->text_input.wanted);
	Uint32 commands = r->list.command_count, views = r->list.view_count;
	const ViewInstance *data = r->views;
	ViewInstance first = data[0];
	SDL_Surface *after = view_cache_display(&root, r, 1);
	assert(after && same_pixels(before, after) && !drew_to_screen);
	assert(r->list.command_count == commands && r->list.view_count == views && r->views == data && SDL_memcmp(&first, data, sizeof first) == 0 && r->text_input.wanted);
	SDL_DestroySurface(before);
	SDL_DestroySurface(after);

	// 动画途中为现在看到的位置，存图之后继续播放。
	mask_draw(&root, r, 0);
	animation_begin(&root, ANIMATION_LINEAR(1));
	box.transform.translation.x = 100;
	animation_end();
	mask_draw(&root, r, 1);
	mask_draw(&root, r, 1.5);
	float x = box.x;
	for (int i = 0; i < 3; i++) {
		SDL_Surface *image = view_cache_display(&root, r, 1);
		int left = (int)x + 50, y = (int)box.y + 10; // 一半的位置
		assert(image && pixel_is(image, left - 2, y, 255, 255, 255, 255) && pixel_is(image, left + 2, y, 0, 0, 255, 255) && pixel_is(image, left + 18, y, 0, 0, 255, 255) && pixel_is(image, left + 22, y, 255, 255, 255, 255));
		assert(r->animating && box.internal.animator && box.transform.translation.x == 100);
		SDL_DestroySurface(image);
	}
	// 自己正在移动时，图片中仍在原来的地方。
	animation_begin(&root, ANIMATION_LINEAR(1));
	box.transform.translation.x = 0;
	root.padding.left = 60;
	animation_end();
	view_layout(&root);
	mask_draw(&root, r, 2);
	mask_draw(&root, r, 2.25);
	SDL_Surface *image = view_cache_display(&box, r, 1);
	assert(image && image->w == 20 && pixel_is(image, 0, 0, 0, 0, 255, 255) && pixel_is(image, 19, 19, 0, 0, 255, 255));
	SDL_DestroySurface(image);

	// 还没有显示过的视图，存成图片之后第一次出现时仍然有动画。
	View late;
	init_box(&late, 10, 10);
	view_add_subview(&root, &late);
	view_layout(&root);
	image = view_cache_display(&root, r, 1);
	assert(image && !late.internal.displayed);
	SDL_DestroySurface(image);
	view_destroy(&root);
	destroy_offscreen(r);
	printf("PASS: %s\n", __func__);
}

// 表格只生成看得见的行，存图不会改变它们。
static void test_capture_table(void) {
	Renderer *r = create_offscreen();
	if (!r) {
		printf("SKIP: %s，没有可用的显卡\n", __func__);
		return;
	}
	TableStage stage;
	table_stage_init(&stage, 1000);
	View *table = &stage.table.base;
	table_stage_draw(&stage);
	scroll_view_scroll_to(&stage.table.scroll, 0, 500);
	table_stage_draw(&stage);
	View *rows[32];
	SDL_FRect frames[32];
	int count = 0, created = stage.created;
	for (View *row = table->first_child; row && count < 32; row = row->next_sibling) {
		rows[count] = row;
		frames[count++] = (SDL_FRect){row->x, row->y, row->width, row->height};
	}
	assert(count >= 5);
	for (int i = 0; i < 3; i++) {
		SDL_Surface *image = view_cache_display(table, r, 1.0f + (float)i);
		assert(image && image->w == 200 * (i + 1) && image->h == 100 * (i + 1));
		SDL_DestroySurface(image);
	}
	int same = 0;
	for (View *row = table->first_child; row; row = row->next_sibling, same++) {
		SDL_FRect frame = {row->x, row->y, row->width, row->height};
		assert(same < count && rows[same] == row && SDL_memcmp(&frame, &frames[same], sizeof frame) == 0);
	}
	assert(same == count && stage.created == created);
	table_stage_destroy(&stage);
	destroy_offscreen(r);
	printf("PASS: %s\n", __func__);
}

// 不用模糊的液态玻璃铺满整个画布，折射会取到画布以外。底色是均匀的灰色，所以任何位置都不应该明显变暗。
static void test_capture_glass(void) {
	Renderer *r = create_offscreen();
	if (!r) {
		printf("SKIP: %s，没有可用的显卡\n", __func__);
		return;
	}
	View root, glass;
	init_box(&root, 61, 41);
	init_box(&glass, 61, 41);
	root.background = background_color((SDL_Color){180, 180, 180, 255});
	root.appearance = APPEARANCE_LIGHT;
	glass.corner_radius = (CornerRadii){20, 20, 20, 20};
	view_add_subview(&root, &glass);
	view_layout(&root);
	const GlassStyle styles[] = {GLASS_STYLE_LENS, GLASS_STYLE_CLEAR};
	for (size_t i = 0; i < SDL_arraysize(styles); i++) {
		const GlassEffect effect = {.style = styles[i]};
		glass.background = background_glass(&effect);
		for (int scale = 1; scale <= 3; scale++) { // 3 倍时宽和高为奇数
			SDL_Surface *image = view_cache_display(&root, r, (float)scale);
			assert(image && image->w == 61 * scale && image->h == 41 * scale);
			for (int y = 0; y < image->h; y++) {
				for (int x = 0; x < image->w; x++) assert(get_pixel(image, x, y).r * 255 > 85); // 圆角外面有暗边
			}
			SDL_DestroySurface(image);
		}
	}
	view_destroy(&root);
	destroy_offscreen(r);
	printf("PASS: %s\n", __func__);
}

// 紧贴着玻璃外面的一圈暗边。数值由系统的 KeyFillHighlight 的算法得到，与实际画出的相同。
static void test_capture_glass_rim(void) {
	Renderer *r = create_offscreen();
	if (!r) {
		printf("SKIP: %s，没有可用的显卡\n", __func__);
		return;
	}
	const struct { GlassStyle style; bool dark; int width; float side, top; } cases[] = {
		{GLASS_STYLE_CLEAR, false, 1, 64, 128}, {GLASS_STYLE_LENS, false, 2, 51, 77}, {GLASS_STYLE_REGULAR, false, 1, 64, 108}, {GLASS_STYLE_REGULAR, true, 1, 64, 128}
	};
	View root, glass;
	init_box(&root, 100, 80);
	root.background = background_color((SDL_Color){128, 128, 128, 255});
	root.padding = (EdgeInset){20, 20, 20, 20};
	init_box(&glass, 60, 40);
	glass.corner_radius = (CornerRadii){10, 10, 10, 10};
	view_add_subview(&root, &glass);
	view_layout(&root);
	for (size_t i = 0; i < SDL_arraysize(cases); i++) {
		const GlassEffect effect = {.style = cases[i].style};
		const int width = cases[i].width;
		root.appearance = cases[i].dark ? APPEARANCE_DARK : APPEARANCE_LIGHT;
		glass.background = background_glass(&effect);
		glass.shadow = (Shadow){.color = {0, 0, 0, 255}, .radius = 0.01f, .opacity = 0.001f}; // 不画自带的阴影
		SDL_Surface *image = view_cache_display(&root, r, 2);
		assert(image);
		const float left = get_pixel(image, 39, 80).r * 255, right = get_pixel(image, 160, 80).r * 255, top = get_pixel(image, 100, 39).r * 255, bottom = get_pixel(image, 100, 120).r * 255;
		assert(is_close(left, cases[i].side, 2.5f) && is_close(right, left, 1.5f) && is_close(top, cases[i].top, 2.5f) && is_close(bottom, top, 1.5f));
		assert(pixel_is(image, 39 - width, 80, 128, 128, 128, 255) && pixel_is(image, 100, 39 - width, 128, 128, 128, 255)); // 再往外没有
		SDL_DestroySurface(image);
	}
	view_destroy(&root);
	destroy_offscreen(r);
	printf("PASS: %s\n", __func__);
}

static void test_capture_effects(void) {
	Renderer *r = create_offscreen();
	if (!r) {
		printf("SKIP: %s，没有可用的显卡\n", __func__);
		return;
	}
	View root, box;
	init_box(&root, 60, 60);
	root.background = background_color((SDL_Color){0});
	root.alignment_x = root.alignment_y = 0.5f;
	init_box(&box, 20, 20);
	view_add_subview(&root, &box);
	view_layout(&root);

	// 广色域的颜色保存为浮点，数值与颜色相同。
	box.background = background_color(color_create_display_p3(1, 0, 0, 1));
	SDL_Surface *image = view_cache_display(&root, r, 1);
	assert(image && image->format == SDL_PIXELFORMAT_RGBA64_FLOAT && SDL_GetSurfaceColorspace(image) == SDL_COLORSPACE_SRGB);
	assert(components_are(get_pixel(image, 30, 30), 1.0931f, -0.2268f, -0.1501f, 1) && get_pixel(image, 5, 5).a == 0);
	assert(SDL_GetFloatProperty(SDL_GetSurfaceProperties(image), SDL_PROP_SURFACE_HDR_HEADROOM_FLOAT, 0) == 1);

	// 可以直接交给 Image，再存一次得到相同的图片。
	Image shown;
	image_init(&shown, NULL);
	shown.surface = image;
	view_layout(&shown.base);
	SDL_Surface *again = view_cache_display(&shown.base, r, 1);
	assert(again && again->w == 60 && again->format == image->format && components_are(get_pixel(again, 30, 30), 1.0931f, -0.2268f, -0.1501f, 1) && get_pixel(again, 5, 5).a == 0);
	SDL_DestroySurface(again);

	// HDR 图片保留原来的亮度，不受屏幕限制。
	SDL_Surface *bright = SDL_CreateSurface(4, 4, SDL_PIXELFORMAT_RGBA64_FLOAT);
	for (int i = 0; i < 16; i++) {
		Uint16 *pixel = (Uint16 *)((Uint8 *)bright->pixels + i / 4 * bright->pitch) + i % 4 * 4;
		pixel[0] = pixel[1] = pixel[2] = half_from_float(3);
		pixel[3] = HALF_ONE;
	}
	SDL_SetSurfaceColorspace(bright, SDL_COLORSPACE_SRGB);
	SDL_SetFloatProperty(SDL_GetSurfaceProperties(bright), SDL_PROP_SURFACE_HDR_HEADROOM_FLOAT, 12);
	SDL_DestroySurface(shown.surface);
	shown.surface = bright;
	view_layout(&shown.base);
	image = view_cache_display(&shown.base, r, 1);
	assert(image && is_close(get_pixel(image, 2, 2).r, 3, 0.01f) && SDL_GetFloatProperty(SDL_GetSurfaceProperties(image), SDL_PROP_SURFACE_HDR_HEADROOM_FLOAT, 0) == 12);
	SDL_DestroySurface(image);
	view_destroy(&shown.base);

	// 之后又回到普通的颜色。阴影、模糊和半透明的组画在透明的底色上。
	box.background = background_color((SDL_Color){0, 200, 0, 255});
	box.shadow = (Shadow){.color = {0, 0, 0, 255}, .radius = 10, .opacity = 1};
	root.blur_radius = 2;
	image = view_cache_display(&root, r, 1);
	assert(image && image->format == SDL_PIXELFORMAT_RGBA32 && pixel_is(image, 30, 30, 0, 200, 0, 255));
	SDL_FColor shadow = get_pixel(image, 30, 14);
	assert(shadow.a > 0.05f && shadow.a < 0.95f && shadow.g < 0.2f && get_pixel(image, 0, 0).a < 0.02f);
	SDL_DestroySurface(image);

	// 毛玻璃只能透出图片里面的内容。
	View panel, stripe;
	init_box(&panel, 60, 60);
	init_box(&stripe, 60, 60);
	stripe.background = background_color((SDL_Color){255, 0, 0, 255});
	stripe.axis = AXIS_VERTICAL;
	view_add_subview(&panel, &stripe);
	GlassEffectView glass;
	glass_effect_view_init(&glass);
	glass.base.sizing_rule_horizontal = glass.base.sizing_rule_vertical = SIZING_RULE_FIXED;
	glass.base.width = glass.base.height = 40;
	view_add_subview(&stripe, &glass.base);
	view_layout(&panel);
	image = view_cache_display(&panel, r, 2);
	assert(image && pixel_is(image, 110, 110, 255, 0, 0, 255) && get_pixel(image, 40, 40).a > 0.99f && get_pixel(image, 40, 40).r > get_pixel(image, 40, 40).g);
	SDL_DestroySurface(image);
	view_destroy(&panel);
	view_destroy(&root);
	destroy_offscreen(r);
	printf("PASS: %s\n", __func__);
}
