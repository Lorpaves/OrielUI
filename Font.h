#pragma once
#include <SDL3_ttf/SDL_ttf.h>

enum { FONT_FALLBACK_COUNT = 2 };

typedef enum FontWeight {
	FONT_WEIGHT_REGULAR,
	FONT_WEIGHT_LIGHT, // 中文没有更细的字体，与 REGULAR 相同
	FONT_WEIGHT_BOLD
} FontWeight;

// 一种字号和粗细对应的一组字体，中英文和 emoji 的大小互相匹配。
typedef struct FontSet {
	float size;
	FontWeight weight;
	TTF_Font *base;
	TTF_Font *fallbacks[FONT_FALLBACK_COUNT]; // 依次为中文、emoji，系统缺少时为 NULL
	// emoji 图像只有固定的几档，以这里的大小为准，绘制时由更大的一档缩小。
	int emoji_height; // 宽高相同
	int emoji_below;  // 基线以下的高度
	struct FontSet *next;
} FontSet;

typedef struct FontManager {
	FontSet *sets;   // 首次使用时创建，保留到 font_manager_deinit
	TTF_Font *latin; // 没有回退字体，用来判断一个字符是否属于普通文字
} FontManager;

extern FontManager *font_manager;
bool font_manager_init(void);
void font_manager_deinit(void);

// 返回指定字号和粗细的字体，自动带上中文和 emoji。由 FontManager 持有，失败时返回 NULL。
TTF_Font *font_manager_get_font(float size, FontWeight weight);
// 查找 font 所属的一组字体，不是由 font_manager_get_font 返回的字体时为 NULL。
const FontSet *font_manager_find_set(const TTF_Font *font);

// 位图字体（emoji）只有固定的几档尺寸，选用不小于 height 像素的最小一档，没有时用最大的一档。
bool font_set_bitmap_height(TTF_Font *font, float height);
