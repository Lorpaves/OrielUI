#pragma once
#include "Label.h"
#include "SegmentedControl.h"
#include "TextField.h"
#include "View/View.h"

typedef struct ColorPicker ColorPicker;

// 选择任意的颜色，有色轮、滑块、调色板、图像和铅笔五种方式，与 NSColorPanel 的五页相同，三个平台都一样。一般使用 ColorWell，由它打开。
//
//	ColorPicker *picker = color_picker_create();
//	color_picker_set_color(picker, brush);
//	picker->on_change = change_brush;
//
// 色轮的角度为色相，离中心越远越鲜艳，下面的滑块为亮度。滑块可以直接输入 0–255 的数值，或者十六进制的颜色。宽度固定为 226。
struct ColorPicker {
	View base;
	SDL_Color color;  // 只读，用 color_picker_set_color 修改
	bool shows_alpha; // 是否可以选择不透明度，用 color_picker_set_shows_alpha 修改，默认关闭
	void (SDLCALL *on_change)(ColorPicker *picker); // 用户每次改变之后调用，拖动时连续调用。里面可以增删视图，也可以释放自己

	// 以下由 ColorPicker 管理。
	float hue, saturation, brightness; // 0–1。灰色时仍然记得原来的色相
	SegmentedControl modes;
	View pages, wheel_page, slider_page, wheel;
	struct ColorPaletteView *palettes; // 以下三页第一次显示时创建
	struct ColorImageView *images;
	struct ColorPencilView *pencils;
	struct { View base; int channel; Gradient gradient; } tracks[5]; // 亮度、红、绿、蓝、不透明度
	struct { View row, line; Label label; } rows[5];             // 红、绿、蓝、十六进制、不透明度
	TextField fields[5];
};

ColorPicker *color_picker_create(void);
static inline View *color_picker_as_view(ColorPicker *picker) { return picker ? &picker->base : NULL; }
void color_picker_init(ColorPicker *picker);
// 不调用 on_change。没有打开 shows_alpha 时，变成不透明的颜色。
void color_picker_set_color(ColorPicker *picker, SDL_Color color);
void color_picker_set_shows_alpha(ColorPicker *picker, bool shows_alpha);

typedef enum ColorPickerMode { COLOR_PICKER_WHEEL, COLOR_PICKER_SLIDERS, COLOR_PICKER_PALETTES, COLOR_PICKER_IMAGE, COLOR_PICKER_PENCILS, COLOR_PICKER_MODE_COUNT } ColorPickerMode;
// 改变几页共同的大小，默认也是最小的为 226 × 243，不包括上面的切换和下面的不透明度。色轮尽量大，滑块变长，列表和图片变大。
void color_picker_set_page_size(ColorPicker *picker, float width, float height);
void color_picker_set_mode(ColorPicker *picker, ColorPickerMode mode);
// 加上应用自己的颜色和图片，见 ColorPaletteView.h 和 ColorImageView.h。内存不足时为 NULL。
struct ColorPaletteView *color_picker_get_palette_view(ColorPicker *picker);
struct ColorImageView *color_picker_get_image_view(ColorPicker *picker);
