#pragma once
#include <SDL3_ttf/SDL_ttf.h>

enum { FONT_FALLBACK_COUNT = 2 };

typedef struct FontManager {
	TTF_Font *base_font;
	TTF_Font *fallbacks[FONT_FALLBACK_COUNT]; // 依次为中文、emoji，系统缺少时为 NULL
} FontManager;

extern FontManager *font_manager;
bool font_manager_init(void);
void font_manager_deinit(void);

// 设置字号。位图字体（emoji）会选用最接近的一档尺寸。
bool font_set_size(TTF_Font *font, float size);
