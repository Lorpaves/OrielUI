#pragma once
#include "SearchField.h"
#include "SegmentedControl.h"
#include "Text/TextSearch.h"

typedef struct FindBar FindBar;
typedef struct TextView TextView;

// 查找栏，用法与 NSTextFinder 和 UIFindInteraction 相同，外观和操作与 macOS 27 一致，三个平台都一样。
// 平时隐藏，不占位置，在 text_view 中按 Command-F 时显示，可以放在它的上面或下面：
//
//	FindBar *find = find_bar_create(notes);
//	view_add_subview(column, find_bar_as_view(find));
//	view_add_subview(column, text_view_as_view(notes));
//	view_release(find_bar_as_view(find));
//
// 边输入边查找，其他文字变暗，当前的一处为黄色。快捷键，其他平台把 Command 换成 Ctrl：
//	Command-F 查找，Command-Option-F 查找并替换（其他平台为 Ctrl-H），Command-G 和 Shift-Command-G 下一个和上一个（其他平台还有 F3），
//	Command-E 查找选中的文字，Command-J 滚动到选中的文字。在查找栏中按回车和 Shift-回车为下一个和上一个，按 Esc 关闭。
// 没有显示时 Command-G 也可以使用，查找的文字由所有输入框共用，macOS 上与其他应用共用。点放大镜选择怎样查找。
struct FindBar {
	View base;
	TextView *text_view;      // 只读，借用，销毁之后为 NULL
	TextSearchOptions options; // 用 find_bar_set_options 修改
	bool wraps_around;        // 到末尾之后从头继续，默认开启
	bool shows_replace;       // 只读，用 find_bar_show 修改
	StringRange *matches;     // 只读，全部位置，从前到后
	int match_count;          // 只读
	int current_match;        // 只读，正在显示的一处，没有时为 -1

	// 以下由 FindBar 管理。
	SearchField *search_field;
	TextField *replace_field;
	SegmentedControl *step_buttons, *replace_buttons;
	struct Button *done_button, *replace_toggle;
	struct Label *match_label, *replace_label; // 显示在两个输入框右端的数量
	bool is_valid;       // matches 与内容一致
	bool is_searching;   // 其他文字变暗
	bool waits;          // 只输入了一两个字时，等一会儿再显示
	Uint64 show_time;
	Uint64 overlay_start, pulse_start, wrap_start; // 动画开始的时间，0 为没有，1 为从下一次更新开始
	float overlay_alpha, pulse_scale, indicator_alpha, wrap_alpha;
	bool fades;          // 黄色的一处随后消失，没有变暗时使用
	StringRange indicated;
};

// 属于 text_view，借用。一个 TextView 只能有一个，创建新的时代替原来的。
FindBar *find_bar_create(TextView *text_view);
static inline View *find_bar_as_view(FindBar *bar) { return bar ? &bar->base : NULL; }
bool find_bar_init(FindBar *bar, TextView *text_view);
void find_bar_show(FindBar *bar, bool shows_replace); // 显示并开始输入
void find_bar_hide(FindBar *bar);                     // 选中当前的一处，回到 text_view
bool find_bar_is_visible(const FindBar *bar);
void find_bar_set_options(FindBar *bar, TextSearchOptions options);
bool find_bar_set_search_string(FindBar *bar, const char *text); // 所有输入框共用
const char *find_bar_get_search_string(const FindBar *bar);
bool find_bar_set_replacement(FindBar *bar, const char *text);
bool find_bar_find_next(FindBar *bar, bool backward); // 没有找到时返回 false，并发出提示音
bool find_bar_replace(FindBar *bar, bool finds_next); // 替换当前的一处。finds_next 为真时再找下一处
int find_bar_replace_all(FindBar *bar, bool in_selection); // 返回替换了几处，只需要撤销一次

// MARK: ---由 TextView 调用---
Command find_bar_get_command(const KeyPress *press); // 不是查找的快捷键时返回 COMMAND_NONE
CommandState find_bar_validate_command(const FindBar *bar, Command command);
void find_bar_perform_command(FindBar *bar, Command command);
void find_bar_note_change(FindBar *bar); // 内容已经改变
void find_bar_end_searching(FindBar *bar, bool selects); // 不再变暗，selects 为真时选中当前的一处
bool find_bar_update(FindBar *bar, Uint64 now, Uint64 *next);
bool find_bar_draw(const FindBar *bar, ViewDrawContext *ctx); // 画在文字上面
void find_bar_detach(FindBar *bar); // text_view 将要销毁
