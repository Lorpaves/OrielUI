#pragma once
#include "ColorNames.h"
#include "ControlDraw.h"
#include "Label.h"

typedef struct ColorPencilView ColorPencilView;

// 一盒 48 支彩色铅笔，与 NSColorPanel 的“铅笔”相同。指针移到上面时升高，并显示颜色的名称，点击或按住滑动来选择。
// 为第一响应者时用方向键移动。默认为 226 × 243，可以指定更大的大小。
struct ColorPencilView {
	View base;
	int selected; // 只读，选中的一支，没有时为 -1，颜色见 ColorNames.h
	void (SDLCALL *on_select)(ColorPencilView *pencils, SDL_Color color); // 用户选择之后调用

	// 以下由 ColorPencilView 管理。
	int hovered;
	Label name;
	float raised[PENCIL_COUNT]; // 每一支升高的程度，0–1
	Uint64 update_time;
	Gradient bodies[PENCIL_COUNT];
	struct PathCache *caches[3]; // 笔尖、木头和它的暗面
};

ColorPencilView *color_pencil_view_create(void);
static inline View *color_pencil_view_as_view(ColorPencilView *pencils) { return pencils ? &pencils->base : NULL; }
void color_pencil_view_set_color(ColorPencilView *pencils, SDL_Color color); // 选中同样颜色的一支，没有时都不选中。不调用 on_select
