#pragma once
#include "Control.h"
#include "View/View.h"

typedef struct TabView TabView;

// 标签在哪里，与 NSTabView.TabPosition 相同。
typedef enum TabPosition {
	TAB_POSITION_TOP,
	TAB_POSITION_BOTTOM,
	TAB_POSITION_NONE // 没有标签，由应用用 tab_view_select_index 切换，如另外放一个列表
} TabPosition;

// 标签页，用法与 NSTabView 相同，外观和操作与 macOS 27 一致，三个平台都一样。
//
//	static void SDLCALL show_page(TabView *tabs, int index) { page = index; }
//
//	TabView *settings = tab_view_create();
//	tab_view_add_tab(settings, "通用", general); // 持有 general，返回之后可以 view_release 自己的
//	tab_view_add_tab(settings, "外观", appearance);
//	settings->on_select = show_page;
//
// 自动选中第一页。只有选中的一页在视图树中，切换时保留其他页的状态。大小默认占满可用的空间，改为 SIZING_RULE_FIT 时跟随选中的一页。
// 点标签后松开才切换，也可以按住滑到另一个上松开。为第一响应者时，用左右方向键切换。默认只在系统打开“键盘导航”后才能用 Tab 切换到。
struct TabView {
	View base;
	int tab_count;      // 只读
	int selected_index; // 只读，用 tab_view_select_index 修改，没有时为 -1
	// 用户切换之前调用，返回 false 时不切换，如还有没有保存的内容，与 tabView:shouldSelectTabViewItem: 相同。
	bool (SDLCALL *should_select)(TabView *tabs, int index);
	void (SDLCALL *on_select)(TabView *tabs, int index); // 用户切换之后调用。里面可以增删视图，也可以释放自己

	TabPosition position;     // 用 tab_view_set_position 修改
	bool bordered;            // 是否有边框和底色，默认开启，用 tab_view_set_bordered 修改
	ControlSize control_size; // 用 tab_view_set_control_size 修改。CONTROL_SIZE_EXTRA_LARGE 与标准大小相同，与系统一致

	// 以下由 TabView 管理。
	View bar, pill;  // 全部标签，以及选中的一个下面的液态玻璃
	View page;       // 放置选中的一页
	bool tracking;   // 从标签上按下，还没有松开
	int pressed_index;
	struct PathCache *corner_caches[2];
};

TabView *tab_view_create(void);
static inline View *tab_view_as_view(TabView *tabs) { return tabs ? &tabs->base : NULL; }
void tab_view_init(TabView *tabs);
void tab_view_deinit(TabView *tabs);

// 在末尾添加一页，返回它的编号，内存不足时返回 -1。复制 label，持有 view。view 可以为 NULL。
int tab_view_add_tab(TabView *tabs, const char *label, View *view);
void tab_view_remove_tab(TabView *tabs, int index); // 移除选中的一页时，改为选中旁边的
bool tab_view_set_label(TabView *tabs, int index, const char *label);
const char *tab_view_get_label(const TabView *tabs, int index); // 返回借用的文字，没有这一页时为 NULL
View *tab_view_get_tab_view(const TabView *tabs, int index);    // 返回借用的视图
// 切换到这一页，标签下面的玻璃平滑地移过去，内容立即改变。不调用 should_select 和 on_select。
void tab_view_select_index(TabView *tabs, int index);

void tab_view_set_position(TabView *tabs, TabPosition position);
void tab_view_set_bordered(TabView *tabs, bool bordered);
void tab_view_set_control_size(TabView *tabs, ControlSize size);
