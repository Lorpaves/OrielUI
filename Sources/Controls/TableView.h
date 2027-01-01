#pragma once
#include "Foundation/StringPool.h"
#include "ScrollView.h"
#include "View/Dragging.h"

// 只创建看得见的行的列表，用法与 UITableView 相同，几十万行也只有十几个视图。
// 滚出去的行会留下来重复使用，滚动时不需要重新布局。
//
//	static int SDLCALL get_row_count(TableView *table) { return 100000; }
//
//	static View *SDLCALL get_cell(TableView *table, int row) {
//		Label *label = (Label *)table_view_dequeue(table, "cell"); // 优先使用滚出去的行
//		if (!label) label = label_create(NULL);
//		label_set_text(label, titles[row]); // 重复使用的行还留着之前的内容，每一项都要设置
//		return &label->base;
//	}
//
//	table_view_init(&table);
//	table.row_count = get_row_count;
//	table.cell_for_row = get_cell;
//	view_add_subview(root, &table.base);
//
// 行与行之间的距离用 base.spacing，四周的距离用 base.padding。总高度超过约 800 万时，位置会不够精确。
typedef struct TableView TableView;

#define TABLE_AUTOMATIC_HEIGHT -1.0f

// 与 NSTableViewDropOperation 相同。
typedef enum TableDropOperation {
	TABLE_DROP_ON,   // 放到这一行上，这一行显示为选中
	TABLE_DROP_ABOVE // 插到这一行前面，显示一条线。为行数时插到最后
} TableDropOperation;

// 拖动排序和拖放，方法与 UITableViewDataSource 和 NSTableViewDataSource 相同，都可以省略。写成 static const，可以由多个列表共用。
//
//	static void SDLCALL move_row(TableView *table, int from, int to) { … 从 items 中取出 from，再放到 to … }
//	static const TableDragging dragging = {.move_row = move_row};
//	table.dragging = &dragging;
//
// 可以拖动的行松开后才选中，按住移动时不改变选择。拖动选中的几行之一时，几行一起拖动。
typedef struct TableDragging {
	// 设置后可以拖动排序，其他行会让开。松开后调用，这时把数据中的 from 移到 to（先取出再放入），不需要再通知列表。
	// 拖动几行时依次调用几次。里面不能销毁列表。
	void (SDLCALL *move_row)(TableView *table, int from, int to);
	bool (SDLCALL *can_move_row)(TableView *table, int row); // 默认除了标题都可以。标题总是不能拖动
	// 限制能放的位置，如只能在同一组中移动，与 targetIndexPathForMoveFromRowAtIndexPath: 相同。
	// proposed 为松开后 row 将在第几行，返回允许的位置。
	int (SDLCALL *target_row)(TableView *table, int row, int proposed);

	// 设置后可以拖到其他视图和应用，与 pasteboardWriterForRow: 相同：填写 item 的 text、url 或 file，返回 false 时不能拖动这一行。
	// 其中的文字会立即复制。没有设置 image 时使用这一行的样子。
	bool (SDLCALL *item_for_row)(TableView *table, int row, DraggingItem *item);
	DragOperation within_application, outside_application; // 允许的操作
	// 放到其他地方，或者取消之后调用。rows 为拖动的行，从小到大。operation 为 DRAG_OPERATION_MOVE 时应该移除它们。
	void (SDLCALL *ended)(TableView *table, const int *rows, int count, DragOperation operation);

	// 接收其他地方的内容，types 为接收的种类。拖动排序不需要设置。
	DragTypes types;
	// 与 validateDrop: 相同，row 和 drop 为按指针的位置建议的，可以修改。返回松开后的操作，DRAG_OPERATION_NONE 表示不接受。
	DragOperation (SDLCALL *validate_drop)(TableView *table, const DraggingInfo *info, int *row, TableDropOperation *drop);
	// 松开，返回是否完成。一般在这里修改数据，再调用 table_view_insert_rows。
	bool (SDLCALL *accept_drop)(TableView *table, const DraggingInfo *info, int row, TableDropOperation drop);
} TableDragging;

