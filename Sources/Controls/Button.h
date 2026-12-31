#pragma once
#include "Control.h"
#include "Label.h"
#include "View/View.h"

typedef struct Button Button;

// 与 NSButton.ButtonType 相同。
typedef enum ButtonType {
	BUTTON_TYPE_PUSH,   // 普通按钮
	BUTTON_TYPE_SWITCH, // 复选框，每次点击在选中和不选之间切换
	BUTTON_TYPE_RADIO,  // 单选按钮，点击后选中，同一组的其他按钮取消选中
	BUTTON_TYPE_PUSH_ON_PUSH_OFF // 每次点击在按下和恢复之间切换，如“粗体”，按下时为强调色
} ButtonType;

// 与 NSControl.ImagePosition 相同。
typedef enum ImagePosition {
	IMAGE_POSITION_LEADING,  // 在标题左边
	IMAGE_POSITION_TRAILING, // 在标题右边
	IMAGE_POSITION_ONLY      // 只有图标，不显示标题。标题仍然供读屏软件使用
} ImagePosition;

typedef enum BezelStyle {
	BEZEL_STYLE_PUSH, // 普通按钮
	BEZEL_STYLE_GLASS // 液态玻璃，两端为半圆形，按下时有弹性地放大
} BezelStyle;

// 默认外观和点击方式与 macOS 的普通按钮一致。大小、背景、圆角直接修改 base，文字修改 label，
// 图标用 button_set_image 设置，其他内容直接添加到 base。
// 为第一响应者时，按空格等于点击。默认只在系统打开“键盘导航”后才能用 Tab 切换到，由 base.focus_rule 决定。
typedef struct Button {
	View base;
	Label label;

	// 在按钮上按下并松开后调用，拖到外面再松开不算。里面可以增删视图，也可以释放按钮自己。
	void (SDLCALL *on_click)(Button *button);
	void *userdata;          // 供 on_click 使用
	bool enabled;            // 默认开启。关闭后变淡，不再响应点击和按键
	// 按下这个键等于点击，不需要是第一响应者。对话框的默认按钮用 SDLK_RETURN（包括小键盘），取消按钮用 SDLK_ESCAPE。
	// 与 NSButton 相同，默认按钮在窗口激活时为强调色，自己设置过背景时除外。
	SDL_Keycode shortcut;
	SDL_Color pressed_color; // 按下时叠加在背景上的颜色，默认随外观变化

	ButtonType type;          // 用 button_set_type 修改
	ControlState state;       // 复选框、单选按钮和 PUSH_ON_PUSH_OFF 是否选中，调用 on_click 之前已经改变。用 button_set_state 修改
	ControlSize control_size; // 用 button_set_control_size 修改
	bool bordered;            // 是否有底色，用 button_set_bordered 修改
	View *image;              // 图标，用 button_set_image 修改

	BezelStyle bezel_style; // 用 button_set_bezel_style 修改
	// 玻璃样式的参数，直接修改，与 NSButton 的 bezelColor 相同的是 glass.tint_color。默认深浅随外观变化，色调跟随系统。
	GlassEffect glass;
	// 玻璃样式的文字颜色，与 NSButton 的 contentTintColor 相同。
	// a 为 0 时自动选择白色或黑色，见 glass_get_content_color。
	SDL_Color content_tint_color;

	GlassEffect shown_glass; // 动画途中显示的样子，由动画填写
	bool glass_pressed;      // 玻璃已经放大
	bool tracking; // 从按钮上按下，还没有松开
	bool pressed;  // 按住，并且指针仍在按钮上
	Uint64 flash_end; // 用按键触发后短暂显示为按下，直到这个时间
	struct PathCache *check_cache; // 对勾的形状，见 ButtonMark
} Button;

// title 为借用的 UTF-8 字符串，只有图标时可以为 NULL。
Button *button_create(char *title);
void button_init(Button *button, char *title);

// 与 checkboxWithTitle:target:action: 和 radioButtonWithTitle:target:action: 相同。点击标题和点击前面的方框一样。title 为 NULL 时只有方框。
//
//	Button *wrap = button_create_checkbox("自动换行");
//	button_set_state(wrap, CONTROL_STATE_ON);
//	wrap->on_click = change_wrap; // 里面读取 button->state
//
// 单选按钮的分组也与 NSButton 相同：同一个父视图中，on_click 相同的为一组。没有设置 on_click 时不分组。
Button *button_create_checkbox(char *title);
Button *button_create_radio(char *title);
// 与 setButtonType: 相同，用于已经用 button_init 初始化的按钮，换成这种类型的外观。
void button_set_type(Button *button, ButtonType type);
// 与 NSButton 的 state 相同，不调用 on_click。选中单选按钮时，同一组的其他按钮取消选中。
// 半选只能在这里设置，点击之后变成选中。NSButton 打开 allowsMixedState 之后，点击也会经过半选，这里不会。
void button_set_state(Button *button, ControlState state);
// 以下几项都会重新设置边距、圆角和字号，之后可以再修改。
void button_set_control_size(Button *button, ControlSize size);
void button_set_bordered(Button *button, bool bordered); // 与 NSButton 的 bordered 相同，关闭后没有底色和边距，适合只有图标的按钮

// 与 NSButton 的 image 和 imagePosition 相同，可以是 Shape 或 Image，由按钮持有，大小改为这种按钮的图标的大小。为 NULL 时去掉图标。
// 图标使用 COLOR_LABEL 或 COLOR_TEXT（Shape 默认的颜色）时，与标题一起变化，如默认按钮中变成白色。图片需要打开 tinted。
//
//	Shape *icon = shape_create(share_path);
//	icon->view_box = (SDL_FRect){0, 0, 16, 16};
//	button_set_image(share, &icon->base, IMAGE_POSITION_LEADING);
void button_set_image(Button *button, View *image, ImagePosition position);

// 与 NSButton 的 bezelStyle 相同，同时换成这种样式的背景和圆角，之后可以再修改。
//
//	button_set_bezel_style(&save, BEZEL_STYLE_GLASS);
//	save.glass.tint_color = (SDL_Color){0, 122, 255, 255}; // 最重要的按钮才染色，文字自动变成白色
//
// 几个玻璃按钮放在 GlassEffectContainerView 中，靠近时会连在一起。
void button_set_bezel_style(Button *button, BezelStyle style);

// 释放文字的分行数据，不释放 Button 本身。
void button_deinit(Button *button);
