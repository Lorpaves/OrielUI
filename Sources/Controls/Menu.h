#pragma once
#include "Platform/SystemMenu.h"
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
// macOS 和 Windows 上显示为系统的菜单，Linux 没有，由自己画在窗口以内，放不下时换到另一边。
// 在其他系统上查看 Linux 的样子：ORIELUI_SYSTEM_MENU=0 ./build/app --review menu
// 快捷键在菜单打开时有效。需要随时有效，或者显示在 macOS 的菜单栏中时，放到主菜单里，见 MainMenu.h。
typedef struct MenuItem MenuItem;

typedef enum MenuItemState {
	MENU_ITEM_OFF,
	MENU_ITEM_ON,   // 对勾
	MENU_ITEM_MIXED // 横线，表示只有一部分打开
} MenuItemState;

struct MenuItem {
	char *title_storage; // 由 menu_item_set_title 管理
	void (SDLCALL *action)(MenuItem *item); // 菜单关闭之后调用，里面可以增删视图，也可以销毁菜单
	// 没有 action 时，发送给正在使用的控件，如 COMMAND_COPY，与 target 为 nil 的 NSMenuItem 相同。右键菜单从点击的视图开始找，其他的从第一响应者开始。
	// enabled 会自动更新，没有控件响应时关闭，见 ViewResponder 的 validate_command。
	Command command;
	void *userdata;
	struct CallbackContext *context; // 用 menu_item_set_context 设置
	// 快捷键，没有时为 0。默认配合 Command（其他系统为 Ctrl），修饰键需要完全相同，不区分左右，忽略大写锁定。
	// 也可以是需要按住 Shift 才能输入的字符，如 SDLK_PLUS，这时不需要加上 SDL_KMOD_SHIFT。大写字母如 'N' 相当于加上了 Shift。
	SDL_Keycode key_equivalent;
	SDL_Keymod key_equivalent_modifiers;
	bool allows_key_equivalent_when_hidden; // 隐藏之后快捷键仍然有效，默认关闭。用来给同一个功能多设一个快捷键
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
	// 与 menuNeedsUpdate: 相同，每次弹出和查找快捷键之前调用，可以在这里增删和修改菜单项，如没有选中时关闭“拷贝”。
	void (SDLCALL *needs_update)(Menu *menu);
	void (SDLCALL *did_close)(Menu *menu);    // 与 menuDidClose: 相同，在菜单项的 action 之前调用
	void *userdata;
	struct CallbackContext *context; // 用 menu_set_context 设置
	int references; // menu_retain 的次数
	float minimum_width; // 弹出时至少多宽，与 NSMenu 的 minimumWidth 相同，默认为 0。Windows 的系统菜单不支持
	MenuRole role; // 在主菜单中的用途，由系统补充内容，见 MainMenu.h
	const struct TextMenuSource *text_source; // 由输入框设置，点右键时使用系统的文字菜单，见 TextEditing.h
	View *view;    // 在哪个视图上弹出的。由快捷键触发时为第一响应者，没有时为窗口最外层的视图
	bool is_context; // 点右键弹出的
	bool is_open;
};

Menu *menu_create(void);
// 多持有一份引用，之后多调用一次 menu_destroy。返回 menu。
Menu *menu_retain(Menu *menu);
void menu_destroy(Menu *menu); // 归还一份引用，最后一份归还时销毁。不能在 needs_update 中调用
// 设置 view 的 menu 并持有它，直到换成别的或者 view 销毁，传入 NULL 时清除。直接修改 view->menu 时只是借用。
void view_set_menu(View *view, Menu *menu);
// 供 action、needs_update 和 did_close 找回外部的对象，不影响 userdata。替换、清除，以及移除这一项或者销毁菜单时调用 destroy_context，
// 正在执行回调时等到它返回。传 NULL 只借用。
void menu_set_context(Menu *menu, void *context, void (SDLCALL *destroy_context)(void *context));
void *menu_get_context(const Menu *menu);
void menu_item_set_context(MenuItem *item, void *context, void (SDLCALL *destroy_context)(void *context));
void *menu_item_get_context(const MenuItem *item);
// 复制 title 的 UTF-8 字符串。返回的项在菜单销毁或移除之前有效。
MenuItem *menu_add_item(Menu *menu, const char *title, void (SDLCALL *action)(MenuItem *item), SDL_Keycode key_equivalent);
MenuItem *menu_add_command(Menu *menu, const char *title, Command command, SDL_Keycode key_equivalent);
MenuItem *menu_add_separator(Menu *menu);
bool menu_item_set_title(MenuItem *item, const char *title);
static inline const char *menu_item_get_title(const MenuItem *item) { return item ? item->title_storage : NULL; }
void menu_remove_all_items(Menu *menu);

// 在 view 上弹出，point 为菜单左上角，与 view 的 x、y 使用同一坐标。之后需要重新 view_draw，在按钮的动作中调用时会自动绘制。
//
//	menu_pop_up(menu, &button->base, (SDL_FPoint){button->base.x, button->base.y + button->base.height + 4});
void menu_pop_up(Menu *menu, View *view, SDL_FPoint point);
// 与 popUpMenuPositioningItem:atLocation:inView: 相同，让 item 的左上角对准 point，它的标题在右边 MENU_ITEM_TITLE_X 处，行高为 MENU_ITEM_HEIGHT。
// Windows 的系统菜单不能对准某一项，menu_can_position_item 返回 false，这时使用 menu_pop_up。
void menu_pop_up_positioning_item(Menu *menu, MenuItem *item, View *view, SDL_FPoint point);
bool menu_can_position_item(void);
#define MENU_ITEM_TITLE_X 24.0f // 菜单中有对勾时
#define MENU_ITEM_HEIGHT 24.0f
void menu_cancel_tracking(void); // 立即关闭正在显示的菜单，不执行任何一项

// 按下鼠标时弹出之后，由控件把同一次按下交给菜单，这样不用松开就能滑到某一项。系统的菜单自己处理，这时什么也不做。
void menu_begin_touch(Touch *touch);
void menu_move_touch(Touch *touch);
void menu_end_touch(Touch *touch); // 按下之后没有移动，而且很快松开时，菜单仍然打开

// MARK: ---快捷键---
// 与 performKeyEquivalent: 相同，执行快捷键对应的一项，包括子菜单里的。没有对应的，或者已经关闭、隐藏时返回 false。
// 只在某个视图存在时有效的快捷键，可以在它的 ViewResponder 的 perform_key_equivalent 中调用。
bool menu_perform_key_equivalent(Menu *menu, View *view, const KeyPress *press);
// 与 performActionForItemAtIndex: 相同，执行这一项，不需要打开菜单。已经关闭时什么也不做。
void menu_perform_action(MenuItem *item, View *view);
// 显示的快捷键，如 ⌘N 或 Ctrl+N，没有时为空。
void menu_write_shortcut(const MenuItem *item, char *out, size_t size);
