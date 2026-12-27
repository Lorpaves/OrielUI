#pragma once
#include "../SystemText.h"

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