typedef struct TableView {
	union {
		View base;
		ScrollView scroll;
	};

	// 数据改变后调用 table_view_reload。
	int (SDLCALL *row_count)(TableView *table);
	// 返回第 row 行显示的视图，宽度和高度由列表决定。返回后由列表持有，销毁列表时用 view_destroy 销毁。
	// 里面不能再调用 table_view_reload。
	View *(SDLCALL *cell_for_row)(TableView *table, int row);
	float row_height; // 默认 44，TABLE_AUTOMATIC_HEIGHT 表示由每一行的内容决定
	float estimated_row_height; // 自动行高的行显示之前估计的高度，默认 44。越接近实际，滚动条的位置越准
	// 每行高度不同时设置，代替 row_height，也可以返回 TABLE_AUTOMATIC_HEIGHT。不能使用 row 对应的视图。
	float (SDLCALL *height_for_row)(TableView *table, int row);
	// 哪些行是分组的标题，可以不设置。标题滚动到顶部后停住，直到被下一个标题推走，不能选择。
	// 标题需要不透明的背景，否则会与从下面经过的行重叠。
	bool (SDLCALL *is_header)(TableView *table, int row);
	float content_width; // 行的宽度，包括左右的 padding，不包括滚动条占用的一列，比自己宽时可以横向滚动，需要打开 scroll.horizontal。默认为 0，与自己一样宽
	void *userdata;

	// 点击或用方向键选择。选中的颜色画在行的下面，行有不透明的背景时看不到。
	bool allows_selection; // 默认开启
	// 可以选择多行，默认关闭。按住 Command（其他系统为 Ctrl）点击时逐行选择，按住 Shift 选择连续的一段，Command + A 全选。
	bool allows_multiple_selection;
	int selected_row; // 没有时为 -1，用 table_view_select 修改。选择了多行时为其中一行
	// 用户改变选择后调用，再次点击同一行时也会调用。row 为点击的行，选择多行时它可能刚刚取消选择。
	void (SDLCALL *on_select)(TableView *table, int row);
	// 设置 base.menu 后，右键点击时弹出，与 NSTableView 相同：clicked_row 为点击的行，在菜单的 needs_update 和 action 中使用，
	// 不会改变选择，点在空白处时为 -1。菜单打开时，这一行有边框。
	int clicked_row;
	SDL_Color selected_color;
	float selected_corner_radius;

	const TableDragging *dragging; // 拖动排序和拖放，默认为 NULL。直接修改时为借用，用 table_view_set_dragging 设置时会复制

	Uint32 row_transition; // 在动画中插入和删除行时的效果，ViewTransition 的组合，默认淡入淡出

	// 以下由 TableView 管理。
	bool loaded; // 行数和高度有效
	int count;
	// 以下三项在行高全部相同时为 NULL。
	float *heights;
	Uint8 *automatic; // 是否由内容决定高度
	double *sums;     // 树状数组，用来快速求出前若干行的高度之和
	struct TableCell *cells;
	int cell_count, cell_capacity;
	StringPool identifiers; // table_view_dequeue 用过的名称
	const char *requested; // cell_for_row 中最近一次 table_view_dequeue 的名称
	int showing_row;       // 正在询问内容的行
	int *headers;          // 全部标题，从小到大
	int header_count;
	int floating;          // 停在顶部的标题，没有时为 -1
	Uint8 *selected;       // 每一行是否选中，没有选择过多行时为 NULL
	int selected_count;
	int anchor_row, lead_row; // 按住 Shift 时，从 anchor_row 选择到 lead_row
	int acted_row;            // 最近一次点击的行
	struct { int row; bool top; } pending; // 正在滚动到的行，自动行高改变后需要重新计算位置。没有时为 -1
	// 正在插入和删除的行。
	struct { bool active; int row, inserted; double removed_height, moved; int shifted_first, shifted_last; double shifted; } change;
	struct TableDrag *drag; // 正在按下、拖动或接收拖放，没有用过时为 NULL
} TableView;

TableView *table_view_create(void);
static inline View *table_view_as_view(TableView *control) { return control ? &control->base : NULL; }
void table_view_init(TableView *table);

// 在 cell_for_row 中调用，返回一个可以重复使用的行，没有时返回 NULL，需要新建一个。
// identifier 用来区分不同样式的行，会复制一份。种类应该是固定的几个，不要每一行都不同。不调用它时，滚出去的行会直接销毁。
View *table_view_dequeue(TableView *table, const char *identifier);

// 复制整份 dragging，传入 NULL 时清除。
void table_view_set_dragging(TableView *table, const TableDragging *dragging);
void table_view_set_selected_style(TableView *table, SDL_Color color, float corner_radius); // 选中的行的背景

// 重新读取行数、行高和内容，之后需要重新 view_draw。滚动的位置不变。
void table_view_reload(TableView *table);
// 只重新读取一行的内容。自动行高时重新计算高度，放在 animation_begin 和 animation_end 之间时带动画。
void table_view_reload_row(TableView *table, int row);

// 插入或删除行：先修改数据，再调用一次，row 为第一行的位置。放在 animation_begin 和 animation_end 之间时带动画。
// 每次修改数据后都要立即调用，否则行数对不上，会改为重新读取全部内容。在看得见的部分以上增删时，看到的内容不动。
//
//	remove_item(row);
//	animation_begin(&table->base, ANIMATION_SMOOTH);
//	table_view_remove_rows(table, row, 1);
//	animation_end();
void table_view_insert_rows(TableView *table, int row, int count);
void table_view_remove_rows(TableView *table, int row, int count);
// 把 from 移到 to，与 moveRowAtIndex:toIndex: 相同：先修改数据（取出再放入），再调用。放在动画中时平滑地移动，保留选择。
void table_view_move_row(TableView *table, int from, int to);

// 只选中一行，-1 表示全部取消。不会调用 on_select，也不会滚动。返回 true 时需要重新 view_draw。
bool table_view_select(TableView *table, int row);

// 选择多行，需要先打开 allows_multiple_selection。
bool table_view_set_selected(TableView *table, int row, bool selected); // 不影响其他行
bool table_view_select_all(TableView *table);
bool table_view_is_selected(const TableView *table, int row);
int table_view_get_selected_count(const TableView *table);
// row 之后的下一个选中的行，没有时返回 -1。
//
//	for (int row = table_view_next_selected(table, -1); row >= 0; row = table_view_next_selected(table, row))
int table_view_next_selected(const TableView *table, int row);

// 平滑滚动最短的距离，让这一行完整显示。
void table_view_reveal_row(TableView *table, int row);
// 立即滚动，让这一行显示在最上面，有停在顶部的标题时在它下面。返回位置是否有变化。
bool table_view_scroll_to_row(TableView *table, int row);

// 正在显示的行，不在屏幕上时返回 NULL。
View *table_view_get_cell(const TableView *table, int row);
// view 在哪一行中，不在任何一行时返回 -1。用于行里的按钮被点击时。
int table_view_get_row(const TableView *table, const View *view);
