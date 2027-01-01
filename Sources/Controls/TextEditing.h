#pragma once
#include "Platform/SystemTextMenu.h"
#include "Text/TextBoundary.h"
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

// MARK: ---光标---
// 开始闪烁之后经过 elapsed 毫秒时的透明度，steady 为它还会保持多少毫秒。
float text_get_caret_alpha(Uint64 elapsed, Uint64 *steady);
// 窗口没有激活时不显示光标。window 为 0 时当作已经激活。
bool text_window_is_active(SDL_WindowID window);

// MARK: ---命令---
// 没有“编辑”菜单时，快捷键由输入框自己处理。不是快捷键时返回 COMMAND_NONE。
Command text_get_command(const KeyPress *press);
// 系统为文字准备的右键菜单需要的内容，见 SystemTextMenu.h。
typedef struct TextMenuSource {
	// 填写 menu，除了 rect。其中的 text 和 selections 用完后由调用者以 SDL_free 释放。返回 false 时使用 Menu 中的各项。
	bool (*describe)(View *view, SystemTextMenu *menu);
	// 选择了其中一项，已经回到主循环。action 为 SYSTEM_TEXT_ACTION_EDIT 时 changes 为系统的修改，其他时候为空。
	void (*perform)(View *view, SystemTextAction action, const SystemTextChanges *changes);
} TextMenuSource;

// 默认的右键菜单，所有输入框共用。macOS 上由 source 改为系统的整份菜单，其他系统为搜索、剪切、拷贝、粘贴和全选。
Menu *text_get_edit_menu(const TextMenuSource *source);
Menu *text_get_secure_edit_menu(const TextMenuSource *source); // 密码框的，与 NSSecureTextField 相同
#define TEXT_ACTIONS (1u << SYSTEM_TEXT_ACTION_CUT | 1u << SYSTEM_TEXT_ACTION_COPY | 1u << SYSTEM_TEXT_ACTION_PASTE | 1u << SYSTEM_TEXT_ACTION_PASTE_AND_MATCH_STYLE | \
	1u << SYSTEM_TEXT_ACTION_DELETE | 1u << SYSTEM_TEXT_ACTION_SELECT_ALL) // 与命令对应的几项
Uint32 text_get_available_actions(View *view); // SystemTextMenu 的 actions 中与命令对应的几项
bool text_perform_action(View *view, SystemTextAction action); // 执行对应的命令，没有对应的返回 false
CommandState text_validate_search(const char *selected, MenuItem *item); // selected 可以只有开头的一部分，没有选中时为 NULL
void text_add_edit_items(Menu *menu);
void text_close_edit_menu(const View *view); // view 将要销毁，正在为它显示菜单时关闭
bool text_copy_to_clipboard(const char *text, size_t length);
// 前 count 个字符的字节数。
size_t text_get_bytes(const char *text, int count);
