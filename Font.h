#pragma once

#include "SDL3_ttf/SDL_ttf.h"

typedef struct FontManager {
	TTF_Font *base_font;
} FontManager;

FontManager *font_manager;
void font_manager_init();
void font_manager_deinit();
