#pragma once
#include <SDL3_ttf/SDL_ttf.h>

typedef struct FontManager {
	TTF_Font *base_font;
	TTF_Font *cjk_font;
} FontManager;

extern FontManager *font_manager;
bool font_manager_init(void);
void font_manager_deinit(void);
