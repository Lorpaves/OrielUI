#pragma once
#include <SDL3/SDL.h>
#include <stdbool.h>

// 几种控件共用的大小、状态和底色。

// 与 NSControl 的 controlSize 相同。
typedef enum ControlSize {
	CONTROL_SIZE_REGULAR,
	CONTROL_SIZE_SMALL,
	CONTROL_SIZE_MINI,
	CONTROL_SIZE_LARGE,
	CONTROL_SIZE_EXTRA_LARGE, // 只有按钮、下拉选择和分段选择更大，其他控件与 CONTROL_SIZE_LARGE 相同
	CONTROL_SIZE_COUNT
} ControlSize;

// 与 NSControl.StateValue 相同。
typedef enum ControlState {
	CONTROL_STATE_MIXED = -1, // 半选，如下面的几项只选了一部分
	CONTROL_STATE_OFF,
	CONTROL_STATE_ON
} ControlState;

// MARK: ---Internal---
// 以下由控件在绘制时使用。
typedef struct ControlFill {
	float on, pressed; // 打开和按下的程度，0–1，动画途中在两者之间
	bool accented;     // 打开时为强调色，否则为灰色，如窗口没有激活时
	bool enabled;
	SDL_Color tint_color; // 代替强调色，a 为 0 时使用强调色
} ControlFill;

// 方框、圆圈和轨道的底色，系统用几层半透明的颜色叠加，这里合成一个，结果相同。
SDL_Color control_get_fill_color(ControlFill fill, bool dark);
// 选中的一段和保持按下的按钮的底色，窗口没有激活时为灰色。
SDL_Color control_get_selected_color(float pressed, bool active, bool dark);
// 画在底色上面的对勾等的颜色。强调色很亮时为黑色，如黄色。
SDL_Color control_get_mark_color(ControlFill fill, bool dark);
