#pragma once
#include "Control.h"
#include "View/View.h"

// 复选框的方框和单选按钮的圆圈，画在标题前面，由 Button 使用。
typedef struct ButtonMark {
	ControlSize size;
	ControlState state;
	bool round; // 单选按钮
	bool pressed, enabled;
} ButtonMark;

typedef struct ButtonMarkMetrics {
	float length;        // 边长
	float corner_radius; // 方框的圆角
	float gap;           // 到标题的距离
	float font_size;     // 标题的字号
} ButtonMarkMetrics;

const ButtonMarkMetrics *button_mark_get_metrics(ControlSize size);
// 左上角为 origin，与视图的 x、y 使用同一坐标。cache 保存对勾的形状，第一次需要时创建，用 button_mark_clear_cache 释放。
bool button_mark_draw(const ButtonMark *mark, SDL_FPoint origin, struct PathCache **cache, ViewDrawContext *ctx);
void button_mark_clear_cache(struct PathCache **cache);
