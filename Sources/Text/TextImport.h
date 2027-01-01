#pragma once
#include "TextTable.h"

// 由 TextHTML.c 和 TextRTF.c 共用：依次收到文字、段落和表格，拼成 AttributedText。
typedef struct ImportedCell {
	AttributedText *content;
	int row, column, row_span, column_span;
	TextTableCellStyle style;
} ImportedCell;

// 正在读取的一层表格，可以放在外面一层打开的格子里。
typedef struct ImportedTable {
	ImportedCell *cells;
	int count, capacity;
	ImportedCell open;       // 打开的一格，content 为 NULL 时没有
	AttributedText *outer;   // 打开这一格之前的
	size_t outer_start;
	ParagraphStyle outer_paragraph;
} ImportedTable;

typedef struct TextImporter {
	AttributedText *text;   // 全部内容
	AttributedText *target; // 正在写入的，在表格中时为一格的内容
	size_t start;           // 这一段从哪里开始
	ParagraphStyle paragraph; // 这一段的样式，结束时使用
	bool ends_with_table;
	ImportedTable tables[TEXT_TABLE_DEPTH_LIMIT];
	int depth;              // 现在在几层表格中
} TextImporter;

bool text_importer_init(TextImporter *importer);
AttributedText *text_importer_finish(TextImporter *importer); // 去掉最后多余的换行，并释放其他内容
void text_importer_add(TextImporter *importer, const char *string, size_t length, TextStyle style);
void text_importer_add_image(TextImporter *importer, const void *data, size_t size, float width, float height, TextStyle style);
bool text_importer_is_empty(const TextImporter *importer); // 这一段还没有内容
void text_importer_end_paragraph(TextImporter *importer, TextStyle style); // style 用于没有内容的一段
bool text_importer_begin_table(TextImporter *importer); // 之后的格子属于它，直到 text_importer_end_table。太深时返回 false
bool text_importer_has_open_cell(const TextImporter *importer); // 最里面的表格有打开的格子
void text_importer_begin_cell(TextImporter *importer, int row, int column, int row_span, int column_span, TextTableCellStyle style);
AttributedText *text_importer_take_cell(TextImporter *importer); // 结束打开的一格，返回它的内容，由调用者之后放进去。没有时返回 NULL
void text_importer_end_cell(TextImporter *importer);
void text_importer_add_cell(TextImporter *importer, AttributedText *content, int row, int column, int row_span, int column_span, TextTableCellStyle style); // 已经有内容的一格，持有 content
// 最里面一层收到的格子组成表格。fractions 为每一列占的比例，可以为 NULL。
void text_importer_end_table(TextImporter *importer, const float *fractions, int column_count);

// 写出时使用，内存不足时 failed 为真，之后的都忽略。
typedef struct TextBuffer {
	char *data;
	size_t length, capacity;
	bool failed;
} TextBuffer;

void text_buffer_add(TextBuffer *buffer, const char *string, size_t length);
void text_buffer_print(TextBuffer *buffer, SDL_PRINTF_FORMAT_STRING const char *format, ...) SDL_PRINTF_VARARG_FUNC(2);
char *text_buffer_finish(TextBuffer *buffer, size_t *length);

// 依次处理每一段。length 不包括换行符。
typedef struct ExportedParagraph {
	size_t start, length;
	ParagraphStyle style;
	int number;                 // 列表中的第几项
	const TextTableCell *previous_cell, *next_cell; // 前后两段所在的格子
	bool last;                  // 后面没有换行符
} ExportedParagraph;

typedef struct TextExporter {
	const AttributedText *text;
	size_t next;
	int numbers[16]; // 每一级现在的编号
	TextListMarker markers[16];
	bool finished;
} TextExporter;

bool text_exporter_next(TextExporter *exporter, ExportedParagraph *paragraph);
void *text_export_png(SDL_Surface *image, size_t *size); // 用 SDL_free 释放
bool text_color_is_default(SDL_Color color); // 接近黑色
bool text_font_is_monospaced(const char *name);
