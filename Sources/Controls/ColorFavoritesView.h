#pragma once
#include "View/View.h"

typedef struct ColorFavoritesView ColorFavoritesView;

enum { COLOR_FAVORITE_COUNT = 76 }; // 颜色面板最宽时的 19 列 × 4 行

// 收藏的颜色，与 NSColorPanel 下面的格子相同。把颜色拖进一格保存，点击使用。拖到另一格为移动，按住 Option（其他平台为 Ctrl）为复制，
// 点击之后按删除键去掉。默认为 10 列 4 行，188 × 74。base 的 sizing_rule_horizontal 为 SIZING_RULE_GROW 时按宽度增加列数，
// 变窄之后放不下的排到更多行，这时放在 ScrollView 里。
struct ColorFavoritesView {
	View base;
	SDL_Color colors[COLOR_FAVORITE_COUNT]; // 只读，用 color_favorites_view_set_color 修改，a 为 0 时是空的
	void (SDLCALL *on_select)(ColorFavoritesView *favorites, SDL_Color color); // 点击一种颜色之后调用
	void (SDLCALL *on_change)(ColorFavoritesView *favorites);                  // 用户增加、移动或者去掉之后调用，用来保存

	// 以下由 ColorFavoritesView 管理。
	int selected, pressed, target; // 选中的、按住的和拖动经过的一格，没有时为 -1
	SDL_FPoint press_point;
};

ColorFavoritesView *color_favorites_view_create(void);
static inline View *color_favorites_view_as_view(ColorFavoritesView *favorites) { return favorites ? &favorites->base : NULL; }
void color_favorites_view_set_color(ColorFavoritesView *favorites, int index, SDL_Color color); // 不调用 on_change
