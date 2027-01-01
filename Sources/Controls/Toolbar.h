#pragma once
#include "Button.h"
#include "Menu.h"
#include "SearchField.h"

// 窗口的工具栏，用法与 NSToolbar 相同，外观与 macOS 27 一致。放在窗口内容的最上面：
//
//	Toolbar *toolbar = toolbar_create();
//	toolbar_add_button(toolbar, "返回", back_icon, go_back, NULL, NULL)->is_navigational = true;
//	toolbar_add_button(toolbar, "共享", share_icon, share, NULL, NULL);
//	toolbar_add_button(toolbar, "新建", plus_icon, add, NULL, NULL);
//	toolbar_add_search_field(toolbar, "搜索", search);
//	view_add_subview(window->content_view, toolbar_as_view(toolbar)); // 第一个子视图，下面再放其他内容
//	view_release(toolbar_as_view(toolbar));
//
// macOS 上自动与标题栏合为一体，左边让出三个按钮的位置，显示窗口的标题，拖动空白处可以移动窗口，双击时缩放。
// 其他系统上为标题栏下面的一行，不再重复显示标题。
//
// 标题占据剩下的宽度，各项从右往左排列。连续的几个按钮放在同一块玻璃上，用 toolbar_add_space 隔开。
// 放不下时，先缩短搜索框等可以变窄的，再把最后的几项收进右边的菜单。
typedef struct Toolbar Toolbar;

typedef enum ToolbarItemType {
	TOOLBAR_ITEM_VIEW,
	TOOLBAR_ITEM_SPACE,         // 隔开两边的按钮
	TOOLBAR_ITEM_FLEXIBLE_SPACE // 没有标题时占据剩下的宽度，有标题时与 SPACE 相同
} ToolbarItemType;

// 由 Toolbar 持有，直到移除。
typedef struct ToolbarItem {
	ToolbarItemType type; // 只读
	View *view;           // 只读
	char *label;          // 只读，显示在收起的菜单中，也是按钮的提示和读屏软件读出的名称
	// 以下可以在显示之前修改，之后修改需要 view_set_needs_layout。
	bool is_navigational;     // 在标题的左边，如后退和前进
	int visibility_priority;  // 放不下时先收起小的，相同时先收起后面的，与 NSToolbarItem 相同，默认为 0
	float min_width, max_width; // 宽度的范围，都为 0 时为适合内容的宽度
	Menu *menu;               // 借用，收起之后显示的子菜单，与 menuFormRepresentation 相同。没有时，按钮点击自己，其他视图不可用

	// 以下由 Toolbar 管理。
	View *platter; // 下面的玻璃，与相邻的按钮合在一起时只使用第一个的
	bool bordered, clipped;
	float width;
	struct ToolbarItem *next;
} ToolbarItem;

Toolbar *toolbar_create(void);
View *toolbar_as_view(Toolbar *toolbar);

// 标题默认与窗口的相同，为空字符串时不显示。副标题显示在下面，字小一些。都会复制。
void toolbar_set_title(Toolbar *toolbar, const char *title);
void toolbar_set_subtitle(Toolbar *toolbar, const char *subtitle);

// 以下添加到最后，失败时返回 NULL。image 为 16×16 的图标，可以是 Shape 或 Image，由工具栏持有，为 NULL 时显示 label。
ToolbarItem *toolbar_add_button(Toolbar *toolbar, const char *label, View *image, void (SDLCALL *action)(Button *button, void *context), void *context, void (SDLCALL *destroy_context)(void *context));
ToolbarItem *toolbar_add_search_field(Toolbar *toolbar, const char *label, SearchField *search); // 换成工具栏中的外观，宽度随窗口变化
ToolbarItem *toolbar_add_view(Toolbar *toolbar, const char *label, View *view); // 其他视图，如分段选择和下拉选择，保持自己的外观
ToolbarItem *toolbar_add_space(Toolbar *toolbar);
ToolbarItem *toolbar_add_flexible_space(Toolbar *toolbar);
void toolbar_remove_item(Toolbar *toolbar, ToolbarItem *item);
ToolbarItem *toolbar_get_first_item(const Toolbar *toolbar); // 之后的用 next
Button *toolbar_item_get_button(const ToolbarItem *item);    // 不是 toolbar_add_button 添加的为 NULL
