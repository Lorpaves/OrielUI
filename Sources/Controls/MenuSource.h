#pragma once
#include "Menu.h"

// 把 Menu 交给系统显示，由 Menu.c 和 MainMenu.c 使用，应用不需要。

// 在 view 所在的窗口中弹出系统的菜单，item 不为 NULL 时让它对准 point。返回 false 时没有，需要自己画。
bool menu_source_pop_up(Menu *menu, const MenuItem *item, View *view, SDL_FPoint point, bool is_context);
bool menu_source_uses_system(void); // 设置为总是自己画时为 false
void menu_source_cancel(void);              // 关闭弹出的菜单，立即调用 did_close
void menu_source_forget(const Menu *menu);  // menu 即将销毁

// 主菜单。get_item 依次返回最上面一级，contains 判断 target 是否为其中的菜单或菜单项，它可能已经销毁，只能比较指针。
typedef struct MainMenuSource {
	Menu *(*get_menu)(void);
	bool (*get_item)(int index, SystemMenuItem *item);
	bool (*contains)(const void *target);
	bool (SDLCALL *perform_key_equivalent)(View *view, const KeyPress *press);
} MainMenuSource;

// 显示在菜单栏中，有变化时再次调用。shown 为假时只有快捷键有效。返回是否有菜单栏。
bool menu_source_show_main(const MainMenuSource *source, bool shown);

// 在 Menu.c 中。显示和查找快捷键之前调用，与 NSMenu 的 update 相同：调用 needs_update，再更新 command 是否可用。view 可以为 NULL。
void menu_update(Menu *menu, View *view, bool is_context);
// 调用 needs_update 或 did_close，method 可以为 NULL。之后 menu 可能已经销毁。
void menu_notify(Menu *menu, void (SDLCALL *method)(Menu *menu));
// target 是否为 root 或者它里面的视图，可能已经销毁，只比较指针。
bool menu_source_contains_view(const View *root, const View *target);
void menu_source_fill_item(SystemMenuItem *out, const MenuItem *item);
bool menu_source_contains(const Menu *menu, const void *target);
