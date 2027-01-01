#pragma once
#include "AttributedText.h"

// 富文本中的表格，用法与 NSTextTable 和 NSTextTableBlock 相同。每一格是一段或几段文字，段落样式的 cell 指向它所在的格子，
// 从左到右、从上到下依次排列，里面可以有列表和图片。只有 TextView 和 TextLayoutManager 显示。
//
//	TextTable *table = text_table_create(2);
//	for (int i = 0; i < 4; i++) {
//		TextTableCell *cell = text_table_cell_create(table, i / 2, i % 2, 1, 1, text_table_default_style());
//		attributed_text_append_cell(text, cell, contents[i]);
//		text_table_cell_release(cell);
//	}
//	text_table_release(table);
typedef struct TextTable TextTable;

enum { TEXT_TABLE_COLUMN_LIMIT = 64, TEXT_TABLE_SPAN_LIMIT = 1000, TEXT_TABLE_DEPTH_LIMIT = 8 };

typedef enum TextVerticalAlignment {
	TEXT_VERTICAL_TOP,
	TEXT_VERTICAL_MIDDLE,
	TEXT_VERTICAL_BOTTOM
} TextVerticalAlignment;

typedef struct TextTableCellStyle {
	SDL_Color background;   // a 为 0 时没有
	SDL_Color border_color;
	float border_width, padding;
	TextVerticalAlignment alignment; // 比旁边的矮时，内容放在哪里
} TextTableCellStyle;

// 一格。创建之后不能修改，需要时换成新的，撤销才能恢复。
struct TextTableCell {
	TextTable *table;
	int row, column;          // 从 0 开始
	int row_span, column_span; // 占据几行几列
	TextTableCellStyle style;
	int references;
};

TextTable *text_table_create(int column_count); // 返回一份引用，最多 TEXT_TABLE_COLUMN_LIMIT 列
TextTable *text_table_retain(TextTable *table);
void text_table_release(TextTable *table);
int text_table_get_column_count(const TextTable *table);
TextTable *text_table_create_copy(const TextTable *table, const TextTableCell *container); // 列宽和边框相同的新表格，放在 container 里面
// 表格放在另一个表格的一格里面时，为那一格，多持有一份引用，与 NSParagraphStyle 的 textBlocks 有几个时相同。在放进文字之前设置。
// 一般不需要调用，把有表格的内容交给 attributed_text_append_cell 时自动设置。超过 TEXT_TABLE_DEPTH_LIMIT 层时返回 false。
bool text_table_set_container(TextTable *table, const TextTableCell *container);
const TextTableCell *text_table_get_container(const TextTable *table); // 没有时返回 NULL
int text_table_cell_get_depth(const TextTableCell *cell);              // 在第几层表格中，最外面为 1，NULL 为 0
const TextTableCell *text_table_cell_get_ancestor(const TextTableCell *cell, const TextTable *table); // cell 在 table 中的哪一格，包括它自己，不在时返回 NULL
bool text_table_cell_contains(const TextTableCell *cell, const TextTableCell *other);                 // other 是 cell 自己，或者在它里面
// 以下在放进文字之前设置。width 包括边框和边距，is_fraction 为真时是占整个表格的比例。没有设置的列平分剩下的宽度。
void text_table_set_column_width(TextTable *table, int column, float width, bool is_fraction);
float text_table_get_column_width(const TextTable *table, int column, bool *is_fraction); // 0 表示没有设置
void text_table_set_collapses_borders(TextTable *table, bool collapses); // 相邻两格共用一条边框，默认开启
bool text_table_collapses_borders(const TextTable *table);

TextTableCellStyle text_table_default_style(void); // 1 点宽的细线，边距为 4
TextTableCell *text_table_cell_create(TextTable *table, int row, int column, int row_span, int column_span, TextTableCellStyle style); // 返回一份引用
TextTableCell *text_table_cell_retain(const TextTableCell *cell);
void text_table_cell_release(const TextTableCell *cell);

// 在末尾添加一格，content 可以为 NULL，可以有几段，也可以有表格。需要时先换行，末尾总有换行符。
bool attributed_text_append_cell(AttributedText *text, const TextTableCell *cell, const AttributedText *content);
// 原来在 from 里面的内容改为在 to 里面，其中的表格换成同样的新表格，不会与原来的连在一起。
// 都可以为 NULL，表示不在表格中。太深的表格只留下文字。内存不足时返回 false。
bool attributed_text_move_tables(AttributedText *text, const TextTableCell *from, const TextTableCell *to);

typedef enum TextTableEdit {
	TEXT_TABLE_INSERT_ROW_ABOVE,
	TEXT_TABLE_INSERT_ROW_BELOW,
	TEXT_TABLE_INSERT_COLUMN_BEFORE,
	TEXT_TABLE_INSERT_COLUMN_AFTER,
	TEXT_TABLE_REMOVE_ROWS,
	TEXT_TABLE_REMOVE_COLUMNS,
	TEXT_TABLE_MERGE_CELLS, // 选中的几格合并为一格，不能组成矩形时没有效果
	TEXT_TABLE_SPLIT_CELL,
	TEXT_TABLE_REMOVE
} TextTableEdit;

// 修改之后的整个表格。text 只有这个表格，first 和 last 为选中的第一格和最后一格。*focus 为光标应当在的位置。
// 全部删除之后为空的内容，没有效果时返回 NULL。
AttributedText *text_table_create_edited(const AttributedText *text, TextTableEdit edit, const TextTableCell *first, const TextTableCell *last, size_t *focus);
AttributedText *text_table_create_restyled(const AttributedText *text, TextTableCellStyle style, const TextTableCell *first, const TextTableCell *last);
AttributedText *text_table_create_blank(int row_count, int column_count);
AttributedText *text_table_create_resized(const AttributedText *text, const TextTable *table, const float *widths); // 每一列换成固定的宽度
