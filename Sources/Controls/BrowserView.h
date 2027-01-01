#pragma once
#include "ColumnTableView.h"

typedef struct BrowserView BrowserView;

// 多栏浏览，用法与 NSBrowser 相同，像访达的分栏视图：选中一项之后，右边出现一栏显示它里面的内容。数据的提供方式与 OutlineView 相同。
//
//	static int SDLCALL count(BrowserView *browser, void *item) { return item ? ((Folder *)item)->count : root->count; } // item 为 NULL 时是第一栏
//	static void *SDLCALL child(BrowserView *browser, void *item, int index) { return (item ? (Folder *)item : root)->children[index]; }
//	static const char *SDLCALL title(BrowserView *browser, void *item) { return ((Folder *)item)->name; }
//
//	BrowserView *browser = browser_view_create();
//	browser->child_count = count;
//	browser->child_at = child;
//	browser->title_for_item = title;
//	browser_view_reload(browser);
//
// item 为应用自己的指针，不会读取指向的内容，不能为 NULL。左右方向键在栏之间移动，上下键在一栏中选择。
// 每一栏至少 column_width 宽，平分全部宽度，放不下时横向滚动到最后一栏。
struct BrowserView {
	View base;
	int (SDLCALL *child_count)(BrowserView *browser, void *item);
	void *(SDLCALL *child_at)(BrowserView *browser, void *item, int index);
	const char *(SDLCALL *title_for_item)(BrowserView *browser, void *item); // 返回之后立即复制
	View *(SDLCALL *image_for_item)(BrowserView *browser, void *item); // 可以省略。返回新创建的 16×16 的图标，由控件持有，可以为 NULL
	bool (SDLCALL *is_leaf)(BrowserView *browser, void *item); // 右边没有箭头，选中后不出现下一栏。省略时，没有子项的都是
	void (SDLCALL *on_select)(BrowserView *browser, void *item);       // 用户改变选择之后调用，可以释放控件自己
	void (SDLCALL *on_double_click)(BrowserView *browser, void *item); // 如打开文件
	float column_width; // 默认为 140

	// 以下由 BrowserView 管理。
	struct ScrollView *scroll;
	struct BrowserColumn **columns;
	int column_count;  // 只读，正在显示几栏
	bool reveals_last; // 布局之后滚动到最后一栏
};

BrowserView *browser_view_create(void);
static inline View *browser_view_as_view(BrowserView *browser) { return browser ? &browser->base : NULL; }
void browser_view_reload(BrowserView *browser);             // 重新读取全部，只剩第一栏，没有选择
void browser_view_reload_column(BrowserView *browser, int column); // 重新读取一栏，去掉后面的几栏和它的选择
void *browser_view_get_selected_item(const BrowserView *browser);  // 最后一栏中选中的，没有时为前一栏的，都没有时为 NULL
void *browser_view_get_item(const BrowserView *browser, int column); // 这一栏中选中的，没有时为 NULL
// 依次选中每一栏中的一项，与用户依次点击相同，不调用 on_select。有一项找不到时停在那里，返回 false。
bool browser_view_select_path(BrowserView *browser, void *const *items, int count);
