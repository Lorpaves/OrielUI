#pragma once
#include "Control.h"
#include "View/View.h"

typedef struct Stepper Stepper;

// 步进器，用法与 NSStepper 相同，外观和操作与 macOS 27 一致，三个平台都一样。只有上下两个箭头，数值由应用显示在旁边。
//
//	static void SDLCALL change_copies(Stepper *stepper) { copies = (int)stepper->value; }
//
//	Stepper *stepper = stepper_create();
//	stepper->min_value = 1;
//	stepper->max_value = 99;
//	stepper->value_wraps = false;
//	stepper_set_value(stepper, 1);
//	stepper->on_change = change_copies;
//
// 按下时改变一次，按住 0.5 秒后每 0.1 秒改变一次，滑到另一半时反过来，滑到外面时暂停。用手指按时，松开或者按住 0.5 秒之后才改变，否则无法滚动外面的列表。
// 为第一响应者时，用上下方向键改变。默认只在系统打开“键盘导航”后才能用 Tab 切换到。
struct Stepper {
	View base;
	double value; // 只读，用 stepper_set_value 修改
	// 以下用同名的 stepper_set_* 修改，increment 和 autorepeat 直接修改。
	double min_value, max_value; // 默认为 0 和 59，与 NSStepper 相同
	double increment;            // 每次改变多少，默认为 1
	bool value_wraps;            // 超出范围时从另一头开始，默认开启。关闭后停在两头
	bool autorepeat;             // 按住时连续改变，默认开启。关闭后只在松开时改变一次
	bool enabled;                // 默认开启。关闭后变淡，不再响应点击和按键

	// 用户每次操作之后调用，与 NSStepper 的 action 相同，停在两头时数值可能没有变化。里面可以增删视图，也可以释放步进器自己。
	void (SDLCALL *on_change)(Stepper *stepper);
	void *userdata; // 供 on_change 使用
	ControlSize control_size; // 用 stepper_set_control_size 修改

	// 以下由 Stepper 管理。
	bool tracking;      // 从步进器上按下，还没有松开
	int pressed;        // 指针在哪一半上，0 为上面，1 为下面，没有时为 -1
	bool waits;         // 由手指按下，还没有改变过
	Uint64 repeat_time; // 下一次改变的时间，0 表示刚按下
	struct PathCache *arrow_caches[2];
};

Stepper *stepper_create(void);
static inline View *stepper_as_view(Stepper *control) { return control ? &control->base : NULL; }
void stepper_init(Stepper *stepper);
void stepper_deinit(Stepper *stepper);
// 超出范围时为最近的一端，不调用 on_change。
void stepper_set_value(Stepper *stepper, double value);
void stepper_set_control_size(Stepper *stepper, ControlSize size);
void stepper_set_min_value(Stepper *stepper, double min_value);
void stepper_set_max_value(Stepper *stepper, double max_value);
void stepper_set_value_wraps(Stepper *stepper, bool value_wraps);
void stepper_set_enabled(Stepper *stepper, bool enabled);
