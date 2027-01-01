#pragma once
#include "PopUpButton.h"
#include "SearchField.h"
#include "TableView.h"

typedef struct ColorPaletteView ColorPaletteView;

// 按名称选择颜色，与 NSColorPanel 的“调色盘”相同：上面选择哪一组颜色和搜索，下面为列表。
// 已经有标准、铅笔和网页安全色三组，应用可以加上自己的，与 attachColorList: 相同：
//
//	static const char *const names[] = {"主色", "背景"};
//	color_palette_view_add_palette(palettes, "品牌", names, colors, 2);
//
// 默认为 226 × 243，可以指定更大的大小。
struct ColorPaletteView {
	View base;
	void (SDLCALL *on_select)(ColorPaletteView *view, SDL_Color color); // 用户选择一种之后调用

	// 以下由 ColorPaletteView 管理。
	PopUpButton *groups;
	SearchField *search;
	TableView *table;
	struct ColorPalette *palettes;
	int palette_count, shown_palette;
	int *rows, row_count; // 符合搜索的颜色在这一组中的编号
};

ColorPaletteView *color_palette_view_create(void);
static inline View *color_palette_view_as_view(ColorPaletteView *view) { return view ? &view->base : NULL; }
// 复制 name、names 和 colors，放在最后。内存不足时返回 false。
bool color_palette_view_add_palette(ColorPaletteView *view, const char *name, const char *const *names, const SDL_Color *colors, int count);
void color_palette_view_select_palette(ColorPaletteView *view, int index);
void color_palette_view_set_color(ColorPaletteView *view, SDL_Color color); // 选中现在这一组中同样的颜色，没有时都不选中。不调用 on_select
