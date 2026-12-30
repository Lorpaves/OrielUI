#pragma once
#include "Menu.h"

// 把 Menu 交给系统显示，由 Menu.c 和 MainMenu.c 使用，应用不需要。

// 在 view 所在的窗口中弹出系统的菜单。返回 false 时没有，需要自己画。
bool menu_source_pop_up(Menu *menu, View *view, SDL_FPoint point, bool is_context);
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

void menu_source_fill_item(SystemMenuItem *out, const MenuItem *item);
bool menu_source_contains(const Menu *menu, const void *target);
