#pragma once
#include <SDL3/SDL.h>

// 系统为文字准备的整份右键菜单：查询、翻译、共享、转换和语音等，只有 macOS 有，与 NSTextView 相同。
// 内容由系统决定，修改文字的结果再交回来。其他系统使用 Menu 中的各项。由 Controls/MenuSource.c 使用。

// 由输入框自己执行的。
typedef enum SystemTextAction {
	SYSTEM_TEXT_ACTION_CUT,
	SYSTEM_TEXT_ACTION_COPY,
	SYSTEM_TEXT_ACTION_PASTE,
	SYSTEM_TEXT_ACTION_PASTE_AND_MATCH_STYLE,
	SYSTEM_TEXT_ACTION_DELETE,
	SYSTEM_TEXT_ACTION_SELECT_ALL,
	SYSTEM_TEXT_ACTION_IGNORE_SPELLING,
	SYSTEM_TEXT_ACTION_LEARN_SPELLING,
	SYSTEM_TEXT_ACTION_CHECK_SPELLING,  // 选中下一个拼错的词
	// 以下几项前面可以有对勾。
	SYSTEM_TEXT_ACTION_TOGGLE_SPELLING, // 是否一边输入一边检查拼写
	SYSTEM_TEXT_ACTION_TOGGLE_GRAMMAR,
	SYSTEM_TEXT_ACTION_TOGGLE_CORRECTIONS,
	SYSTEM_TEXT_ACTION_TOGGLE_QUOTES,
	SYSTEM_TEXT_ACTION_TOGGLE_DASHES,
	SYSTEM_TEXT_ACTION_TOGGLE_LINKS,
	SYSTEM_TEXT_ACTION_TOGGLE_REPLACEMENTS,
	SYSTEM_TEXT_ACTION_BOLD,
	SYSTEM_TEXT_ACTION_ITALIC,
	SYSTEM_TEXT_ACTION_UNDERLINE,
	SYSTEM_TEXT_ACTION_HIGHLIGHT_ACCENT, // 高亮标记，再次选择时去掉
	SYSTEM_TEXT_ACTION_HIGHLIGHT_PURPLE,
	SYSTEM_TEXT_ACTION_HIGHLIGHT_PINK,
	SYSTEM_TEXT_ACTION_HIGHLIGHT_ORANGE,
	SYSTEM_TEXT_ACTION_HIGHLIGHT_MINT,
	SYSTEM_TEXT_ACTION_HIGHLIGHT_BLUE,
	SYSTEM_TEXT_ACTION_SHOW_COLORS,
	SYSTEM_TEXT_ACTION_EDIT             // 系统修改了文字，用 system_text_menu_take_changes 读取
} SystemTextAction;

// 以字节为单位，从 text 的开头算起。
typedef struct SystemTextRange {
	size_t start, length;
} SystemTextRange;

typedef struct SystemTextMenu {
	const char *text;                  // 选中的部分和它前后的文字，没有选中时为全部。密码框为 NULL，不把密码交给系统
	const SystemTextRange *selections; // 从前到后，没有选中时为光标的位置
	int selection_count;
	// 以下为 1u << SystemTextAction 的组合。supported 以外的不显示，不能使用的变灰，checked 前面有对勾。
	Uint32 supported, actions, checked;
	bool editable;
	bool rich; // 用户可以修改样式，显示“字体”
	bool misspelled;      // 选中的词拼错了
	int spelling_document; // 忽略过的词记在这里，见 SystemSpelling.h
	SDL_FRect rect;       // 选中的第一行，以窗口的左上角为原点，以窗口坐标为单位
	float font_size, width; // width 为换行的宽度
} SystemTextMenu;

typedef struct SystemTextEdit {
	SystemTextRange range; // 前面的都修改之后的位置
	char *text;
} SystemTextEdit;

typedef struct SystemTextChanges {
	SystemTextEdit *edits; // 依次执行
	SystemTextRange *selections; // 修改之后选中的
	int edit_count, selection_count;
} SystemTextChanges;

bool system_text_menu_is_available(void); // 系统有没有这样的菜单
// 读取并清空。之后用 system_text_changes_destroy 释放。
SystemTextChanges system_text_menu_take_changes(void);
void system_text_changes_destroy(SystemTextChanges *changes);
