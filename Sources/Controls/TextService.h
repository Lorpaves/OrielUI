#pragma once
#include "View/View.h"

// 输入框对选中的文字使用系统的功能：查询、翻译、搜索和共享，只由 TextField 和 TextView 使用。
bool text_service_has_command(Command command); // 是不是其中的一项
// selected 为选中的文字，可以只有开头的一部分，没有选中时为空。has_text 为输入框中有没有文字。
// 修改 item 的标题，如“查询“苹果””。在右键菜单中时，不能使用的隐藏起来，与 NSTextView 相同。
CommandState text_service_validate(Command command, const char *selected, bool has_text, MenuItem *item);
// text 为完整的文字，显示在 view 的 selection_anchor_rect 旁边。
void text_service_perform(View *view, Command command, const char *text, float font_size);
