#pragma once
#include "ColumnTableView.h"

typedef struct OutlineView OutlineView;

// 树形列表，用法与 NSOutlineView 相同，外观和操作与 macOS 27 一致，三个平台都一样。
//
//	static int SDLCALL count(OutlineView *outline, void *item) { return item ? ((Folder *)item)->count : 1; } // item 为 NULL 时是最外层
//	static void *SDLCALL child(OutlineView *outline, void *item, int index) { return item ? ((Folder *)item)->children[index] : root; }
//	static View *SDLCALL cell(OutlineView *outline, void *item, int column, View *reused) { return column_table_view_text_cell(reused, ((Folder *)item)->name); }
//
//	OutlineView *outline = outline_view_create();
//	outline->child_count = count;
//	outline->child_at = child;
//	outline->view_for_cell = cell;
//	outline_view_expand_item(outline, root, false);
//
// item 为应用自己的指针，用来区分不同的项，不会读取指向的内容，也可以是编号转换成的指针，但不能为 NULL，同时只能出现在一个地方。
// 点三角或者按左右方向键展开和收起，按住 Option（其他系统为 Alt）时包括里面的全部。收起再展开时，里面仍然是原来的样子。
// 只有一列时没有表头。需要多列时，用 column_table_view_add_column(&outline->table, …) 添加，三角在第 1 列。
// 行的选择和其他设置使用 table 和 table.rows，行号用 outline_view_get_item 和 outline_view_get_row 换算。
struct OutlineView {
	union {
		View base;
		ColumnTableView table; // row_count、view_for_cell、on_select 和 on_double_click 由 OutlineView 使用
	};
	int (SDLCALL *child_count)(OutlineView *outline, void *item);
	void *(SDLCALL *child_at)(OutlineView *outline, void *item, int index);
	bool (SDLCALL *is_expandable)(OutlineView *outline, void *item); // 是否有三角。省略时，有子项的才有
	// 返回 item 在这一列显示的视图，返回后由列表持有。reused 为之前显示的视图，与 ColumnTableView 的 view_for_cell 相同。
	View *(SDLCALL *view_for_cell)(OutlineView *outline, void *item, int column, View *reused);
	void (SDLCALL *on_select)(OutlineView *outline, void *item);       // 用户改变选择之后调用，item 为点击的一项
	void (SDLCALL *on_double_click)(OutlineView *outline, void *item);
	void (SDLCALL *on_expand)(OutlineView *outline, void *item, bool expanded); // 用户展开或收起之后调用

	// 以下由 OutlineView 管理。
	struct OutlineRow *items; // 看得到的全部的项，与行一一对应
	int item_count, item_capacity;
	void **expanded;          // 展开过的项，包括现在看不到的
	int expanded_count, expanded_capacity;
	bool loaded;
};

OutlineView *outline_view_create(void);
static inline View *outline_view_as_view(OutlineView *outline) { return outline ? &outline->base : NULL; }
static inline ColumnTableView *outline_view_get_table(OutlineView *outline) { return outline ? &outline->table : NULL; }
void outline_view_init(OutlineView *outline);

void outline_view_reload(OutlineView *outline); // 重新读取全部，保留展开的项和选择的行号
// 子项增加或减少之后调用，重新读取 item 和它的子项，NULL 为全部。选择的项仍然选中。
void outline_view_reload_item(OutlineView *outline, void *item);
// 不调用 on_expand。item 为 NULL 时为全部最外层的项，includes_children 时包括里面的全部。放在 animation_begin 和 animation_end 之间时带动画。
// 展开看不到的项时先记住，外层展开后就能看到。
void outline_view_expand_item(OutlineView *outline, void *item, bool includes_children);
void outline_view_collapse_item(OutlineView *outline, void *item, bool includes_children);
bool outline_view_is_expanded(const OutlineView *outline, const void *item);

void *outline_view_get_item(OutlineView *outline, int row);        // 没有时为 NULL
int outline_view_get_row(OutlineView *outline, const void *item);  // 现在看不到时为 -1
int outline_view_get_level(OutlineView *outline, int row);         // 最外层为 0
void *outline_view_get_parent(OutlineView *outline, const void *item); // 最外层的项，或者看不到时为 NULL
void *outline_view_get_selected_item(OutlineView *outline);        // 选择了多项时为其中一项
bool outline_view_select_item(OutlineView *outline, const void *item); // 看不到时不选择，NULL 为全部取消。不调用 on_select
