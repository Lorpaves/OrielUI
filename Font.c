#include "Font.h"
#include <float.h>
#include <stdlib.h>

FontManager *font_manager;

// SDL_ttf 不缩放位图字体，并把它的字号当作档位下标（Apple Color Emoji 为 20、26、32、40… 像素），
// 直接传入字号会得到最大的一档，所以逐档比较实际尺寸。
bool font_set_size(TTF_Font *font, float size) {
	if (TTF_FontIsScalable(font)) return TTF_SetFontSize(font, size);

	float target = size * 1.25f; // 系统排版中 emoji 约为字号的 1.25 倍
	float best = 0.5f, best_diff = FLT_MAX;
	int previous = 0;
	for (float index = 0.5f; TTF_SetFontSize(font, index); index += 1.0f) {
		int ascent = TTF_GetFontAscent(font);
		if (ascent == previous) break; // 超出最后一档后尺寸不再变化
		float diff = SDL_fabsf((float)ascent - target);
		if (diff < best_diff) {
			best = index;
			best_diff = diff;
		}
		previous = ascent;
	}
	return TTF_SetFontSize(font, best);
}

bool font_manager_init(void) {
	if (font_manager) return true;
	if (!TTF_Init()) return false;

	FontManager *manager = calloc(1, sizeof *manager);
	if (!manager) {
		TTF_Quit();
		return SDL_OutOfMemory();
	}
	manager->base_font = TTF_OpenFont("/System/Library/Fonts/Helvetica.ttc", 16.0f);
	if (!manager->base_font) goto fail;

	// Helvetica 缺少汉字和 emoji。布局和绘制都使用同一个回退顺序。
	TTF_Font **fallbacks = manager->fallbacks;
	fallbacks[0] = TTF_OpenFont("/System/Library/Fonts/Hiragino Sans GB.ttc", 16.0f);
	if (!fallbacks[0])
		fallbacks[0] = TTF_OpenFont("/System/Library/Fonts/STHeiti Light.ttc", 16.0f);
	fallbacks[1] = TTF_OpenFont("/System/Library/Fonts/Apple Color Emoji.ttc", 16.0f);
	for (int i = 0; i < FONT_FALLBACK_COUNT; i++) {
		if (fallbacks[i] && (!font_set_size(fallbacks[i], 16.0f) ||
		    !TTF_AddFallbackFont(manager->base_font, fallbacks[i]))) goto fail;
	}

	font_manager = manager;
	return true;

fail:
	TTF_CloseFont(manager->base_font);
	for (int i = 0; i < FONT_FALLBACK_COUNT; i++) TTF_CloseFont(manager->fallbacks[i]);
	free(manager);
	TTF_Quit();
	return false;
}

void font_manager_deinit(void) {
	if (!font_manager) return;
	TTF_CloseFont(font_manager->base_font);
	for (int i = 0; i < FONT_FALLBACK_COUNT; i++) TTF_CloseFont(font_manager->fallbacks[i]);
	free(font_manager);
	font_manager = NULL;
	TTF_Quit();
}
