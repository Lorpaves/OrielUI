#pragma once
#include "Label.h"
#include "View.h"

typedef struct Button Button;

// 默认外观和点击方式与 macOS 的普通按钮一致。大小、背景、圆角直接修改 base，文字修改 label，
// 图标等其他内容直接添加到 base。
// 有焦点时按空格等于点击。默认只在系统打开“键盘导航”后才能用 Tab 切换到，由 base.focus_rule 决定。
typedef struct Button {
	View base;
	Label label;

	// 在按钮上按下并松开后调用，拖到外面再松开不算。里面可以增删视图，也可以释放按钮自己。
	void SDLCALL (*on_click)(Button *button);
	void *userdata;          // 供 on_click 使用
	bool enabled;            // 默认开启。关闭后变淡，不再响应点击和按键
	// 按下这个键等于点击，不需要焦点。对话框的默认按钮用 SDLK_RETURN（包括小键盘），取消按钮用 SDLK_ESCAPE。
	SDL_Keycode shortcut;
	SDL_Color pressed_color; // 按下时叠加在背景上的颜色。默认适合浅色外观，深色外观可以换成 {255, 255, 255, 25}

	bool tracking; // 从按钮上按下，还没有松开
	bool pressed;  // 按住，并且指针仍在按钮上
	Uint64 flash_end; // 用按键触发后短暂显示为按下，直到这个时间
} Button;

// title 为借用的 UTF-8 字符串，只有图标时可以为 NULL。
Button *button_create(char *title);
void button_init(Button *button, char *title);

// 释放文字的分行数据，不释放 Button 本身。
void button_deinit(Button *button);

// 由 View 调用。
float button_get_opacity(const Button *button);
