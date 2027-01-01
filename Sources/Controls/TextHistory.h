#pragma once
#include "Text/TextSelection.h"

// 富文本的撤销记录，只由 TextView 使用。每次修改保存去掉的和加入的内容，包括样式和附件。

// 连续输入或连续删除合并为一步。
typedef enum TextEditKind { TEXT_EDIT_NONE, TEXT_EDIT_TYPE, TEXT_EDIT_DELETE, TEXT_EDIT_OTHER } TextEditKind;

typedef struct TextEdit {
	size_t start;
	AttributedText *removed, *inserted;
	TextSelection *before; // 修改之前选中的
	int before_count;
	ParagraphStyle last[2]; // 修改之前和之后，末尾的空段落的样式
	int group;              // 同一组的一起撤销
} TextEdit;

typedef struct TextEditStack {
	TextEdit *items;
	int count, capacity;
} TextEditStack;

typedef struct TextHistory {
	TextContentStorage *storage; // 借用
	TextEditStack undo, redo;
	TextEditKind last;
	int group, grouping; // grouping 为 text_history_begin_group 嵌套的层数
} TextHistory;

void text_history_deinit(TextHistory *history);
void text_history_clear(TextHistory *history);
void text_history_end_step(TextHistory *history); // 之后的修改算作新的一步
// 之间的修改一起撤销，可以嵌套。
void text_history_begin_group(TextHistory *history);
void text_history_end_group(TextHistory *history);
// 把 range 换成 inserted 并记录，持有 inserted，可以为 NULL。selections 为修改之前选中的。
bool text_history_edit(TextHistory *history, StringRange range, AttributedText *inserted, TextEditKind kind, const TextSelection *selections, int count);
// 修改末尾空段落的样式，由其他修改一起记录，见 TextEdit 的 last。
bool text_history_set_last_paragraph(TextHistory *history, ParagraphStyle style, const TextSelection *selections, int count);
// 撤销或重做一步，返回之后应该选中的，由调用者 SDL_free。没有可以撤销的时返回 false。
bool text_history_restore(TextHistory *history, bool redo, TextSelection **selections, int *count);
