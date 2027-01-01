#include "TextEditing.h"
#include "Menu.h"
#include "Platform/SystemText.h"
#include "Text/LineBreak.h"
#include "Foundation/utils.h"

// MARK: ---词---
typedef struct WordSearch {
	size_t offset;
	bool backward;
	TextWord word;
} WordSearch;

static void match_word(void *context, size_t start, size_t end) {
	WordSearch *search = context;
	bool matches = search->backward ? start < search->offset : end > search->offset && !search->word.found;
	if (matches) search->word = (TextWord){true, start, end};
}

static bool is_word_letter(Uint32 cp) {
	if (cp < 0x80) return SDL_isalnum((int)cp) || cp == '_';
	return cp >= 0xC0 && !is_cjk(cp) && !(cp >= 0x2000 && cp <= 0x2BFF); // 其他语言的字母，不包括标点和符号
}

TextWord text_find_word(const char *text, size_t length, size_t offset, bool backward) {
	WordSearch search = {.offset = offset, .backward = backward};
	if (system_text_find_words(text, length, TEXT_BOUNDARY_WORD, match_word, &search)) return search.word;
	// 没有系统词典时，连续的字母和数字为一个词，每个汉字单独为一个词。
	const char *p = text;
	size_t start = 0, left = length;
	bool in_word = false;
	while (left) {
		size_t at = (size_t)(p - text);
		Uint32 cp = SDL_StepUTF8(&p, &left);
		bool letter = is_word_letter(cp);
		// it's、3.14 中间的符号属于这个词。
		if (in_word && (cp == '\'' || cp == '.') && left) {
			const char *next = p;
			letter = is_word_letter(SDL_StepUTF8(&next, NULL));
		}
		if (in_word && !letter) match_word(&search, start, at);
		if (letter && !in_word) start = at;
		in_word = letter;
		if (is_cjk(cp) && line_break_get_class(cp) == BREAK_IDEOGRAPH) match_word(&search, at, (size_t)(p - text));
	}
	if (in_word) match_word(&search, start, length);
	return search.word;
}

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
		case SDLK_V: return COMMAND_PASTE;
		case SDLK_Z: return press->modifiers & SDL_KMOD_SHIFT ? COMMAND_REDO : COMMAND_UNDO;
#ifndef SDL_PLATFORM_APPLE
		case SDLK_Y: return COMMAND_REDO;
#endif
		default: return COMMAND_NONE;
	}
}

static Menu *edit_menu; // 文字按系统的语言，中文和英文

Menu *text_get_edit_menu(void) {
	if (edit_menu) return edit_menu;
	static const Command commands[] = {COMMAND_CUT, COMMAND_COPY, COMMAND_PASTE, COMMAND_SELECT_ALL};
	static char *const titles[2][SDL_arraysize(commands)] = {{"Cut", "Copy", "Paste", "Select All"}, {"剪切", "拷贝", "粘贴", "全选"}};
	bool chinese = prefers_chinese();
	edit_menu = menu_create();
	for (size_t i = 0; edit_menu && i < SDL_arraysize(commands); i++) menu_add_command(edit_menu, titles[chinese][i], commands[i], 0);
	return edit_menu;
}

void text_close_edit_menu(const View *view) {
	if (edit_menu && edit_menu->is_open && edit_menu->view == view) menu_cancel_tracking();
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
