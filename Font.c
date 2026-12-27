#include "Font.h"
#include <stdlib.h>

FontManager *font_manager;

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

	// Helvetica 缺少汉字。布局和绘制都使用同一个回退顺序。
	manager->cjk_font = TTF_OpenFont("/System/Library/Fonts/Hiragino Sans GB.ttc", 16.0f);
	if (!manager->cjk_font)
		manager->cjk_font = TTF_OpenFont("/System/Library/Fonts/STHeiti Light.ttc", 16.0f);
	if (manager->cjk_font && !TTF_AddFallbackFont(manager->base_font, manager->cjk_font))
		goto fail;

	font_manager = manager;
	return true;

fail:
	TTF_CloseFont(manager->base_font);
	TTF_CloseFont(manager->cjk_font);
	free(manager);
	TTF_Quit();
	return false;
}

void font_manager_deinit(void) {
	if (!font_manager) return;
	TTF_CloseFont(font_manager->base_font);
	TTF_CloseFont(font_manager->cjk_font);
	free(font_manager);
	font_manager = NULL;
	TTF_Quit();
}
