#pragma once
#include "Text/Font.h"
#include "Text/FontFile.h"
#include "Platform/SystemText.h"
#include <assert.h>
#include <stdio.h>

// 测试分行时使用的英文字体，不带中文和 emoji 的回退字体。需要先 TTF_Init。
static TTF_Font *open_test_font(float size) {
	SystemFont found;
#ifdef SDL_PLATFORM_APPLE
	int order = 1; // Helvetica
#else
	int order = 0;
#endif
	if (!system_text_get_font(SYSTEM_FONT_INTERFACE, FONT_WEIGHT_REGULAR, order, &found)) return NULL;
	return TTF_OpenFont(found.path, size);
}

static double get_ink(TTF_Font *font, const char *text) {
	SDL_Surface *surface = TTF_RenderText_Blended(font, text, 0, (SDL_Color){0, 0, 0, 255});
	assert(surface);
	double ink = 0;
	for (int y = 0; y < surface->h; y++) {
		for (int x = 0; x < surface->w; x++) {
			Uint8 r, g, b, a;
			SDL_ReadSurfacePixel(surface, x, y, &r, &g, &b, &a);
			ink += a / 255.0;
		}
	}
	SDL_DestroySurface(surface);
	return ink;
}

// 中文的粗细需要真正有效，粗体比常规体粗，细体不会更粗。
static void test_chinese_weights(void) {
	const char *text = "永字八法中文粗细";
	const FontWeight weights[3] = {FONT_WEIGHT_LIGHT, FONT_WEIGHT_REGULAR, FONT_WEIGHT_BOLD};
	double ink[3];
	for (int i = 0; i < 3; i++) {
		TTF_Font *font = font_manager_get_font(64, weights[i]);
		const FontSet *set = font_manager_find_set(font);
		assert(set);
		if (!set->fallbacks[0]) {
			printf("SKIP: no Chinese font\n");
			return;
		}
		ink[i] = get_ink(set->fallbacks[0], text);
	}
	assert(ink[0] > 0 && ink[0] <= ink[1] * 1.01);
#ifdef SDL_PLATFORM_APPLE
	assert(ink[2] > ink[1] * 1.2);
#endif
	// 按名称查找字体，不需要逐个打开。
	SystemFont found;
	int count = 0;
	if (system_text_get_font(SYSTEM_FONT_CHINESE, FONT_WEIGHT_REGULAR, 0, &found) && found.index < 0 && found.family[0]) {
		int matches = 0;
		for (int face = 0; face == 0 || face < count; face++) matches += font_file_has_family(found.path, face, found.family, &count);
		assert(matches >= 1 && !font_file_has_family(found.path, 0, "No Such Family", &count));
	}
	printf("PASS: %s\n", __func__);
}
