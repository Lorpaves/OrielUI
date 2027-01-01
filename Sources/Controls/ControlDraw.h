#pragma once
#include "Control.h"
#include "View/View.h"
#include <SDL3_ttf/SDL_ttf.h>

// 几种控件共用的画法。坐标都与视图的 x、y 相同。
bool control_draw_shape(SDL_FRect rect, float corner_radius, SDL_Color color, ViewDrawContext *ctx); // 圆角矩形

// 按钮、下拉选择和分段选择共用的尺寸。
typedef struct ControlBezelMetrics {
	float height, corner_radius;
	float padding; // 到文字左右的距离
	float font_size;
	float icon_size;    // 图标的边长
	float icon_padding; // 分段选择中只有图标时，左右的距离
} ControlBezelMetrics;

const ControlBezelMetrics *control_get_bezel_metrics(ControlSize size);
// 文字到上下边缘的距离，让只有一行时的高度总是等于 height。各个平台的字体行高不同。
float control_get_vertical_padding(ControlSize size, TTF_Font *font);
#define CONTROL_ICON_GAP 2.0f // 图标到文字的距离
void control_set_icon_size(View *icon, ControlSize size); // 大小固定为 icon_size

// 开关和滑块上可以拖动的白色滑钮，两端为半圆。按住时变大并变成液态玻璃，不支持液态玻璃时仍然是白色。
typedef struct ControlKnob {
	SDL_FPoint center;
	Size size, lifted_size; // 平时和按住时的大小
	float lift;             // 变成玻璃的程度，0–1，回弹时可以超出
} ControlKnob;

bool control_draw_knob(const ControlKnob *knob, ViewDrawContext *ctx);

// 控件上的小图标，如箭头和放大镜，写成 static 变量，由同一种控件共用。
typedef struct ControlSymbol {
	const char *data; // SVG 的路径
	Size size;        // 路径所在的范围，从 (0, 0) 开始
	float stroke;     // 线条的粗细，0 表示填充
	struct Path *path; // 第一次使用时创建，一直保留
} ControlSymbol;

// 等比例放大到 rect 并居中。cache 由每个控件各自保存，开始时为 NULL，用 control_clear_symbol 释放。
bool control_draw_symbol(ControlSymbol *symbol, SDL_FRect rect, SDL_Color color, struct PathCache **cache, ViewDrawContext *ctx);
void control_clear_symbol(struct PathCache **cache);
// 折叠的箭头，展开时向下，收起时向右。展开和收起使用不同的 cache。
bool control_draw_disclosure(SDL_FPoint center, bool expanded, SDL_Color color, struct PathCache **cache, ViewDrawContext *ctx);
