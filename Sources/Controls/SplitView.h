#pragma once
#include "View/View.h"

typedef struct SplitView SplitView;

// 与 NSSplitView.DividerStyle 的前两种相同。
typedef enum SplitDividerStyle {
	SPLIT_DIVIDER_THIN, // 一条细线，宽 1，左右各 2 以内都可以拖动
	SPLIT_DIVIDER_THICK // 宽 9 的空白，中间有一个圆点
} SplitDividerStyle;

// 其中一栏的设置，与 NSSplitViewItem 相同。跟随这一栏的视图，移除视图之后不能再使用。
// 直接修改之后调用 view_set_needs_layout，或者使用下面的 split_item_set_*。
typedef struct SplitItem {
	View *view;      // 只读
	float thickness; // 现在的宽度，上下排列时为高度。收起后保留，展开时恢复。可以保存下来，下次用 split_item_set_thickness 恢复
	float minimum_thickness, maximum_thickness; // 默认为 0，最大的一项为 0 时不限制
	// 整体变大或变小时，数值最小的一栏先改变，相同的按比例改变，与 holdingPriority 相同，默认为 250。
	float holding_priority;
	bool can_collapse; // 默认关闭。打开后，拖到最小宽度的一半以下时收起，再从边上拖出来就展开
	bool collapsed;    // 只读，用 split_view_set_collapsed 修改

	// 以下由 SplitView 管理。
	bool sized, pinned; // 已经分配过大小，以及刚刚由 split_item_set_thickness 指定
	bool sliding;       // 正在移出去，之后隐藏
	Uint64 slide_end;
} SplitItem;

// 分栏，拖动分隔线调整每一栏的大小，用法与 NSSplitView 和 NSSplitViewController 相同，三个平台都一样。
//
//	SplitView *split = split_view_create();
//	split_view_add_sidebar(split, table_view_as_view(list)); // 可以收起，整体变大时宽度不变
//	split_view_add_item(split, detail);
//	window_set_content_view(window, split_view_as_view(split));
//
// 默认左右排列，用 view_set_axis 改为 AXIS_VERTICAL 时上下排列。第一次显示时，固定大小的视图使用自己的大小，其他的平分剩余的空间。
// 每一栏占满另一个方向，超出的内容会裁剪。大小默认占满可用的空间。直接用 view_add_subview 添加的视图也是一栏。
struct SplitView {
	View base;
	SplitDividerStyle divider_style; // 默认为细线，与 NSSplitViewController 相同，用 split_view_set_divider_style 修改
	SDL_Color divider_color;         // 细线的颜色，a 为 0 时使用系统的分隔线，用 split_view_set_divider_color 修改
	void (SDLCALL *on_resize)(SplitView *split); // 用户拖动时，每次改变之后调用。里面可以增删视图，也可以释放自己
	void (SDLCALL *on_collapse)(SplitView *split, SplitItem *item); // 用户通过拖动收起或展开一栏之后调用，在 on_resize 之前，里面不能释放自己

	// 正在拖动的分隔线，由 SplitView 管理。
	struct { View *before, *after; float start, span, grab, thickness[2]; } drag;
};

SplitView *split_view_create(void);
static inline View *split_view_as_view(SplitView *split) { return split ? &split->base : NULL; }
void split_view_init(SplitView *split);

// 在末尾添加一栏，持有 view。内存不足时返回 NULL。
SplitItem *split_view_add_item(SplitView *split, View *view);
// 侧边栏，与 sidebarWithViewController: 相同：最小宽度为 144，可以收起，整体改变大小时最后才改变。
SplitItem *split_view_add_sidebar(SplitView *split, View *view);
SplitItem *split_view_get_item(const SplitView *split, int index);   // 从 0 开始，包括收起的，没有时为 NULL
SplitItem *split_view_find_item(const SplitView *split, View *view); // view 不是其中一栏时为 NULL
// 收起或展开，不调用 on_collapse。animated 时最边上的一栏向外移动，用时 0.25 秒，与系统相同。
void split_view_set_collapsed(SplitView *split, SplitItem *item, bool collapsed, bool animated);
void split_view_set_divider_style(SplitView *split, SplitDividerStyle style);
void split_view_set_divider_color(SplitView *split, SDL_Color color);

void split_item_set_thickness(SplitItem *item, float thickness); // 其他栏让出或填满空间
void split_item_set_minimum_thickness(SplitItem *item, float thickness);
void split_item_set_maximum_thickness(SplitItem *item, float thickness);
