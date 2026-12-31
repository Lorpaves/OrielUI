#pragma once
#include "TextField.h"

typedef struct ComboBox ComboBox;

// 组合框，可以直接输入，也可以从列表中选择，用法与 NSComboBox 相同，外观和操作与 macOS 27 一致，三个平台都一样。
//
//	static void SDLCALL change_font(ComboBox *combo) { set_font(combo->field.text); }
//
//	ComboBox *fonts = combo_box_create();
//	combo_box_add_item(fonts, "Helvetica");
//	combo_box_add_item(fonts, "Menlo");
//	combo_box_select_index(fonts, 0);
//	fonts->on_select = change_font; // 从列表中选择。输入的内容用 field.on_change 和 field.on_submit
//
// 点箭头打开列表，也可以按住箭头滑到某一项再松开。输入时按下方向键打开，上下方向键移动，回车填入，Esc 收起并保留原来的文字。
// 只能从几项中选择时使用 PopUpButton。
struct ComboBox {
	union {
		View base;
		TextField field; // 大小用 combo_box_set_control_size 修改
	};
	// 用户从列表中选择之后调用，field.text 已经是选中的一项。里面可以增删视图，也可以释放组合框自己。
	void (SDLCALL *on_select)(ComboBox *combo);
	int visible_item_count; // 列表最多同时显示几项，默认为 5，更多时可以滚动
	bool completes;         // 输入时用列表中开头相同的一项补全，默认关闭。区分大小写，与 NSComboBox 相同
	int selected_index;     // 只读，与 field.text 相同的一项，没有时为 -1

	char **items; // 只读，控件持有的 UTF-8 字符串，用 combo_box_add_item 添加
	int item_count, item_capacity;

	// 以下由 ComboBox 管理。
	struct ComboList *list; // 正在显示的列表，没有打开时为 NULL
	size_t typed_length;    // 最近一次输入之后的长度，不包括补全的部分
	bool on_button;         // 从箭头上按下，还没有松开
	bool sliding;           // 按下时打开了列表，可以滑到某一项
	struct PathCache *arrow_cache;
};

ComboBox *combo_box_create(void);
static inline View *combo_box_as_view(ComboBox *control) { return control ? &control->base : NULL; }
bool combo_box_init(ComboBox *combo);
void combo_box_deinit(ComboBox *combo);
bool combo_box_add_item(ComboBox *combo, const char *title); // 复制字符串
void combo_box_remove_all_items(ComboBox *combo);      // 不改变输入框中的文字
// 填入这一项，不调用 on_select。为 -1 时清空。
void combo_box_select_index(ComboBox *combo, int index);
void combo_box_set_control_size(ComboBox *combo, ControlSize size);
// 列表可以超出窗口，用 window_create 创建的窗口都支持。其他时候画在窗口里面。下面放不下时在上面打开。
void combo_box_open(ComboBox *combo);
void combo_box_close(ComboBox *combo);
