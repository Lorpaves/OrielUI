#pragma once
#include "Text/TextLayout.h"

// 多行输入框的文字：保存内容、撤销记录，并按段落排版，只由 TextView 使用。
// 修改一段时只重新排版这一段。很长时先估计每一段的高度，显示到时才排版，所以总高度会逐渐变得准确。
// 位置都以字节为单位，坐标相对于全部文字的左上角。

typedef struct TextParagraph {
	size_t start, length; // 不包括换行符
	double y;
	float height;      // 包括后面的行距
	bool measured;     // height 是否准确
	bool stale;        // 内容改变之后还没有重新测量
	TextLayout *layout; // 没有排版，或者没有内容时为 NULL
} TextParagraph;

typedef struct TextSelection {
	size_t caret, anchor;
} TextSelection;

// 连续输入或连续删除合并为一步。
typedef enum TextEditKind { TEXT_EDIT_NONE, TEXT_EDIT_TYPE, TEXT_EDIT_DELETE, TEXT_EDIT_OTHER } TextEditKind;

typedef struct TextEdit {
	size_t start;
	char *removed, *inserted;
	size_t removed_length, inserted_length;
	TextSelection before; // 修改之前选中的
} TextEdit;

typedef struct TextEditStack {
	TextEdit *items;
	int count, capacity;
} TextEditStack;

typedef struct TextDocument {
	char *text;
	size_t length, capacity;
	TextParagraph *paragraphs; // 至少有一段
	int count, paragraph_capacity;
	int placed;       // 前多少段的 start 和 y 是准确的
	double height;
	size_t laid_out;  // 已经排版的有多少字节

	TTF_Font *font;
	Uint32 font_generation;
	float width, line_spacing, alignment; // alignment 为 0–1

	TextEditStack undo, redo;
	TextEditKind last;
} TextDocument;

// 显示的一行。
typedef struct DocumentLine {
	int paragraph, index;
	size_t start, end;   // 在全文中的位置，包括行尾的空白，不包括换行符
	float x, y, width, height;
	bool wraps;          // 自动换行，下一行仍然是这一段
} DocumentLine;

bool text_document_init(TextDocument *document, TTF_Font *font);
void text_document_deinit(TextDocument *document);

// MARK: ---修改---
// \r\n 和 \r 换成 \n，去掉其他没有意义的控制符。返回写入的字节数，out 为 NULL 时只计算。
size_t text_document_clean(char *out, const char *text);
// 把 [start, end) 换成 text，不能撤销。text 已经整理过。
bool text_document_replace(TextDocument *document, size_t start, size_t end, const char *text, size_t length);
// 与上面相同，但是可以撤销。before 为修改之前选中的，撤销时恢复。
bool text_document_edit(TextDocument *document, size_t start, size_t end, const char *text, size_t length, TextEditKind kind, TextSelection before);
bool text_document_restore(TextDocument *document, bool redo, TextSelection *selection);
void text_document_end_step(TextDocument *document); // 之后的修改算作新的一步
void text_document_clear_history(TextDocument *document);

// MARK: ---排版---
void text_document_set_font(TextDocument *document, TTF_Font *font);
void text_document_set_width(TextDocument *document, float width);
void text_document_set_line_spacing(TextDocument *document, float line_spacing);
float text_document_get_height(TextDocument *document);
float text_document_get_line_height(const TextDocument *document); // 没有内容的一行
// 内容不多时排版全部文字，得到准确的高度。
void text_document_measure_short(TextDocument *document);
// 排版 [top, bottom) 中的段落，返回是否有高度改变。*shift 为原来看得见的内容移动了多少。
bool text_document_measure_range(TextDocument *document, double top, double bottom, double *shift);
// 排版过的文字太多时，释放离 [top, bottom) 较远的。
void text_document_trim(TextDocument *document, double top, double bottom);

int text_document_find_paragraph(TextDocument *document, size_t offset);
int text_document_find_paragraph_at(TextDocument *document, double y);
// 重新排版需要的部分。没有内容时返回 NULL。lines 由返回值持有。
TextLayout *text_document_get_layout(TextDocument *document, int paragraph, const TextLine **lines, int *count);

// MARK: ---位置---
DocumentLine text_document_get_line(TextDocument *document, int paragraph, int index);
// offset 正好在自动换行的位置时，upstream 为真表示上一行的末尾。
DocumentLine text_document_get_line_of(TextDocument *document, size_t offset, bool upstream);
DocumentLine text_document_get_line_at(TextDocument *document, double y);
bool text_document_get_adjacent_line(TextDocument *document, const DocumentLine *line, bool backward, DocumentLine *result);
float text_document_get_x(TextDocument *document, const DocumentLine *line, size_t offset);
size_t text_document_get_offset(TextDocument *document, const DocumentLine *line, float x);
int text_document_get_spans(TextDocument *document, const DocumentLine *line, size_t start, size_t end, TextSpan *spans, int max);
// 向前或向后移动一个字或一个词，可以越过换行符。
size_t text_document_step(TextDocument *document, size_t offset, bool backward);
size_t text_document_step_word(TextDocument *document, size_t offset, bool backward);
// offset 处的词，不在词上时为一个字。
TextSelection text_document_get_word(TextDocument *document, size_t offset);
