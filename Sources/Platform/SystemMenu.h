#pragma once
#include "SystemTextMenu.h"

// 系统的菜单：macOS 为 NSMenu，Windows 为 Win32 的菜单。Linux 没有，都返回 false，由 Controls/Menu.c 自己画。
// 由 Controls/MenuSource.c 使用，应用使用 Controls/Menu.h 和 Controls/MainMenu.h。

// 菜单的用途，与 NSApplication 的 servicesMenu、windowsMenu 和 helpMenu 相同，由系统补充内容。
typedef enum MenuRole {
	MENU_ROLE_NONE,
	MENU_ROLE_APPLICATION, // 菜单栏中的第一个，标题由系统换成应用的名称
	MENU_ROLE_SERVICES,    // 其他应用提供的服务，全部由系统填写
	MENU_ROLE_WINDOWS,     // 系统在末尾列出打开的窗口
	MENU_ROLE_HELP         // 系统在开头添加搜索框
} MenuRole;

typedef struct SystemMenuItem {
	const void *item;    // 选择之后传给 choose
	const char *title;
	SDL_Keycode key_equivalent; // 没有时为 0
	SDL_Keymod modifiers;
	char shortcut[48];   // 显示的快捷键，如 Ctrl+N。macOS 由系统按上面两项显示
	int state;           // 1 为对勾，-1 为横线，0 为没有
	bool enabled, hidden, is_separator;
	const void *submenu; // 没有时为 NULL
	MenuRole role;       // submenu 的用途
} SystemMenuItem;

// 菜单的内容。menu 为 NULL 时是最上面一级，其他时候为 SystemMenuItem 中的 submenu，可能已经销毁，需要先检查。
typedef struct SystemMenuSource {
	void (*update)(const void *menu); // 每次打开和查找快捷键之前调用，可以修改内容，之后重新读取
	bool (*get_item)(const void *menu, int index, SystemMenuItem *item); // 没有更多时返回 false
	// 以下都在 SDL_PumpEvents 中调用，菜单打开时主循环停在那里。
	void (*choose)(const void *item); // 选择了一项，回到主循环之后再执行
	void (*begin_tracking)(void);     // 打开了菜单栏
	void (*tick)(void);               // 打开时每次屏幕刷新大约调用一次，需要在这里更新和绘制
	void (*close)(void);              // system_menu_pop_up 弹出的菜单已经关闭
	void (*choose_text)(SystemTextAction action); // 选择了 SystemTextMenu 中的一项，同样回到主循环之后再执行
} SystemMenuSource;

// 显示在菜单栏中，最上面一级有变化时再次调用。source 为 NULL 时恢复。返回 false 时没有菜单栏，或者还没有创建。
// macOS 在屏幕顶部，代替 SDL 默认的菜单，在 SDL_Init 之后调用。Windows 在每个窗口的顶部，在创建窗口之后调用，窗口的内容仍为原来的大小。
// 快捷键由 view_handle_event 处理，macOS 上这里只负责让菜单的标题闪一下；没有窗口接收按键时才交给 choose。
bool system_menu_show(const SystemMenuSource *source);

// 怎样弹出，长度都以窗口坐标为单位。
typedef struct SystemMenuPlacement {
	SDL_FPoint point;    // 窗口中的位置。由右键弹出时为点击的位置，否则为菜单的左上角
	const void *item;    // 不为 NULL 时，point 为这一项的左上角，见 system_menu_can_position_item
	float minimum_width; // 菜单至少多宽，只有 macOS 支持
	bool is_context;     // 由右键弹出
	const SystemTextMenu *text; // 不为 NULL 时使用系统为文字准备的菜单，只有 macOS 支持，其他系统仍然使用 menu
	bool dark;
} SystemMenuPlacement;

// 弹出 menu，不等它关闭就返回，在下一次 SDL_PumpEvents 中显示。返回 false 时系统没有菜单，需要自己画。
bool system_menu_pop_up(const SystemMenuSource *source, SDL_Window *window, const void *menu, const SystemMenuPlacement *placement);
bool system_menu_can_position_item(void); // 能否让某一项对准 point，Windows 不能
void system_menu_cancel(void); // 关闭弹出的菜单，不再调用 close

// 用键盘打开右键菜单的键。macOS 为系统设置中的快捷键，默认为 Control-Return，需要 macOS 15；其他系统为菜单键和 Shift+F10。
void system_menu_attach_key(SDL_Window *window); // 窗口接收到第一个事件时调用，可以重复调用
bool system_menu_is_key(const SDL_KeyboardEvent *key); // 按下的是不是这个键

typedef enum SystemApplicationAction {
	SYSTEM_APPLICATION_HIDE,
	SYSTEM_APPLICATION_HIDE_OTHERS,
	SYSTEM_APPLICATION_UNHIDE_ALL,
	SYSTEM_APPLICATION_SHOW_ABOUT_PANEL,
	SYSTEM_APPLICATION_ARRANGE_IN_FRONT
} SystemApplicationAction;

// 与 NSApplication 的 hide: 等方法相同，其他系统上什么也不做。
void system_application_perform(SystemApplicationAction action);
// 系统中显示的应用名称，不知道时返回 false。
bool system_application_get_name(char *name, size_t size);
