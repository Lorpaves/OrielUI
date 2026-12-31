#pragma once
#include "Control.h"
#include "View/View.h"

// 几种控件共用的画法。坐标都与视图的 x、y 相同。
bool control_draw_shape(SDL_FRect rect, float corner_radius, SDL_Color color, ViewDrawContext *ctx); // 圆角矩形

// 开关和滑块上可以拖动的白色滑钮，两端为半圆。按住时变大并变成液态玻璃，不支持液态玻璃时仍然是白色。
typedef struct ControlKnob {
	SDL_FPoint center;
	Size size, lifted_size; // 平时和按住时的大小
	float lift;             // 变成玻璃的程度，0–1，回弹时可以超出
} ControlKnob;

bool control_draw_knob(const ControlKnob *knob, ViewDrawContext *ctx);
