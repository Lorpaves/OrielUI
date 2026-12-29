#pragma once
#include "Label.h"
#include "View/View.h"

typedef struct Button Button;

typedef enum BezelStyle {
	BEZEL_STYLE_PUSH, // 普通按钮
	BEZEL_STYLE_GLASS // 液态玻璃，两端为半圆形，按下时有弹性地放大
} BezelStyle;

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

	BezelStyle bezel_style; // 用 button_set_bezel_style 修改
	// 玻璃样式的参数，直接修改，与 NSButton 的 bezelColor 相同的是 glass.tint_color。默认为浅色，色调跟随系统。
	GlassEffect glass;
	// 玻璃样式的文字颜色，与 NSButton 的 contentTintColor 相同。
	// a 为 0 时自动选择白色或黑色，见 glass_get_content_color。
	SDL_Color content_tint_color;

	GlassEffect shown_glass; // 动画途中显示的样子，由动画填写
	bool glass_pressed;      // 玻璃已经放大
	bool tracking; // 从按钮上按下，还没有松开
	bool pressed;  // 按住，并且指针仍在按钮上
	Uint64 flash_end; // 用按键触发后短暂显示为按下，直到这个时间
} Button;

// title 为借用的 UTF-8 字符串，只有图标时可以为 NULL。
Button *button_create(char *title);
void button_init(Button *button, char *title);

// 与 NSButton 的 bezelStyle 相同，同时换成这种样式的背景和圆角，之后可以再修改。
//
//	button_set_bezel_style(&save, BEZEL_STYLE_GLASS);
//	save.glass.tint_color = (SDL_Color){0, 122, 255, 255}; // 最重要的按钮才染色，文字自动变成白色
//
// 几个玻璃按钮放在 GlassEffectContainerView 中，靠近时会连在一起。
void button_set_bezel_style(Button *button, BezelStyle style);

// 释放文字的分行数据，不释放 Button 本身。
void button_deinit(Button *button);
