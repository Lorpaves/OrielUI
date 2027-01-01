#pragma once
#include "View/View.h"

// 单行和多行输入框共用的编辑功能，只由 TextField 和 TextView 使用。

// 编辑用的快捷键在 macOS 上是 Command，按词移动是 Option，其他平台都是 Ctrl。
#ifdef SDL_PLATFORM_APPLE
#define COMMAND_MOD SDL_KMOD_GUI
#define WORD_MOD SDL_KMOD_ALT
#else
#define COMMAND_MOD SDL_KMOD_CTRL
#define WORD_MOD SDL_KMOD_CTRL
#endif

#define CARET_WIDTH 2.0f

// MARK: ---词---
typedef struct TextWord {
	bool found;
	size_t start, end;
} TextWord;

// 向后查找时为第一个在 offset 之后结束的词，向前查找时为最后一个在 offset 之前开始的词。不包括空格和标点。
TextWord text_find_word(const char *text, size_t length, size_t offset, bool backward);

// MARK: ---光标---
// 开始闪烁之后经过 elapsed 毫秒时的透明度，steady 为它还会保持多少毫秒。
float text_get_caret_alpha(Uint64 elapsed, Uint64 *steady);
// 窗口没有激活时不显示光标。window 为 0 时当作已经激活。
bool text_window_is_active(SDL_WindowID window);

// MARK: ---命令---
// 没有“编辑”菜单时，快捷键由输入框自己处理。不是快捷键时返回 COMMAND_NONE。
Command text_get_command(const KeyPress *press);
// 默认的右键菜单，所有输入框共用：剪切、拷贝、粘贴和全选。
Menu *text_get_edit_menu(void);
void text_close_edit_menu(const View *view); // view 将要销毁，正在为它显示菜单时关闭
bool text_copy_to_clipboard(const char *text, size_t length);
// 前 count 个字符的字节数。
size_t text_get_bytes(const char *text, int count);
