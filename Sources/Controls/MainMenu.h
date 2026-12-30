#pragma once
#include "Menu.h"

// 主菜单，与 NSApplication 的 mainMenu 相同。里面的快捷键随时有效，还会显示在菜单栏中：macOS 在屏幕顶部，Windows 在窗口顶部：
//
//	Menu *main_menu = menu_create(), *file = menu_create();
//	menu_add_item(main_menu, "文件", NULL, 0)->submenu = file;
//	menu_add_item(file, "新建", create_file, SDLK_N);
//	menu_set_main_menu(main_menu);
//
// 最上面一级的每一项都需要有子菜单，顺序与系统的应用相同：应用菜单、文件、编辑、格式、显示、…、窗口、帮助。
// 与 SwiftUI 相同，macOS 上没有提供应用菜单和“窗口”菜单时自动补上。需要“设置…”或者自己的“关于”时，自己创建应用菜单，放在第一个：
//
//	menu_add_item(main_menu, "我的应用", NULL, 0)->submenu = menu_create_application_menu(show_about, show_settings);
//
// “帮助”菜单把 role 设置为 MENU_ROLE_HELP，macOS 会在里面添加搜索框。
// Linux 没有菜单栏，用一个按钮弹出，见 menu_pop_up。

// 所有窗口共用。menu 仍由调用者持有，销毁时自动取消。传入 NULL 时没有主菜单。
// 在创建窗口之后调用才会显示。子菜单每次打开时更新，最上面一级增删或改名之后需要再次调用。
void menu_set_main_menu(Menu *menu);
Menu *menu_get_main_menu(void);

// 标准的应用菜单：关于、设置… ⌘,、服务、隐藏 ⌘H、隐藏其他 ⌥⌘H、全部显示、退出 ⌘Q。其他系统只有关于、设置和退出。
// show_about 为 NULL 时使用系统的“关于”窗口，其他系统没有这一项。show_settings 为 NULL 时没有“设置…”。
// 应用的名称使用 SDL_SetAppMetadata 设置的，没有时使用系统中的名称。
Menu *menu_create_application_menu(void (SDLCALL *show_about)(MenuItem *item), void (SDLCALL *show_settings)(MenuItem *item));
// 标准的“编辑”菜单：撤销 ⌘Z、重做 ⇧⌘Z（Windows 为 Ctrl+Y）、剪切 ⌘X、拷贝 ⌘C、粘贴 ⌘V、删除、全选 ⌘A。
// 发送给正在使用的控件，输入框都支持，表格和网格支持全选。其他的由外层的视图响应，见 ViewResponder 的 validate_command。
Menu *menu_create_edit_menu(void);
// 标准的“窗口”菜单：关闭 ⌘W、最小化 ⌘M、缩放、进入全屏幕 ⌃⌘F、前置全部窗口。已经在主菜单其他地方的动作不再重复。
Menu *menu_create_windows_menu(void);

// MARK: ---标准动作---
// 作为菜单项的 action，名称和作用与 NSApplication、NSWindow 的方法相同。窗口为正在接收按键的窗口。
void SDLCALL application_terminate(MenuItem *item); // 发送 SDL_EVENT_QUIT
void SDLCALL application_hide(MenuItem *item);      // 以下四个只有 macOS 有
void SDLCALL application_hide_others(MenuItem *item);
void SDLCALL application_unhide_all(MenuItem *item);
void SDLCALL application_show_about_panel(MenuItem *item);
void SDLCALL application_arrange_in_front(MenuItem *item);
void SDLCALL window_perform_close(MenuItem *item);  // 发送 SDL_EVENT_WINDOW_CLOSE_REQUESTED，与点击关闭按钮相同
void SDLCALL window_perform_miniaturize(MenuItem *item);
void SDLCALL window_perform_zoom(MenuItem *item);   // 放大到合适的大小，再次调用时恢复
void SDLCALL window_toggle_full_screen(MenuItem *item);
