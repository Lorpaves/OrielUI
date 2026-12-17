#include <assert.h>
#include "Font.h"
#include <stdlib.h>

FontManager *font_manager;

void font_manager_init() {
	if (font_manager) {
		return;
	}

	assert(TTF_Init() && "TTF_Init failed");
	// macOS 系统自带字体（如果路径不存在可换成你本地任意 .ttf）
	TTF_Font *font = TTF_OpenFont("/System/Library/Fonts/Helvetica.ttc", 16.0f);
	font_manager = calloc(1, sizeof(FontManager));
	font_manager->base_font = font;
}


void font_manager_deinit() {
	if (font_manager) {
		TTF_CloseFont(font_manager->base_font);
		free(font_manager);
	}
}
