#pragma once
#include "View/View.h"

// 菜单，用法与 NSMenu 相同。设置给视图的 menu 后，点右键就会弹出，也可以用 menu_pop_up 自己弹出：
//
//	Menu *menu = menu_create();
//	menu_add_item(menu, "打开", open_file, SDLK_O); // 右边显示 ⌘O
//	menu_add_separator(menu);
//	MenuItem *item = menu_add_item(menu, "显示边栏", toggle_sidebar, 0);
//	item->state = MENU_ITEM_ON;                     // 前面显示对勾
//	row->menu = menu;
//
// 画在窗口以内，放不下时换到另一边，不能超出窗口。比窗口高时，用滚轮、触控板或者停在上下的箭头上滚动。
typedef struct MenuItem MenuItem;

typedef enum MenuItemState {
	MENU_ITEM_OFF,
	MENU_ITEM_ON,   // 对勾
	MENU_ITEM_MIXED // 横线，表示只有一部分打开
} MenuItemState;

struct MenuItem {
	char *title; // 借用的 UTF-8 字符串
	void (SDLCALL *action)(MenuItem *item); // 菜单关闭之后调用，里面可以增删视图，也可以销毁菜单
	void *userdata;
	// 快捷键，没有时为 0。默认配合 Command（其他系统为 Ctrl），菜单打开时按下等于点击。
	SDL_Keycode key_equivalent;
	SDL_Keymod key_equivalent_modifiers;
	MenuItemState state;
	bool enabled; // 默认开启
	bool hidden;
	bool is_separator;
	Menu *submenu; // 子菜单，随这个菜单一起销毁

	Menu *menu;    // 所在的菜单
	MenuItem *next;
};

struct Menu {
	MenuItem *first_item, *last_item;
	void (SDLCALL *needs_update)(Menu *menu); // 与 menuNeedsUpdate: 相同，每次弹出之前调用，可以在这里增删和修改菜单项
	void (SDLCALL *did_close)(Menu *menu);    // 与 menuDidClose: 相同，在菜单项的 action 之前调用
	void *userdata;
	View *view;    // 在哪个视图上弹出的
	bool is_open;
};

Menu *menu_create(void);
void menu_destroy(Menu *menu); // 不能在 needs_update 中调用
// title 为借用的字符串。返回的指针在菜单销毁或移除之前有效。
MenuItem *menu_add_item(Menu *menu, char *title, void (SDLCALL *action)(MenuItem *item), SDL_Keycode key_equivalent);
MenuItem *menu_add_separator(Menu *menu);
void menu_remove_all_items(Menu *menu);

// 在 view 上弹出，point 为菜单左上角，与 view 的 x、y 使用同一坐标。之后需要重新 view_draw，在按钮的 on_click 中调用时会自动绘制。
//
//	menu_pop_up(menu, &button->base, (SDL_FPoint){button->base.x, button->base.y + button->base.height + 4});
void menu_pop_up(Menu *menu, View *view, SDL_FPoint point);
void menu_cancel_tracking(void); // 立即关闭正在显示的菜单，不执行任何一项
