#pragma once
#include "View/View.h"

typedef struct ColorGrid ColorGrid;

// 排成网格的颜色，点击或者按住滑动来选择，与 ColorWell 弹出的色板相同。
//
//	ColorGrid *grid = color_grid_create(NULL, 0, 12); // 系统的 120 种颜色
//	grid->on_select = pick;                           // 松开时调用
struct ColorGrid {
	View base;
	int color_count, column_count; // 只读
	int highlighted; // 指针下面的颜色，没有时为 -1
	void (SDLCALL *on_change)(ColorGrid *grid, SDL_Color color); // 按住滑动时，每次改变之后调用
	void (SDLCALL *on_select)(ColorGrid *grid, SDL_Color color); // 松开之后调用。里面可以增删视图，也可以释放自己

	// 以下由 ColorGrid 管理。
	const SDL_Color *colors;
	bool tracking;
	struct PathCache *slash_cache;
};

// 复制 colors，一行 column_count 个。colors 为 NULL 时使用系统的，count 不为 0 时只用标准的 12 种。a 为 0 的颜色显示为白底红线，表示没有颜色。
ColorGrid *color_grid_create(const SDL_Color *colors, int count, int column_count);
static inline View *color_grid_as_view(ColorGrid *grid) { return grid ? &grid->base : NULL; }
SDL_Color color_grid_get_color(const ColorGrid *grid, int index);
