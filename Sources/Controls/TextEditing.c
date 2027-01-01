#include "TextEditing.h"
#include "Menu.h"
#include "Foundation/utils.h"

// MARK: ---光标---
// 由实测得到，毫秒：显示 463，淡出 150，隐藏 200，淡入 150。
#define BLINK_PERIOD 1000
#define BLINK_HIDE 463
#define BLINK_FADE 150
#define BLINK_SHOW 813

float text_get_caret_alpha(Uint64 elapsed, Uint64 *steady) {
	Uint64 t = elapsed % BLINK_PERIOD;
	*steady = 0;
	if (t < BLINK_HIDE) {
		*steady = BLINK_HIDE - t;
		return 1;
	}
	if (t < BLINK_HIDE + BLINK_FADE) return 1 - (float)(t - BLINK_HIDE) / BLINK_FADE;
	if (t < BLINK_SHOW) {
		*steady = BLINK_SHOW - t;
		return 0;
	}
	if (t < BLINK_SHOW + BLINK_FADE) return (float)(t - BLINK_SHOW) / BLINK_FADE;
	*steady = BLINK_PERIOD - t;
	return 1;
}

bool text_window_is_active(SDL_WindowID id) {
	SDL_Window *window = id ? SDL_GetWindowFromID(id) : NULL;
	return !window || SDL_GetWindowFlags(window) & SDL_WINDOW_INPUT_FOCUS;
}

// MARK: ---命令---
Command text_get_command(const KeyPress *press) {
	switch (press->key) {
		case SDLK_A: return COMMAND_SELECT_ALL;
		case SDLK_C: return COMMAND_COPY;
		case SDLK_X: return COMMAND_CUT;
#ifdef SDL_PLATFORM_APPLE
		case SDLK_V: return press->modifiers & SDL_KMOD_SHIFT && press->modifiers & SDL_KMOD_ALT ? COMMAND_PASTE_AND_MATCH_STYLE : COMMAND_PASTE;
#else
		case SDLK_V: return press->modifiers & SDL_KMOD_SHIFT ? COMMAND_PASTE_AND_MATCH_STYLE : COMMAND_PASTE;
#endif
		case SDLK_Z: return press->modifiers & SDL_KMOD_SHIFT ? COMMAND_REDO : COMMAND_UNDO;
#ifndef SDL_PLATFORM_APPLE
		case SDLK_Y: return COMMAND_REDO;
#endif
		default: return COMMAND_NONE;
	}
}

static Menu *edit_menu, *secure_menu; // 文字按系统的语言，中文和英文

typedef struct EditItem {
	Command command; // COMMAND_NONE 为分隔线
	const char *english, *chinese;
} EditItem;

static void add_items(Menu *menu, const EditItem *items, size_t count) {
	const bool chinese = prefers_chinese();
	for (size_t i = 0; i < count; i++) {
		if (items[i].command) menu_add_command(menu, chinese ? items[i].chinese : items[i].english, items[i].command, 0);
		else menu_add_separator(menu);
	}
}

void text_add_edit_items(Menu *menu) {
	static const EditItem items[] = {
		{COMMAND_LOOK_UP, "Look Up", "查询"}, {COMMAND_TRANSLATE, "Translate", "翻译"}, {COMMAND_NONE, NULL, NULL}, {COMMAND_SEARCH_WEB, "Search", "搜索"}, {COMMAND_NONE, NULL, NULL},
		{COMMAND_CUT, "Cut", "剪切"}, {COMMAND_COPY, "Copy", "拷贝"}, {COMMAND_PASTE, "Paste", "粘贴"}, {COMMAND_PASTE_AND_MATCH_STYLE, "Paste and Match Style", "粘贴并匹配样式"},
		{COMMAND_SELECT_ALL, "Select All", "全选"}, {COMMAND_NONE, NULL, NULL}, {COMMAND_SHARE, "Share…", "共享…"}
	};
	add_items(menu, items, SDL_arraysize(items));
}

Menu *text_get_edit_menu(void) {
	if (edit_menu) return edit_menu;
	edit_menu = menu_create();
	if (edit_menu) text_add_edit_items(edit_menu);
	return edit_menu;
}

Menu *text_get_secure_edit_menu(void) {
	static const EditItem items[] = {
		{COMMAND_CUT, "Cut", "剪切"}, {COMMAND_COPY, "Copy", "拷贝"}, {COMMAND_PASTE, "Paste", "粘贴"}, {COMMAND_DELETE, "Delete", "删除"}, {COMMAND_SELECT_ALL, "Select All", "全选"}
	};
	if (secure_menu) return secure_menu;
	secure_menu = menu_create();
	if (secure_menu) add_items(secure_menu, items, SDL_arraysize(items));
	return secure_menu;
}

void text_close_edit_menu(const View *view) {
	const Menu *const menus[] = {edit_menu, secure_menu};
	for (int i = 0; i < 2; i++) if (menus[i] && menus[i]->is_open && menus[i]->view == view) menu_cancel_tracking();
}

bool text_copy_to_clipboard(const char *text, size_t length) {
	char *copy = SDL_strndup(text, length);
	bool ok = copy && SDL_SetClipboardText(copy);
	SDL_free(copy);
	return ok;
}

size_t text_get_bytes(const char *text, int count) {
	const char *p = text;
	while (count-- > 0 && *p) SDL_StepUTF8(&p, NULL);
	return (size_t)(p - text);
}
