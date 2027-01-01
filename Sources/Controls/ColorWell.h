#pragma once
#include "Control.h"
#include "View/View.h"

typedef struct ColorWell ColorWell;

// 与 NSColorWell.Style 相同。
typedef enum ColorWellStyle {
	COLOR_WELL_STYLE_DEFAULT,  // 点击时打开颜色面板，这时外面一圈变成强调色
	COLOR_WELL_STYLE_MINIMAL,  // 点击时弹出色板
	COLOR_WELL_STYLE_EXPANDED  // 点左边弹出色板，点右边的按钮打开颜色面板
} ColorWellStyle;

// 颜色井，显示一种颜色，点击后选择另一种，用法与 NSColorWell 相同，外观和操作与 macOS 27 一致，三个平台都一样。
//
//	static void SDLCALL change_brush(ColorWell *well) { brush = well->color; }
//
//	ColorWell *well = color_well_create(COLOR_WELL_STYLE_MINIMAL);
//	color_well_set_color(well, brush);
//	well->on_change = change_brush;
//
// 可以把颜色拖到另一个颜色井、颜色面板的收藏和其他应用中，也可以拖进来。
// 颜色面板整个应用共用一个，点另一个颜色井时改为由它使用。为第一响应者时按空格打开，默认只在系统打开“键盘导航”后才能用 Tab 切换到。
struct ColorWell {
	View base;
	SDL_Color color;      // 只读，用 color_well_set_color 修改
	ColorWellStyle style; // 用 color_well_set_style 修改
	bool supports_alpha;  // 是否可以选择不透明度，默认关闭。半透明的颜色下面有黑白两半
	bool enabled;         // 用 color_well_set_enabled 修改，默认开启
	ControlSize control_size;  // 用 color_well_set_control_size 修改
	bool active;          // 只读，正在使用颜色面板
	void (SDLCALL *on_change)(ColorWell *well); // 用户每次改变之后调用，在颜色面板中拖动时连续调用。里面可以增删视图，也可以释放自己

	// 以下由 ColorWell 管理。
	int pressed_part; // 正在按住的部分，没有时为 -1
	SDL_FPoint press_point;
	Gradient halves;  // 半透明的颜色下面的黑白两半
	struct Popover *popover;
};

ColorWell *color_well_create(ColorWellStyle style);
static inline View *color_well_as_view(ColorWell *well) { return well ? &well->base : NULL; }
void color_well_init(ColorWell *well, ColorWellStyle style);
void color_well_deinit(ColorWell *well);
void color_well_set_color(ColorWell *well, SDL_Color color); // 不调用 on_change
void color_well_set_style(ColorWell *well, ColorWellStyle style);
void color_well_set_enabled(ColorWell *well, bool enabled);
void color_well_set_control_size(ColorWell *well, ControlSize size);
void color_well_set_active(ColorWell *well, bool active); // 打开颜色面板并使用它，或者不再使用，与 activate: 和 deactivate 相同
