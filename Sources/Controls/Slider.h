#pragma once
#include "Control.h"
#include "View/View.h"

typedef struct Slider Slider;

// 滑块，用法与 NSSlider 相同，外观和操作与 macOS 27 一致，三个平台都一样。
//
//	static void SDLCALL change_volume(Slider *slider) { volume = (float)slider->value; }
//
//	Slider *slider = slider_create();
//	slider_set_value(slider, 0.6);
//	slider->on_change = change_volume;
//
// 点轨道时滑到指针的位置，按在滑钮上时不跳动，之后都可以接着拖。默认占满父视图的宽度。
// 为第一响应者时，方向键每次改变全长的 5%，Page Up、Page Down、End 和 Home 到最大和最小。默认只在系统打开“键盘导航”后才能用 Tab 切换到。
struct Slider {
	View base;
	double value; // 只读，用 slider_set_value 修改
	// 以下用同名的 slider_set_* 修改。直接修改时，之后需要调用 view_set_needs_display。
	double min_value, max_value; // 默认为 0 和 1
	// 从哪里开始填充颜色，与 NSSlider 的 neutralValue 相同，如左右平衡从中间开始。默认为最小值，超出范围时为最近的一端。
	double neutral_value;
	SDL_Color track_fill_color;  // 填充的颜色，a 为 0 时使用强调色

	// 用户改变之后调用，与 NSSlider 的 action 相同：按下和松开时各一次，拖动时每次改变都调用。里面可以增删视图，也可以释放滑块自己。
	// 按住时 tracking 为 true，只需要最后的结果时，等到它为 false。
	void (SDLCALL *on_change)(Slider *slider);
	void *userdata;  // 供 on_change 使用
	bool continuous; // 默认开启。关闭后，拖动时等到松开才调用 on_change，与 NSControl 相同
	bool enabled;    // 默认开启。关闭后变成灰色，不再响应点击和按键

	// 刻度的个数，平均分布，包括两端，默认没有。显示在下面，竖着时在右边。打开 allows_tick_mark_values_only 后只能停在刻度上。
	// 个数用 slider_set_tick_mark_count 修改，小号的滑钮在有刻度时更窄，所以会重新布局。
	int tick_mark_count;
	bool allows_tick_mark_values_only;

	bool vertical;            // 竖着，下面为最小值，用 slider_set_vertical 修改
	ControlSize control_size; // 用 slider_set_control_size 修改

	// 以下由 Slider 管理。
	bool tracking;      // 只读，从滑块上按下，还没有松开
	double start_value; // 按下时的数值，被滚动接管时恢复
	float grab;         // 按下的位置到滑钮中心的距离
	float position;     // 显示的位置，0–1，动画途中由动画填写
	float lift;         // 滑钮变成玻璃的程度，0–1
};

Slider *slider_create(void);
static inline View *slider_as_view(Slider *control) { return control ? &control->base : NULL; }
void slider_init(Slider *slider);
// 立即改变，不调用 on_change。超出范围时为最近的一端，只能停在刻度上时为最近的刻度。
// 放在 animation_begin 和 animation_end 之间时带动画。
void slider_set_value(Slider *slider, double value);
void slider_set_vertical(Slider *slider, bool vertical); // 同时改为占满父视图的高度，之后可以再修改
void slider_set_control_size(Slider *slider, ControlSize size);
void slider_set_min_value(Slider *slider, double min_value);
void slider_set_max_value(Slider *slider, double max_value);
void slider_set_neutral_value(Slider *slider, double neutral_value);
void slider_set_track_fill_color(Slider *slider, SDL_Color track_fill_color);
void slider_set_enabled(Slider *slider, bool enabled);
void slider_set_tick_mark_count(Slider *slider, int tick_mark_count);
