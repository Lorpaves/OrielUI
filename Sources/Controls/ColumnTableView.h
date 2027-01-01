#pragma once
#include "TableView.h"

typedef struct ColumnTableView ColumnTableView;

// 与 NSTableView.Style 相同。
typedef enum ColumnTableStyle {
	COLUMN_TABLE_STYLE_INSET,       // 左右留出 10，选中的行有圆角，默认
	COLUMN_TABLE_STYLE_FULL_WIDTH,  // 占满整行
	COLUMN_TABLE_STYLE_SOURCE_LIST  // 侧边栏，没有底色，上下留得更多
} ColumnTableStyle;

// 其中一列，用法与 NSTableColumn 相同。直接修改 min_width、max_width、alignment 和 sortable 之后不需要通知。
typedef struct TableColumn {
	char *title;     // 只读，用 column_table_view_set_title 修改
	float width;     // 用户拖动后改变，可以保存下来，用 column_table_view_set_width 恢复
	float min_width, max_width; // 用户能拖动到的范围，默认为 10 和不限制（0）
	float alignment; // 内容和标题的位置，0 靠左，0.5 居中，1 靠右，如大小和数量。默认为 0
	bool sortable;   // 点标题时排序，默认开启，只在设置了 on_sort 时有效
	bool hidden;     // 用 column_table_view_set_hidden 修改

	// 以下由 ColumnTableView 管理。
	float x, shown_width; // 相对于行的左边。最后一列填满剩余的空间，所以可能比 width 宽
} TableColumn;

// 多列表格，用法与基于视图的 NSTableView 相同，外观和操作与 macOS 27 一致，三个平台都一样。
//
//	static int SDLCALL get_count(ColumnTableView *table) { return file_count; }
//	static View *SDLCALL get_cell(ColumnTableView *table, int row, int column, View *reused) {
//		return column_table_view_text_cell(reused, column == 0 ? files[row].name : files[row].date);
//	}
//	static void SDLCALL sort(ColumnTableView *table, int column, bool ascending) { sort_files(column, ascending); table_view_reload(&table->rows); }
//
//	ColumnTableView *table = column_table_view_create();
//	column_table_view_add_column(table, "名称", 200);
//	column_table_view_add_column(table, "修改日期", 140);
//	table->row_count = get_count;
//	table->view_for_cell = get_cell;
//	table->on_sort = sort;
//
// 列用添加时返回的编号表示，用户拖动标题改变顺序之后也不变。只创建看得见的行，几十万行也可以。
// 行的操作使用 rows，如 table_view_reload、table_view_insert_rows、table_view_select、allows_multiple_selection 和 dragging。
// 拖动两个标题之间改变宽度，双击时适合内容。列的总宽度放不下时可以横向滚动。
struct ColumnTableView {
	View base;
	TableView rows;     // 全部的行。row_count、cell_for_row、on_select 和 userdata 由 ColumnTableView 使用
	int column_count;   // 只读
	TableColumn *columns; // 只读，按编号排列
	int (SDLCALL *row_count)(ColumnTableView *table);
	// 返回第 row 行、编号为 column 的一列显示的视图，返回后由表格持有，在行中上下居中。
	// reused 为这一列之前显示的视图，没有时为 NULL，修改它的内容再返回，滚动时才不需要重新创建。
	View *(SDLCALL *view_for_cell)(ColumnTableView *table, int row, int column, View *reused);
	void (SDLCALL *on_select)(ColumnTableView *table, int row);       // 与 TableView 的 on_select 相同
	void (SDLCALL *on_double_click)(ColumnTableView *table, int row); // 与 NSTableView 的 doubleAction 相同，如打开文件
	// 点标题之后调用，这时已经显示箭头，在里面排序数据再重新读取。再点同一列时反过来。
	void (SDLCALL *on_sort)(ColumnTableView *table, int column, bool ascending);
	void (SDLCALL *on_columns_change)(ColumnTableView *table); // 用户改变了列的宽度或顺序，松开之后调用

	ColumnTableStyle style;     // 用 column_table_view_set_style 修改
	bool shows_header;          // 用 column_table_view_set_shows_header 修改，默认开启
	bool alternates_rows;       // 隔行有底色，用 column_table_view_set_alternates_rows 修改，默认关闭
	bool allows_column_reordering, allows_column_resizing; // 默认开启
	int sorted_column;          // 只读，显示箭头的一列，没有时为 -1，用 column_table_view_set_sort 修改
	bool sort_ascending;        // 只读

	// 以下由 ColumnTableView 管理。
	View header;
	int *order;                 // 从左到右依次为哪一列
	ViewResponder row_responder; // 在 TableView 的基础上增加双击，原来的为 super_responder
	const ViewResponder *super_responder;
	struct { int column, divider; float start_x, grab, start_width, shift; bool moved; } drag; // 正在按住的标题，没有时为 -1
};

ColumnTableView *column_table_view_create(void);
static inline View *column_table_view_as_view(ColumnTableView *table) { return table ? &table->base : NULL; }
static inline TableView *column_table_view_get_rows(ColumnTableView *table) { return table ? &table->rows : NULL; }
void column_table_view_init(ColumnTableView *table);

// 在最右边添加一列，返回它的编号，从 0 开始，内存不足时返回 -1。复制 title。之后不能移除，不需要时隐藏。
int column_table_view_add_column(ColumnTableView *table, const char *title, float width);
TableColumn *column_table_view_get_column(const ColumnTableView *table, int column); // 添加列之后失效，没有时为 NULL
bool column_table_view_set_title(ColumnTableView *table, int column, const char *title);
void column_table_view_set_width(ColumnTableView *table, int column, float width);
void column_table_view_set_hidden(ColumnTableView *table, int column, bool hidden);
void column_table_view_move_column(ColumnTableView *table, int column, int position); // 移到从左边数第几个，从 0 开始，包括隐藏的
int column_table_view_get_position(const ColumnTableView *table, int column);
void column_table_view_size_to_fit(ColumnTableView *table, int column); // 适合标题和看得见的内容，与双击分隔线相同
void column_table_view_set_sort(ColumnTableView *table, int column, bool ascending); // 只改变箭头，不调用 on_sort。-1 表示没有

void column_table_view_set_style(ColumnTableView *table, ColumnTableStyle style);
void column_table_view_set_shows_header(ColumnTableView *table, bool shows_header);
void column_table_view_set_alternates_rows(ColumnTableView *table, bool alternates_rows);

// 在 view_for_cell 中使用，显示一行文字，放不下时显示省略号，行选中时变成白色。复制 text。
View *column_table_view_text_cell(View *reused, const char *text);
// 正在显示的单元格，不在屏幕上时返回 NULL。
View *column_table_view_get_cell(const ColumnTableView *table, int row, int column);
