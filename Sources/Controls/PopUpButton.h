#pragma once
#include "Control.h"
#include "Label.h"
#include "Menu.h"
#include "View/View.h"

typedef struct PopUpButton PopUpButton;

// 下拉选择，用法与 NSPopUpButton 相同，外观和操作与 macOS 27 一致。菜单与右键菜单相同，macOS 和 Windows 上为系统的。
//
//	static void SDLCALL change_size(PopUpButton *button) { size = pop_up_button_get_selected_index(button); }
//
//	PopUpButton *sizes = pop_up_button_create(false);
//	pop_up_button_add_item(sizes, "标准"); // 自动选中第一项
//	pop_up_button_add_item(sizes, "较大");
//	sizes->on_change = change_size;
//
// pulls_down 为 true 时用来执行操作，不显示选中的一项，标题固定：
//
//	PopUpButton *actions = pop_up_button_create(true);
//	pop_up_button_set_title(actions, "操作");
//	menu_add_item(actions->menu, "删除", delete_item, 0); // 每一项执行自己的 action
//
// 按下就弹出，可以不松开直接滑到某一项。为第一响应者时，按空格和上下键弹出。
struct PopUpButton {
	View base;
	Label label;
	Menu *menu; // 由按钮持有，它的 userdata 和 did_close 已经使用
	bool pulls_down;
	MenuItem *selected_item; // 只读，没有时为 NULL。pulls_down 时为最近选择的一项
	// 用户选择 pop_up_button_add_item 添加的一项之后调用，菜单已经关闭。选择原来的一项时也会调用，与 NSPopUpButton 相同。
	void (SDLCALL *on_change)(PopUpButton *button);
	void *userdata;           // 供 on_change 使用
	bool enabled;             // 默认开启。关闭后变淡，不再响应点击和按键
	ControlSize control_size; // 用 pop_up_button_set_control_size 修改

	bool tapped;  // 手指按下，松开时才弹出，否则无法滚动外面的列表
	bool pressed; // 手指按住，并且仍在按钮上
	struct PathCache *arrow_cache;
};

PopUpButton *pop_up_button_create(bool pulls_down);
static inline View *pop_up_button_as_view(PopUpButton *control) { return control ? &control->base : NULL; }
void pop_up_button_init(PopUpButton *button, bool pulls_down);
void pop_up_button_deinit(PopUpButton *button); // 释放菜单，不释放 PopUpButton 本身

// 复制 title 的 UTF-8 字符串。需要快捷键、分隔线、子菜单或者关闭某一项时，修改返回的菜单项和 menu。
MenuItem *pop_up_button_add_item(PopUpButton *button, const char *title);
void pop_up_button_remove_all_items(PopUpButton *button);
// 不调用 on_change。为 -1 或 NULL 时不选中任何一项，标题为空。
void pop_up_button_select_item(PopUpButton *button, MenuItem *item);
void pop_up_button_select_index(PopUpButton *button, int index);
int pop_up_button_get_selected_index(const PopUpButton *button); // 按菜单中的顺序，包括分隔线，没有时为 -1
void pop_up_button_set_title(PopUpButton *button, const char *title);  // 用于 pulls_down，复制字符串
void pop_up_button_set_control_size(PopUpButton *button, ControlSize size);
void pop_up_button_set_enabled(PopUpButton *button, bool enabled);
void pop_up_button_open(PopUpButton *button); // 弹出菜单，与 performClick: 相同
