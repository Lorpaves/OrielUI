#pragma once
#include "PopUpButton.h"

typedef struct ColorImageView ColorImageView;

// 从图片上取颜色，与 NSColorPanel 的“图像调板”相同。开始时为光谱，点右上角的按钮打开图片，把文件拖进来，或者由应用加上自己的图片，之后在上面切换。
// 按住滑动来选择，十字为取颜色的位置。默认为 226 × 243，可以指定更大的大小。
struct ColorImageView {
	View base;
	void (SDLCALL *on_select)(ColorImageView *view, SDL_Color color); // 用户选择之后调用，滑动时连续调用

	// 以下由 ColorImageView 管理。
	PopUpButton *groups;
	struct Button *open_button;
	View canvas;
	SDL_Surface **images; // 第一个为 NULL，表示光谱
	int image_count, shown_image;
	SDL_FPoint point;     // 取颜色的位置，相对于图片的大小，小于 0 时没有
	bool is_target;       // 正在把文件拖进来
};

ColorImageView *color_image_view_create(void);
static inline View *color_image_view_as_view(ColorImageView *view) { return view ? &view->base : NULL; }
bool color_image_view_add_image(ColorImageView *view, const char *name, SDL_Surface *image); // 复制 image，并显示它
void color_image_view_clear_point(ColorImageView *view); // 颜色在其他地方改变之后，不再显示十字
