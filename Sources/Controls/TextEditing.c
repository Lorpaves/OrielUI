#include "TextEditing.h"
#include "Menu.h"
#include "Foundation/utils.h"
#include "Platform/SystemSearch.h"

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
		{COMMAND_SEARCH_WEB, "Search", "搜索"}, {COMMAND_NONE, NULL, NULL},
		{COMMAND_CUT, "Cut", "剪切"}, {COMMAND_COPY, "Copy", "拷贝"}, {COMMAND_PASTE, "Paste", "粘贴"}, {COMMAND_PASTE_AND_MATCH_STYLE, "Paste and Match Style", "粘贴并匹配样式"},
		{COMMAND_SELECT_ALL, "Select All", "全选"}
	};
	add_items(menu, items, SDL_arraysize(items));
}

Menu *text_get_edit_menu(const TextMenuSource *source) {
	if (!edit_menu) {
		edit_menu = menu_create();
		if (edit_menu) text_add_edit_items(edit_menu);
	}
	if (edit_menu) edit_menu->text_source = source;
	return edit_menu;
}

Menu *text_get_secure_edit_menu(const TextMenuSource *source) {
	static const EditItem items[] = {
		{COMMAND_CUT, "Cut", "剪切"}, {COMMAND_COPY, "Copy", "拷贝"}, {COMMAND_PASTE, "Paste", "粘贴"}, {COMMAND_DELETE, "Delete", "删除"}, {COMMAND_SELECT_ALL, "Select All", "全选"}
	};
	if (!secure_menu) {
		secure_menu = menu_create();
		if (secure_menu) add_items(secure_menu, items, SDL_arraysize(items));
	}
	if (secure_menu) secure_menu->text_source = source;
	return secure_menu;
}

static const struct { SystemTextAction action; Command command; } text_actions[] = {
	{SYSTEM_TEXT_ACTION_CUT, COMMAND_CUT}, {SYSTEM_TEXT_ACTION_COPY, COMMAND_COPY}, {SYSTEM_TEXT_ACTION_PASTE, COMMAND_PASTE},
	{SYSTEM_TEXT_ACTION_PASTE_AND_MATCH_STYLE, COMMAND_PASTE_AND_MATCH_STYLE}, {SYSTEM_TEXT_ACTION_DELETE, COMMAND_DELETE}, {SYSTEM_TEXT_ACTION_SELECT_ALL, COMMAND_SELECT_ALL}
};

Uint32 text_get_available_actions(View *view) {
	Uint32 actions = 0;
	for (size_t i = 0; i < SDL_arraysize(text_actions); i++) {
		if (view->responder->validate_command(view, text_actions[i].command, NULL) == COMMAND_ENABLED) actions |= 1u << text_actions[i].action;
	}
	return actions;
}

bool text_perform_action(View *view, SystemTextAction action) {
	for (size_t i = 0; i < SDL_arraysize(text_actions); i++) {
		if (text_actions[i].action != action) continue;
		if (view->responder->validate_command(view, text_actions[i].command, NULL) == COMMAND_ENABLED) view->responder->perform_command(view, text_actions[i].command);
		return true;
	}
	return false;
}

CommandState text_validate_search(const char *selected, MenuItem *item) {
	bool any = false;
	for (const char *p = selected ? selected : ""; *p && !any;) {
		const Uint32 character = SDL_StepUTF8(&p, NULL);
		any = character > ' ' && character != 0xA0 && character != 0x3000 && character != 0xFFFC; // 最后一个为图片等附件
	}
	if (item) {
		char title[128];
		SDL_snprintf(title, sizeof title, prefers_chinese() ? "用“%s”搜索" : "Search with %s", system_search_get_provider());
		menu_item_set_title(item, title);
		if (item->menu->is_context) item->hidden = !any; // 与系统相同，没有选中时不显示
	}
	return any ? COMMAND_ENABLED : COMMAND_DISABLED;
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
