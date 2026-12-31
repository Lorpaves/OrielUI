#pragma once
#include "Control.h"
#include "View/View.h"

typedef struct Switch Switch;

// 开关，用法与 NSSwitch 相同，外观和操作与 macOS 27 一致，三个平台都一样。
//
//	static void SDLCALL change_sound(Switch *control) { play_sound = control->state == CONTROL_STATE_ON; }
//
//	Switch *sound = switch_create();
//	switch_set_state(sound, CONTROL_STATE_ON);
//	sound->on_change = change_sound;
//
// 按住时滑块变成液态玻璃，不支持液态玻璃时仍然是白色。向另一边拖过一半就切换，不需要松开，拖回来时再切换回去。
// 为第一响应者时，按空格切换，按左右方向键关闭和打开。默认只在系统打开“键盘导航”后才能用 Tab 切换到。
struct Switch {
	View base;
	ControlState state; // 只读，用 switch_set_state 修改。只有开和关
	void (SDLCALL *on_change)(Switch *control); // 用户改变之后调用，拖动时等到松开。里面可以增删视图，也可以释放开关自己
	void *userdata;           // 供 on_change 使用
	bool enabled;             // 默认开启。关闭后变淡，不再响应点击和按键
	ControlSize control_size; // 用 switch_set_control_size 修改

	// 以下由 Switch 管理。
	float position; // 滑块的位置，0 为关，1 为开，动画途中由动画填写，回弹时会超出
	float lift;     // 滑块变成玻璃的程度，0–1
	bool tracking;  // 从开关上按下，还没有松开
	bool shows_on;  // 按住时滑块停在哪一边
	bool crossed;   // 按下之后切换过，松开时停在现在的一边
	float start;    // 按下的位置
};

Switch *switch_create(void);
static inline View *switch_as_view(Switch *control) { return control ? &control->base : NULL; }
void switch_init(Switch *control);
// 立即切换，不调用 on_change。需要动画时放在 animation_begin 和 animation_end 之间，点击时的动画为 SWITCH_ANIMATION。
void switch_set_state(Switch *control, ControlState state);
void switch_set_control_size(Switch *control, ControlSize size); // 之后需要重新布局，已经自动标记
void switch_set_enabled(Switch *control, bool enabled);

#define SWITCH_ANIMATION ANIMATION_SPRING(0.46f, 0.28f)
static inline Animation switch_animation(void) { return SWITCH_ANIMATION; }
