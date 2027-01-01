#include "FindBar.h"
#include "Button.h"
#include "ControlDraw.h"
#include "Label.h"
#include "Shape.h"
#include "TextEditing.h"
#include "TextView.h"
#include "Foundation/utils.h"
#include "Platform/SystemApplication.h"
#include "Platform/SystemClipboard.h"
#include "View/TextLayoutDraw.h"
#include <stdlib.h>

// 以下从 macOS 27 的 NSTextFinderBarView 中读取。
#define BAR_HEIGHT 32.0f
#define REPLACE_BAR_HEIGHT 58.0f // 有替换的一行时
#define BAR_PADDING 8.0f         // 也是控件之间的距离
#define ROW_Y 6.0f
#define ROW_HEIGHT 20.0f
#define REPLACE_ROW_Y 30.0f
#define REPLACE_ROW_HEIGHT 22.0f
#define COUNT_FONT_SIZE 11.0f
#define COUNT_GAP 4.0f

// 以下从 NSFindIndicator 和 _NSFindIndicatorOverlayView 中读取。
#define OVERLAY_COLOR ((SDL_Color){26, 26, 26, 64}) // 白 0.1，不透明度 0.25，深浅外观相同
#define HIGHLIGHT_COLOR ((SDL_Color){255, 255, 0, 255})
#define PULSE_SCALE 0.25f        // 放大到 1.25 倍再缩回，匀速
#define PULSE_TIME SDL_MS_TO_NS(120)
#define FADING_PULSE_TIME SDL_MS_TO_NS(300)
#define HOLD_TIME SDL_MS_TO_NS(200)
#define FADE_TIME SDL_MS_TO_NS(300)
#define OVERLAY_TIME SDL_MS_TO_NS(200)
#define WRAP_TIME SDL_MS_TO_NS(750)
#define WRAP_SIZE 128.0f
#define SHORT_DELAY SDL_MS_TO_NS(500) // 只有一个字时，两个字时为一半

enum { VISIBLE_LIMIT = 2000 }; // 最多画多少个矩形

static const char *translate(const char *chinese, const char *english) {
	return prefers_chinese() ? chinese : english;
}

static FindBar *to_bar(const View *view) {
	return TO_VIEW(view, FindBar);
}

static void redraw(FindBar *bar) {
	view_set_needs_display(&bar->base);
	if (bar->text_view) view_set_needs_display(&bar->text_view->base);
}

// MARK: ---数量---
static void write_count(char *out, size_t size, int count) {
	if (count >= 1000000) SDL_snprintf(out, size, "%d,%03d,%03d", count / 1000000, count / 1000 % 1000, count % 1000);
	else if (count >= 1000) SDL_snprintf(out, size, "%d,%03d", count / 1000, count % 1000);
	else SDL_snprintf(out, size, "%d", count);
}

// 负数时不显示。
static void set_count(FindBar *bar, Label *label, int count) {
	char text[32] = "";
	if (count >= 0) write_count(text, sizeof text, count);
	if (SDL_strcmp(label_get_text(label), text) == 0) return;
	label_set_text(label, text);
	view_set_needs_layout(&bar->base);
}

static void update_buttons(FindBar *bar) {
	const bool has_string = bar->search_field->field.length, replaces = has_string && bar->text_view && bar->text_view->editable;
	for (int i = 0; i < 2; i++) {
		segmented_control_set_segment_enabled(bar->step_buttons, i, has_string);
		segmented_control_set_segment_enabled(bar->replace_buttons, i, replaces);
	}
}

// MARK: ---匹配符---
// 在输入框中写成 ⟨数字⟩，可以直接输入。名称与系统相同，没有分页符，因为 TextView 的内容中不会有。
static const struct { TextSearchToken token; const char *chinese, *english; } tokens[] = {
	{TEXT_SEARCH_ANY, "任何字符", "Any Characters"}, {TEXT_SEARCH_WORD, "任何字词的字符", "Any Word Characters"}, {TEXT_SEARCH_WORD_BREAK, "词内换行符", "Word Break"},
	{TEXT_SEARCH_WHITE_SPACE, "空白", "White Space"}, {TEXT_SEARCH_DIGITS, "数字", "Digits"}, {TEXT_SEARCH_TAB, "制表符", "Tab"}, {TEXT_SEARCH_PARAGRAPH_BREAK, "分段符", "Paragraph Break"},
	{TEXT_SEARCH_LINE_BREAK, "换行符", "Line Break"}, {TEXT_SEARCH_EMAIL, "电子邮件地址", "Email Address"},
	{TEXT_SEARCH_URL, "网址", "Web Address"}, {TEXT_SEARCH_PHONE, "电话号码", "Phone Number"}
};
#define TOKEN_OPEN "⟨"
#define TOKEN_CLOSE "⟩"

static void write_token(char *out, size_t size, int index) {
	SDL_snprintf(out, size, TOKEN_OPEN "%s" TOKEN_CLOSE, translate(tokens[index].chinese, tokens[index].english));
}

// text 开头的匹配符，返回它的字节数，没有时返回 0。两种语言都可以，最近的搜索可能是另一种语言时留下的。
static size_t read_token(const char *text, int *index) {
	const size_t open = sizeof TOKEN_OPEN - 1;
	if (SDL_strncmp(text, TOKEN_OPEN, open) != 0) return 0;
	for (size_t i = 0; i < SDL_arraysize(tokens); i++) {
		const char *const names[] = {tokens[i].chinese, tokens[i].english};
		for (int k = 0; k < 2; k++) {
			const size_t length = SDL_strlen(names[k]);
			if (SDL_strncmp(text + open, names[k], length) != 0 || SDL_strncmp(text + open + length, TOKEN_CLOSE, sizeof TOKEN_CLOSE - 1) != 0) continue;
			*index = (int)i;
			return open + length + sizeof TOKEN_CLOSE - 1;
		}
	}
	return 0;
}

// 把其中的匹配符换成 TextSearch 使用的，用 SDL_free 释放。
static char *create_pattern(const char *text) {
	char *pattern = SDL_strdup(text), *out = pattern; // 只会变短
	while (pattern && *text) {
		int index;
		const size_t length = read_token(text, &index);
		if (length) out += SDL_strlcpy(out, text_search_get_token(tokens[index].token), 5), text += length;
		else *out++ = *text++;
	}
	if (pattern) *out = 0;
	return pattern;
}

static bool has_tokens(const char *text) {
	int index;
	for (; (text = SDL_strstr(text, TOKEN_OPEN)); text++) if (read_token(text, &index)) return true;
	return false;
}

// MARK: ---查找---
// 自定义来源的内容不在一起，一段一段查找。
static void find_in_paragraphs(FindBar *bar, const TextContentStorage *storage, const char *pattern) {
	const size_t length = text_content_storage_get_length(storage);
	int capacity = 0;
	for (size_t at = 0; at < length;) {
		const TextElement element = text_content_storage_get_paragraph(storage, at);
		const TextSlice slice = text_content_storage_get_slice(storage, element.range.start);
		int count;
		StringRange *found = text_search_find_all(slice.string + (element.range.start - slice.origin), element.content_range.length, pattern, bar->options, &count);
		if (bar->match_count + count > capacity) {
			capacity = SDL_max(bar->match_count + count, capacity * 2);
			StringRange *grown = SDL_realloc(bar->matches, (size_t)capacity * sizeof *grown);
			if (!grown) count = 0;
			else bar->matches = grown;
		}
		for (int i = 0; i < count; i++) bar->matches[bar->match_count++] = (StringRange){found[i].start + element.range.start, found[i].length};
		SDL_free(found);
		if (!element.range.length) break;
		at = element.range.start + element.range.length;
	}
}

static void clear_matches(FindBar *bar) {
	SDL_free(bar->matches);
	bar->matches = NULL;
	bar->match_count = 0;
	bar->current_match = -1;
	bar->is_valid = false;
}

static void update_matches(FindBar *bar) {
	if (bar->is_valid || !bar->text_view) return;
	clear_matches(bar);
	const TextContentStorage *storage = bar->text_view->storage;
	char *pattern = create_pattern(bar->search_field->field.text);
	if (pattern && text_content_storage_has_source(storage)) find_in_paragraphs(bar, storage, pattern);
	else if (pattern) bar->matches = text_search_find_all(text_content_storage_get_string(storage), text_content_storage_get_length(storage), pattern, bar->options, &bar->match_count);
	SDL_free(pattern);
	bar->is_valid = true;
}

static StringRange get_selection(const FindBar *bar) {
	size_t start, end;
	text_view_get_selection(bar->text_view, &start, &end);
	return (StringRange){start, end - start};
}

// 从哪里开始找下一处。
static StringRange get_reference(const FindBar *bar) {
	return bar->current_match >= 0 ? bar->matches[bar->current_match] : get_selection(bar);
}

static void indicate(FindBar *bar, StringRange range, bool fades) {
	bar->indicated = range;
	bar->fades = fades;
	bar->pulse_start = 1;
	bar->pulse_scale = bar->indicator_alpha = 1;
	text_view_scroll_range_to_visible(bar->text_view, range);
	redraw(bar);
}

static void hide_indicator(FindBar *bar) {
	bar->pulse_start = 0;
	bar->indicator_alpha = 0;
	bar->waits = false;
}

static int count_characters(const char *text) {
	int count = 0;
	for (; *text; count++) SDL_StepUTF8(&text, NULL);
	return count;
}

// 重新查找，从现在的位置开始显示第一处。
static void start_searching(FindBar *bar, bool shows_first) {
	if (!bar->text_view) return;
	const StringRange from = get_reference(bar);
	const char *text = bar->search_field->field.text;
	clear_matches(bar);
	update_matches(bar);
	hide_indicator(bar);
	set_count(bar, bar->replace_label, -1);
	set_count(bar, bar->match_label, *text ? bar->match_count : -1);
	update_buttons(bar);
	if (!*text) {
		bar->is_searching = false;
		bar->overlay_start = 0;
		bar->overlay_alpha = 0;
		redraw(bar);
		return;
	}
	if (!bar->is_searching) bar->overlay_start = 1;
	const int length = count_characters(text);
	bar->waits = length <= 2 && !bar->is_searching && shows_first;
	bar->show_time = length == 1 ? SHORT_DELAY : SHORT_DELAY / 2;
	bar->is_searching = true;
	if (shows_first && bar->match_count) {
		const int index = text_search_get_index(bar->matches, bar->match_count, from.start);
		bar->current_match = index < bar->match_count ? index : bar->wraps_around ? 0 : -1;
		if (bar->current_match >= 0) {
			indicate(bar, bar->matches[bar->current_match], false);
			if (bar->waits) bar->pulse_start = 0;
		}
	}
	redraw(bar);
}

void find_bar_end_searching(FindBar *bar, bool selects) {
	hide_indicator(bar);
	redraw(bar);
	if (!bar->is_searching) return;
	const int current = bar->current_match;
	bar->is_searching = false;
	bar->overlay_start = 0;
	bar->overlay_alpha = 0;
	bar->current_match = -1;
	if (!selects || current < 0 || !bar->text_view) return;
	TextView *view = bar->text_view;
	const StringRange range = bar->matches[current];
	text_view_select(view, range.start, range.start + range.length);
	if (view->on_selection_change) view->on_selection_change(view); // 里面可能销毁 bar
}

void find_bar_note_change(FindBar *bar) {
	if (!bar->is_valid && !bar->is_searching) return;
	bar->is_valid = false;
	bar->current_match = -1;
	find_bar_end_searching(bar, false);
	set_count(bar, bar->match_label, -1);
}

static void show_wrapped(FindBar *bar) {
	bar->wrap_start = 1;
	bar->wrap_alpha = 1;
}

// 正在查找栏中输入时继续变暗，否则选中找到的一处。
static bool uses_overlay(const FindBar *bar) {
	return find_bar_is_visible(bar) && (bar->search_field->base.is_first_responder || bar->replace_field->base.is_first_responder || bar->is_searching);
}

bool find_bar_find_next(FindBar *bar, bool backward) {
	TextView *view = bar->text_view;
	if (!view) return false;
	update_matches(bar);
	const StringRange from = get_reference(bar);
	int index = backward ? text_search_get_index(bar->matches, bar->match_count, from.start) - 1 : text_search_get_index(bar->matches, bar->match_count, from.start + from.length);
	const bool wraps = index < 0 || index >= bar->match_count;
	if (!bar->match_count || (wraps && !bar->wraps_around)) {
		system_application_beep();
		return false;
	}
	if (wraps) index = backward ? bar->match_count - 1 : 0;
	if (wraps) show_wrapped(bar);
	const StringRange range = bar->matches[index];
	set_count(bar, bar->match_label, bar->match_count);
	if (uses_overlay(bar)) {
		if (!bar->is_searching) bar->overlay_start = 1;
		bar->is_searching = true;
		bar->waits = false;
		bar->current_match = index;
		indicate(bar, range, false);
		return true;
	}
	text_view_select(view, range.start, range.start + range.length);
	indicate(bar, range, true);
	if (view->on_selection_change) view->on_selection_change(view); // 里面可能销毁 bar
	return true;
}

void find_bar_set_options(FindBar *bar, TextSearchOptions options) {
	bar->options = options;
	bar->is_valid = false;
	if (bar->is_searching) start_searching(bar, true);
}

const char *find_bar_get_search_string(const FindBar *bar) {
	return bar->search_field->field.text;
}

static bool set_string(FindBar *bar, const char *text) {
	if (SDL_strcmp(bar->search_field->field.text, text) == 0) return true;
	if (!text_field_set_text(&bar->search_field->field, text)) return false;
	bar->is_valid = false;
	update_buttons(bar);
	if (bar->is_searching) start_searching(bar, false);
	return true;
}

bool find_bar_set_search_string(FindBar *bar, const char *text) {
	system_clipboard_set_find_string(text ? text : "");
	return set_string(bar, text ? text : "");
}

bool find_bar_set_replacement(FindBar *bar, const char *text) {
	return text_field_set_text(bar->replace_field, text);
}

// MARK: ---替换---
// 正在修改内容的查找栏，回调中销毁后为 NULL。可以嵌套。
typedef struct BarGuard {
	FindBar *bar;
	struct BarGuard *outer;
} BarGuard;
static BarGuard *guards;

// 替换的文字中有匹配符时，每一处换成的内容不同。
static bool replace_with_tokens(FindBar *bar, const StringRange *ranges, int count) {
	char *pattern = create_pattern(bar->search_field->field.text), *replacement = create_pattern(bar->replace_field->text);
	char **texts = SDL_calloc((size_t)count, sizeof *texts);
	bool ok = pattern && replacement && texts;
	for (int i = 0; ok && i < count; i++) {
		AttributedText *matched = text_content_storage_copy(bar->text_view->storage, ranges[i]);
		if (matched) texts[i] = text_search_create_replacement(attributed_text_get_string(matched), attributed_text_get_length(matched), pattern, bar->options, replacement);
		attributed_text_destroy(matched);
		ok = texts[i];
	}
	ok = ok && text_view_replace_ranges_with_texts(bar->text_view, ranges, count, (const char *const *)texts); // 里面可能销毁 bar
	for (int i = 0; texts && i < count; i++) SDL_free(texts[i]);
	SDL_free(texts);
	SDL_free(pattern);
	SDL_free(replacement);
	return ok;
}

static bool replace_ranges(FindBar *bar, const StringRange *ranges, int count) {
	BarGuard guard = {bar, guards};
	guards = &guard;
	const bool ok = has_tokens(bar->replace_field->text) ? replace_with_tokens(bar, ranges, count) : text_view_replace_ranges(bar->text_view, ranges, count, bar->replace_field->text);
	guards = guard.outer;
	return ok && guard.bar;
}

bool find_bar_replace(FindBar *bar, bool finds_next) {
	if (!bar->text_view || !bar->text_view->editable) return false;
	update_matches(bar);
	const StringRange range = get_reference(bar);
	const int index = text_search_get_index(bar->matches, bar->match_count, range.start);
	// 选中的不是要找的，先找到一处。
	if (index == bar->match_count || bar->matches[index].start != range.start || bar->matches[index].length != range.length) return finds_next && find_bar_find_next(bar, false);
	const bool searches = bar->is_searching;
	const size_t before = text_view_get_length(bar->text_view);
	if (!replace_ranges(bar, &range, 1) || !bar->text_view) return false;
	const size_t length = text_view_get_length(bar->text_view) + range.length - before;
	text_view_select(bar->text_view, range.start, range.start + length);
	update_matches(bar);
	if (searches) {
		bar->is_searching = true; // 刚才修改内容时已经结束
		bar->overlay_alpha = 1;
		set_count(bar, bar->match_label, bar->match_count);
	}
	redraw(bar);
	if (finds_next && bar->match_count) find_bar_find_next(bar, false);
	return true;
}

int find_bar_replace_all(FindBar *bar, bool in_selection) {
	if (!bar->text_view || !bar->text_view->editable) return 0;
	update_matches(bar);
	const StringRange selection = get_selection(bar);
	int first = 0, count = bar->match_count;
	if (in_selection) {
		first = text_search_get_index(bar->matches, bar->match_count, selection.start);
		for (count = 0; first + count < bar->match_count; count++) {
			const StringRange *match = &bar->matches[first + count];
			if (match->start + match->length > selection.start + selection.length) break;
		}
	}
	// 修改的途中 matches 会清空。
	StringRange *ranges = count ? SDL_malloc((size_t)count * sizeof *ranges) : NULL;
	if (!ranges) {
		system_application_beep();
		return 0;
	}
	SDL_memcpy(ranges, bar->matches + first, (size_t)count * sizeof *ranges);
	const bool ok = replace_ranges(bar, ranges, count);
	SDL_free(ranges);
	if (!ok) return 0;
	set_count(bar, bar->replace_label, count);
	redraw(bar);
	return count;
}

// MARK: ---显示和隐藏---
bool find_bar_is_visible(const FindBar *bar) {
	return !bar->base.hidden;
}

static void set_shows_replace(FindBar *bar, bool shows) {
	bar->shows_replace = shows;
	button_set_state(bar->replace_toggle, shows ? CONTROL_STATE_ON : CONTROL_STATE_OFF);
	view_set_hidden(&bar->replace_field->base, !shows);
	view_set_hidden(&bar->replace_buttons->base, !shows);
	view_set_hidden(&bar->replace_label->base, !shows);
	view_set_size(&bar->base, bar->base.width, shows ? REPLACE_BAR_HEIGHT : BAR_HEIGHT);
	view_set_needs_layout(&bar->base);
}

void find_bar_show(FindBar *bar, bool shows_replace) {
	if (!bar->text_view) return;
	set_shows_replace(bar, shows_replace);
	view_set_hidden(&bar->base, false);
	set_string(bar, system_clipboard_get_find_string());
	view_become_first_responder(shows_replace ? &bar->replace_field->base : &bar->search_field->base);
	if (bar->search_field->field.length) start_searching(bar, false);
	else update_buttons(bar);
}

void find_bar_hide(FindBar *bar) {
	if (!find_bar_is_visible(bar)) return;
	view_set_hidden(&bar->base, true);
	set_count(bar, bar->match_label, -1);
	set_count(bar, bar->replace_label, -1);
	if (bar->text_view) view_become_first_responder(&bar->text_view->base);
	find_bar_end_searching(bar, true);
}

// MARK: ---命令---
Command find_bar_get_command(const KeyPress *press) {
	const bool shift = press->modifiers & SDL_KMOD_SHIFT;
#ifndef SDL_PLATFORM_APPLE
	if (press->key == SDLK_F3) return shift ? COMMAND_FIND_PREVIOUS : COMMAND_FIND_NEXT;
	if (press->key == SDLK_H && press->modifiers & COMMAND_MOD) return COMMAND_FIND_AND_REPLACE;
#endif
	if (!(press->modifiers & COMMAND_MOD)) return COMMAND_NONE;
	switch (press->key) {
		case SDLK_F: return press->modifiers & SDL_KMOD_ALT ? COMMAND_FIND_AND_REPLACE : COMMAND_FIND;
		case SDLK_G: return shift ? COMMAND_FIND_PREVIOUS : COMMAND_FIND_NEXT;
		case SDLK_E: return COMMAND_USE_SELECTION_FOR_FIND;
		case SDLK_J: return COMMAND_JUMP_TO_SELECTION;
		default: return COMMAND_NONE;
	}
}

CommandState find_bar_validate_command(const FindBar *bar, Command command) {
	bool valid = bar->text_view && bar->text_view->selectable;
	switch (command) {
		case COMMAND_FIND:
		case COMMAND_FIND_NEXT:
		case COMMAND_FIND_PREVIOUS:
		case COMMAND_JUMP_TO_SELECTION: break;
		case COMMAND_FIND_AND_REPLACE: valid = valid && bar->text_view->editable; break;
		case COMMAND_USE_SELECTION_FOR_FIND: valid = valid && get_selection(bar).length; break;
		default: return COMMAND_UNHANDLED;
	}
	return valid ? COMMAND_ENABLED : COMMAND_DISABLED;
}

static void use_selection(FindBar *bar) {
	const StringRange range = get_selection(bar);
	AttributedText *text = text_content_storage_copy(bar->text_view->storage, range);
	if (text) find_bar_set_search_string(bar, attributed_text_get_string(text));
	attributed_text_destroy(text);
}

void find_bar_perform_command(FindBar *bar, Command command) {
	switch (command) {
		case COMMAND_FIND:
		case COMMAND_FIND_AND_REPLACE: find_bar_show(bar, command == COMMAND_FIND_AND_REPLACE); break;
		case COMMAND_FIND_NEXT:
		case COMMAND_FIND_PREVIOUS:
			if (!find_bar_is_visible(bar)) set_string(bar, system_clipboard_get_find_string()); // 可能在另一个输入框中改变了
			find_bar_find_next(bar, command == COMMAND_FIND_PREVIOUS);
			break;
		case COMMAND_USE_SELECTION_FOR_FIND: use_selection(bar); break;
		case COMMAND_JUMP_TO_SELECTION: text_view_scroll_range_to_visible(bar->text_view, get_selection(bar)); break;
		default: break;
	}
}

static CommandState SDLCALL validate_command(View *view, Command command, MenuItem *item) {
	(void)item;
	return find_bar_validate_command(to_bar(view), command);
}

static void SDLCALL perform_command(View *view, Command command) {
	find_bar_perform_command(to_bar(view), command);
}

static bool SDLCALL press_began(View *view, const KeyPress *press) {
	FindBar *bar = to_bar(view);
	const Command command = find_bar_get_command(press);
	if (command) {
		if (find_bar_validate_command(bar, command) == COMMAND_ENABLED) find_bar_perform_command(bar, command);
		return true;
	}
	if (press->key != SDLK_ESCAPE) return false;
	find_bar_hide(bar);
	return true;
}

static const ViewResponder bar_responder = {.press_began = press_began, .validate_command = validate_command, .perform_command = perform_command};

// 搜索框中的 Esc 原来是清空，在这里是关闭查找栏。
static const ViewResponder *search_super, *replace_super;

static void select_token_before(TextField *field) {
	int index;
	for (const char *p = field->text; (p = SDL_strstr(p, TOKEN_OPEN)) && (size_t)(p - field->text) < field->caret; p++) {
		const size_t start = (size_t)(p - field->text), length = read_token(p, &index);
		if (length && start + length == field->caret) {
			text_field_select(field, start, start + length);
			return;
		}
	}
}

static bool SDLCALL field_press_began(View *view, const KeyPress *press) {
	const TextField *field = TO_VIEW(view, TextField);
	FindBar *bar = to_bar(view->parent);
	if (!field->mark_length && (press->key == SDLK_ESCAPE || find_bar_get_command(press))) return press_began(view->parent, press);
	if (press->key == SDLK_BACKSPACE && !field->mark_length && field->anchor == field->caret && !press->modifiers) select_token_before(TO_VIEW(view, TextField)); // 整个匹配符一起删除
	return (view == &bar->search_field->base ? search_super : replace_super)->press_began(view, press);
}

static const ViewResponder *get_field_responder(const ViewResponder *original, const ViewResponder **super, ViewResponder *responder) {
	if (!*super) {
		*super = original;
		*responder = *original;
		responder->press_began = field_press_began;
	}
	return responder;
}

// MARK: ---控件的动作---
static void SDLCALL search_text_changed(TextField *field) {
	FindBar *bar = to_bar(field->base.parent);
	system_clipboard_set_find_string(field->text);
	start_searching(bar, true);
}

static void SDLCALL submit_search(SearchField *search) {
	if (search->field.length) find_bar_find_next(to_bar(search->base.parent), SDL_GetModState() & SDL_KMOD_SHIFT);
}

static void SDLCALL submit_replacement(TextField *field) {
	find_bar_replace(to_bar(field->base.parent), true);
}

static void SDLCALL replacement_changed(TextField *field) {
	FindBar *bar = to_bar(field->base.parent);
	set_count(bar, bar->replace_label, -1);
}

static void SDLCALL step(SegmentedControl *control, int segment) {
	find_bar_find_next(to_bar(control->base.parent), segment == 0);
}

static void SDLCALL perform_replace(SegmentedControl *control, int segment) {
	FindBar *bar = to_bar(control->base.parent);
	if (segment) find_bar_replace_all(bar, SDL_GetModState() & SDL_KMOD_ALT); // 按住 Option 时只替换选中的部分，与系统相同
	else find_bar_replace(bar, true);
}

static void SDLCALL close_bar(Button *button, void *context) {
	(void)context;
	find_bar_hide(to_bar(button->base.parent));
}

static void SDLCALL toggle_replace(Button *button, void *context) {
	(void)context;
	FindBar *bar = to_bar(button->base.parent);
	const bool shows = button_get_state(button) == CONTROL_STATE_ON;
	if (!shows && bar->replace_field->base.is_first_responder) view_become_first_responder(&bar->search_field->base);
	set_shows_replace(bar, shows);
}

static FindBar *get_menu_bar(const MenuItem *item) {
	const SearchField *search = item->menu->userdata;
	return to_bar(search->base.parent);
}

static void SDLCALL toggle_case(MenuItem *item) {
	FindBar *bar = get_menu_bar(item);
	find_bar_set_options(bar, (TextSearchOptions){.matches_case = !bar->options.matches_case, .match_type = bar->options.match_type});
}

static void SDLCALL toggle_wrap(MenuItem *item) {
	FindBar *bar = get_menu_bar(item);
	bar->wraps_around = !bar->wraps_around;
}

static void SDLCALL choose_contains(MenuItem *item) {
	FindBar *bar = get_menu_bar(item);
	find_bar_set_options(bar, (TextSearchOptions){bar->options.matches_case, TEXT_MATCH_CONTAINS});
}

static void SDLCALL choose_starts_with(MenuItem *item) {
	FindBar *bar = get_menu_bar(item);
	find_bar_set_options(bar, (TextSearchOptions){bar->options.matches_case, TEXT_MATCH_STARTS_WITH});
}

static void SDLCALL choose_full_word(MenuItem *item) {
	FindBar *bar = get_menu_bar(item);
	find_bar_set_options(bar, (TextSearchOptions){bar->options.matches_case, TEXT_MATCH_FULL_WORD});
}

// 放进正在使用的输入框，没有时为查找的。
static void SDLCALL insert_token(MenuItem *item) {
	FindBar *bar = item->menu->userdata;
	char text[64];
	write_token(text, sizeof text, (int)(intptr_t)item->userdata);
	View *field = bar->replace_field->base.is_first_responder ? &bar->replace_field->base : &bar->search_field->base;
	view_become_first_responder(field);
	field->responder->insert_text(field, text);
}

static void add_tokens(FindBar *bar, Menu *menu) {
	Menu *submenu = menu_create();
	menu_add_separator(menu);
	MenuItem *parent = submenu ? menu_add_item(menu, translate("插入匹配符", "Insert Pattern"), NULL, 0) : NULL;
	if (!parent) {
		menu_destroy(submenu);
		return;
	}
	parent->submenu = submenu;
	submenu->userdata = bar;
	for (size_t i = 0; i < SDL_arraysize(tokens); i++) {
		if (tokens[i].token == TEXT_SEARCH_TAB || tokens[i].token == TEXT_SEARCH_EMAIL) menu_add_separator(submenu);
		MenuItem *item = menu_add_item(submenu, translate(tokens[i].chinese, tokens[i].english), insert_token, 0);
		if (item) item->userdata = (void *)(intptr_t)i;
	}
}

static void SDLCALL add_options(SearchField *search, Menu *menu) {
	const FindBar *bar = to_bar(search->base.parent);
	const struct { const char *chinese, *english; void (SDLCALL *action)(MenuItem *item); bool is_on; } items[] = {
		{"忽略大小写", "Ignore Case", toggle_case, !bar->options.matches_case}, {"循环查找", "Wrap Around", toggle_wrap, bar->wraps_around}, {NULL, NULL, NULL, false},
		{"包含", "Contains", choose_contains, bar->options.match_type == TEXT_MATCH_CONTAINS}, {"开头是", "Starts With", choose_starts_with, bar->options.match_type == TEXT_MATCH_STARTS_WITH},
		{"整个词", "Full Word", choose_full_word, bar->options.match_type == TEXT_MATCH_FULL_WORD}
	};
	for (size_t i = 0; i < SDL_arraysize(items); i++) {
		MenuItem *item = items[i].action ? menu_add_item(menu, translate(items[i].chinese, items[i].english), items[i].action, 0) : menu_add_separator(menu);
		if (item && items[i].is_on) item->state = MENU_ITEM_ON;
	}
	add_tokens(to_bar(search->base.parent), menu);
}

// MARK: ---动画---
// 开始的时间从第一次更新算起，返回经过的时间。
static Uint64 get_elapsed(Uint64 *start, Uint64 now) {
	if (*start == 1) *start = now;
	return now > *start ? now - *start : 0;
}

bool find_bar_update(FindBar *bar, Uint64 now, Uint64 *next) {
	bool changed = false;
	if (bar->waits) {
		if (bar->show_time <= SHORT_DELAY) bar->show_time += now;
		if (now < bar->show_time) {
			view_request_update(next, bar->show_time);
			return false;
		}
		bar->waits = false;
		if (bar->indicator_alpha > 0) bar->pulse_start = 1;
		changed = true;
	}
	if (bar->overlay_start) {
		const float progress = (float)get_elapsed(&bar->overlay_start, now) / (float)OVERLAY_TIME;
		bar->overlay_alpha = SDL_min(progress, 1);
		if (progress >= 1) bar->overlay_start = 0;
		changed = true;
	}
	if (bar->pulse_start) {
		const Uint64 elapsed = get_elapsed(&bar->pulse_start, now), duration = bar->fades ? FADING_PULSE_TIME : PULSE_TIME, fade = duration + HOLD_TIME;
		const float progress = SDL_min((float)elapsed / (float)duration, 1);
		bar->pulse_scale = 1 + PULSE_SCALE * 2 * SDL_min(progress, 1 - progress);
		if (bar->fades && elapsed > fade) bar->indicator_alpha = SDL_max(1 - (float)(elapsed - fade) / (float)FADE_TIME, 0);
		if (elapsed >= (bar->fades ? fade + FADE_TIME : duration)) bar->pulse_start = 0;
		changed = true;
	}
	if (bar->wrap_start) {
		const float progress = (float)get_elapsed(&bar->wrap_start, now) / (float)WRAP_TIME;
		bar->wrap_alpha = SDL_max(1 - progress, 0);
		if (progress >= 1) bar->wrap_start = 0;
		changed = true;
	}
	if (bar->overlay_start || bar->pulse_start || bar->wrap_start) view_request_update(next, now);
	return changed;
}

// MARK: ---绘制---
typedef struct RectList {
	SDL_FRect rects[VISIBLE_LIMIT];
	int count;
} RectList;

typedef struct SegmentQuery {
	RectList *list;
	SDL_FPoint origin;
	const ViewDrawContext *ctx;
} SegmentQuery;

// 对齐到像素，相邻的部分之间才没有缝隙。
static float snap(float value, float offset, float scale) {
	return SDL_roundf((value + offset) * scale) / scale - offset;
}

static SDL_FRect snap_rect(SDL_FRect rect, const ViewDrawContext *ctx) {
	const float x = snap(rect.x, ctx->offset_x, ctx->scale), y = snap(rect.y, ctx->offset_y, ctx->scale);
	return (SDL_FRect){x, y, snap(rect.x + rect.w, ctx->offset_x, ctx->scale) - x, snap(rect.y + rect.h, ctx->offset_y, ctx->scale) - y};
}

static bool SDLCALL collect_segment(void *context, StringRange range, SDL_FRect rect, float baseline) {
	(void)range, (void)baseline;
	const SegmentQuery *query = context;
	rect.x += query->origin.x;
	rect.y += query->origin.y;
	if (rect.w > 0 && query->list->count < VISIBLE_LIMIT) query->list->rects[query->list->count++] = snap_rect(rect, query->ctx);
	return query->list->count < VISIBLE_LIMIT;
}

static void collect_range(const FindBar *bar, StringRange range, RectList *list, const ViewDrawContext *ctx) {
	const View *content = &bar->text_view->content;
	SegmentQuery query = {list, {content->x, content->y}, ctx};
	text_layout_manager_enumerate_segments(bar->text_view->manager, range, TEXT_SEGMENT_STANDARD, collect_segment, &query);
}

typedef struct Span {
	float start, end;
} Span;

static int SDLCALL compare_floats(const void *a, const void *b) {
	const float left = *(const float *)a, right = *(const float *)b;
	return left < right ? -1 : left > right;
}

// list 扩大 inset 之后，在 [top, bottom) 这一排占据的几段，互相不重叠。
static int get_spans(const RectList *list, float inset, float top, float bottom, Span *spans) {
	int count = 0;
	for (int i = 0; i < list->count; i++) {
		const SDL_FRect *rect = &list->rects[i];
		if (rect->y - inset <= top && rect->y + rect->h + inset >= bottom) spans[count++] = (Span){rect->x - inset, rect->x + rect->w + inset};
	}
	SDL_qsort(spans, (size_t)count, sizeof *spans, compare_floats);
	int merged = 0;
	for (int i = 0; i < count; i++) {
		if (merged && spans[i].start <= spans[merged - 1].end) spans[merged - 1].end = SDL_max(spans[merged - 1].end, spans[i].end);
		else spans[merged++] = spans[i];
	}
	return merged;
}

// 填充 area 中没有被 holes 盖住的部分，两者先各自扩大。
static bool fill_difference(const RectList *area, float area_inset, const RectList *holes, float hole_inset, SDL_Color color, ViewDrawContext *ctx) {
	const int total = (area->count + holes->count) * 2;
	float *edges = SDL_malloc((size_t)SDL_max(total, 1) * sizeof *edges);
	Span *spans = SDL_malloc((size_t)(area->count + holes->count + 1) * sizeof *spans), *gaps = spans ? spans + area->count : NULL;
	bool ok = edges && spans;
	int count = 0;
	for (int i = 0; ok && i < area->count; i++) edges[count++] = area->rects[i].y - area_inset, edges[count++] = area->rects[i].y + area->rects[i].h + area_inset;
	for (int i = 0; ok && i < holes->count; i++) edges[count++] = holes->rects[i].y - hole_inset, edges[count++] = holes->rects[i].y + holes->rects[i].h + hole_inset;
	if (ok) SDL_qsort(edges, (size_t)count, sizeof *edges, compare_floats);
	for (int i = 0; ok && i + 1 < count; i++) {
		const float top = edges[i], bottom = edges[i + 1];
		if (bottom <= top) continue;
		const int filled = get_spans(area, area_inset, top, bottom, spans), hole_count = filled ? get_spans(holes, hole_inset, top, bottom, gaps) : 0;
		for (int k = 0; ok && k < filled; k++) {
			float x = spans[k].start;
			for (int m = 0; ok && m <= hole_count && x < spans[k].end; m++) {
				const float end = m < hole_count ? SDL_min(gaps[m].start, spans[k].end) : spans[k].end;
				if (end > x) ok = control_draw_shape((SDL_FRect){x, top, end - x, bottom - top}, 0, color, ctx);
				if (m < hole_count) x = SDL_max(x, gaps[m].end);
			}
		}
	}
	SDL_free(edges);
	SDL_free(spans);
	return ok;
}

// 看得见的范围，与 content 的 x、y 使用同一坐标。
static SDL_FRect get_visible_rect(const FindBar *bar) {
	const ScrollView *scroll = &bar->text_view->scroll;
	const SDL_FPoint offset = scroll_view_get_offset(scroll);
	return (SDL_FRect){scroll->base.x + offset.x, scroll->base.y + offset.y, scroll->x.viewport, scroll->y.viewport};
}

static bool draw_overlay(const FindBar *bar, RectList *holes, ViewDrawContext *ctx) {
	const StringRange visible = text_layout_manager_get_viewport_range(bar->text_view->manager);
	holes->count = 0;
	for (int i = SDL_max(text_search_get_index(bar->matches, bar->match_count, visible.start) - 1, 0); i < bar->match_count && holes->count < VISIBLE_LIMIT; i++) {
		if (bar->matches[i].start > visible.start + visible.length) break;
		if (bar->matches[i].start + bar->matches[i].length > visible.start) collect_range(bar, bar->matches[i], holes, ctx);
	}
	RectList *area = SDL_malloc(sizeof *area);
	if (!area) return false;
	area->rects[0] = snap_rect(get_visible_rect(bar), ctx);
	area->count = 1;
	// 依次为变暗的部分、阴影和白边。
	const bool ok = fill_difference(area, 0, holes, 0, OVERLAY_COLOR, ctx) && fill_difference(holes, 2, holes, 1, (SDL_Color){0, 0, 0, 40}, ctx) && fill_difference(holes, 1, holes, 0, (SDL_Color){255, 255, 255, 255}, ctx);
	SDL_free(area);
	return ok;
}

// 黄色的一处和上面的文字。放大的途中作为一个临时的视图绘制。
typedef struct Indicator {
	View base;
	const FindBar *bar;
	const RectList *list;
} Indicator;

static bool SDLCALL draw_indicator_content(const View *base, ViewDrawContext *ctx) {
	static const Shadow shadows[] = {{.color = {0, 0, 0, 255}, .radius = 1, .opacity = 0.45f}, {.color = {0, 0, 0, 255}, .radius = 5, .offset_y = 1, .opacity = 0.2f}};
	const Indicator *indicator = (const Indicator *)(const void *)base;
	const RectList *list = indicator->list;
	for (int i = 0; i < 2; i++) {
		for (int k = 0; k < list->count; k++) {
			const SDL_FRect *rect = &list->rects[k];
			const View shape = {.x = rect->x, .y = rect->y, .width = rect->w, .height = rect->h, .background = background_color(HIGHLIGHT_COLOR), .opacity = 1, .shadow = shadows[i]};
			if (!view_draw_shadow(&shape, ctx)) return false;
		}
	}
	for (int k = 0; k < list->count; k++) if (!control_draw_shape(list->rects[k], 0, HIGHLIGHT_COLOR, ctx)) return false;
	const FindBar *bar = indicator->bar;
	const View *content = &bar->text_view->content;
	return text_layout_manager_draw_range(bar->text_view->manager, bar->indicated, (SDL_FPoint){content->x, content->y}, COLOR_LABEL, COLOR_LABEL, ctx);
}

static bool draw_indicator(const FindBar *bar, RectList *list, ViewDrawContext *ctx) {
	static const ViewClass indicator_class = {.draw_content = draw_indicator_content, .get_drawn_bounds = view_draws_nearby};
	list->count = 0;
	collect_range(bar, bar->indicated, list, ctx);
	if (!list->count) return true;
	SDL_FRect bounds = list->rects[0];
	for (int i = 1; i < list->count; i++) SDL_GetRectUnionFloat(&bounds, &list->rects[i], &bounds);
	Indicator indicator = {.bar = bar, .list = list};
	View *view = &indicator.base;
	view_init(view);
	view->view_class = &indicator_class;
	view->appearance = APPEARANCE_LIGHT; // 深色外观时文字也是黑色
	view->opacity = bar->indicator_alpha;
	view->transform.scale_x = view->transform.scale_y = bar->pulse_scale;
	view->sizing_rule_horizontal = view->sizing_rule_vertical = SIZING_RULE_FIXED;
	view->width = bounds.w;
	view->height = bounds.h;
	view->x = bounds.x;
	view->y = bounds.y;
	const bool ok = view_draw_tree(view, ctx);
	view_destroy(view);
	return ok;
}

// 从头继续查找时，中间显示一会儿的箭头。
static bool draw_wrapped(const FindBar *bar, ViewDrawContext *ctx) {
	static ControlSymbol arrow = {
		.data = "M43 48A21 21 0 0 1 85 48V52H92.5L82 66L71.5 52H79V48A15 15 0 0 0 49 48V80A15 15 0 0 0 79 80V76H85V80A21 21 0 0 1 43 80Z", .size = {128, 128}
	};
	const SDL_FRect visible = get_visible_rect(bar);
	const SDL_FRect rect = {visible.x + (visible.w - WRAP_SIZE) / 2, visible.y + (visible.h - WRAP_SIZE) / 2, WRAP_SIZE, WRAP_SIZE};
	const Uint8 alpha = (Uint8)SDL_lroundf(bar->wrap_alpha * 255);
	struct PathCache *cache = NULL;
	const bool ok = control_draw_shape(rect, 14, (SDL_Color){0, 0, 0, (Uint8)(alpha * 36 / 100)}, ctx) && control_draw_symbol(&arrow, rect, (SDL_Color){255, 255, 255, alpha}, &cache, ctx);
	control_clear_symbol(&cache);
	return ok;
}

bool find_bar_draw(const FindBar *bar, ViewDrawContext *ctx) {
	if (bar->waits) return true;
	RectList *list = SDL_malloc(sizeof *list);
	if (!list) return false;
	ViewDrawContext overlay = *ctx;
	overlay.opacity *= bar->overlay_alpha;
	bool ok = !bar->is_searching || bar->overlay_alpha <= 0 || draw_overlay(bar, list, &overlay);
	if (ok && bar->indicator_alpha > 0) ok = draw_indicator(bar, list, ctx);
	if (ok && bar->wrap_start) ok = draw_wrapped(bar, ctx);
	SDL_free(list);
	return ok;
}

static bool SDLCALL draw_content(const View *view, ViewDrawContext *ctx) {
	return control_draw_shape((SDL_FRect){view->x, view->y + view->height - 1, view->width, 1}, 0, COLOR_SEPARATOR, ctx);
}

// MARK: ---布局---
// 数量显示在输入框的右端，文字让出它的位置。
static float place_count(const View *field, Label *label, float trailing) {
	View *view = &label->base;
	const bool shown = *label_get_text(label);
	view_layout_in(view, (SDL_FRect){field->x + field->width - trailing - view->width, field->y + (field->height - view->height) / 2, view->width, view->height});
	return shown ? view->width + COUNT_GAP : 0;
}

static void place(View *view, float x, float y, float width, float height, float row_height) {
	view_layout_in(view, (SDL_FRect){x, y + (row_height - height) / 2, width, height});
}

static bool SDLCALL layout_subviews(View *view, LayoutStep step) {
	FindBar *bar = to_bar(view);
	View *search = &bar->search_field->base, *replace = &bar->replace_field->base, *steps = &bar->step_buttons->base, *actions = &bar->replace_buttons->base;
	View *done = &bar->done_button->base, *toggle = &bar->replace_toggle->base;
	if (step != LAYOUT_POSITION) return true;
	const float left = view->x + BAR_PADDING, right = view->x + view->width - BAR_PADDING, y = view->y + ROW_Y;
	place(toggle, right - toggle->width, y, toggle->width, toggle->height, ROW_HEIGHT);
	if (bar->shows_replace) { // 两个输入框一样宽，上一行的箭头变宽
		const float y2 = view->y + REPLACE_ROW_Y, width = SDL_max(right - left - actions->width - done->width - BAR_PADDING * 2, 0);
		place(done, right - done->width, y2, done->width, done->height, REPLACE_ROW_HEIGHT);
		place(actions, left + width + BAR_PADDING, y2, actions->width, actions->height, REPLACE_ROW_HEIGHT);
		place(replace, left, y2, width, REPLACE_ROW_HEIGHT, REPLACE_ROW_HEIGHT);
		place(search, left, y, width, ROW_HEIGHT, ROW_HEIGHT);
		place(steps, left + width + BAR_PADDING, y, SDL_max(toggle->x - left - width - BAR_PADDING * 2, 0), steps->height, ROW_HEIGHT);
	} else {
		place(done, toggle->x - BAR_PADDING - done->width, y, done->width, done->height, ROW_HEIGHT);
		place(steps, done->x - BAR_PADDING - steps->width, y, steps->width, steps->height, ROW_HEIGHT);
		place(search, left, y, SDL_max(steps->x - BAR_PADDING - left, 0), ROW_HEIGHT, ROW_HEIGHT);
	}
	const float clear = ROW_HEIGHT; // 右端的清除按钮
	const float search_padding = clear + place_count(search, bar->match_label, clear), replace_padding = COUNT_GAP + place_count(replace, bar->replace_label, COUNT_GAP * 1.5f);
	if (search->padding.right != search_padding) search->padding.right = search_padding, search->internal.layout.valid = false;
	if (replace->padding.right != replace_padding) replace->padding.right = replace_padding, replace->internal.layout.valid = false;
	view_layout_in(search, (SDL_FRect){search->x, search->y, search->width, search->height});
	if (bar->shows_replace) view_layout_in(replace, (SDL_FRect){replace->x, replace->y, replace->width, replace->height});
	return true;
}

static float SDLCALL get_min_width(View *view) {
	(void)view;
	return 0;
}

// MARK: ---LifeCycle---
void find_bar_detach(FindBar *bar) {
	if (bar->text_view) bar->text_view->find_bar = NULL;
	bar->text_view = NULL;
	clear_matches(bar);
	bar->is_searching = false;
}

static void SDLCALL deinit_view(View *view) {
	FindBar *bar = to_bar(view);
	for (BarGuard *guard = guards; guard; guard = guard->outer) if (guard->bar == bar) guard->bar = NULL;
	if (bar->text_view) view_set_needs_display(&bar->text_view->base);
	find_bar_detach(bar);
}

static const ViewClass bar_class = {.layout_subviews = layout_subviews, .get_min_width = get_min_width, .draw_content = draw_content, .deinit = deinit_view};

static View *create_arrow(bool backward) {
	static Path *paths[2]; // 一直保留
	if (!paths[backward]) paths[backward] = path_create_svg(backward ? "M10 3L5 8L10 13" : "M6 3L11 8L6 13");
	Shape *icon = shape_create(paths[backward]);
	if (!icon) return NULL;
	icon->view_box = (SDL_FRect){0, 0, 16, 16};
	icon->fill_color.a = 0;
	icon->stroke_color = COLOR_LABEL;
	icon->stroke = (StrokeStyle){.width = 1.6f, .cap = LINE_CAP_ROUND, .join = LINE_JOIN_ROUND, .trim_end = 1};
	return &icon->base;
}

static void add(FindBar *bar, View *view) {
	view_add_subview(&bar->base, view);
	view_release(view); // 由 bar 持有
}

static Label *create_count(FindBar *bar) {
	Label *label = label_create("");
	if (!label) return NULL;
	label_set_font(label, COUNT_FONT_SIZE, FONT_WEIGHT_REGULAR);
	label->text_color = COLOR_SECONDARY_LABEL;
	label->max_lines = 1;
	label->base.user_interaction_enabled = false;
	add(bar, &label->base);
	return label;
}

bool find_bar_init(FindBar *bar, TextView *text_view) {
	static ViewResponder search_responder, replace_responder;
	*bar = (FindBar){.wraps_around = true, .current_match = -1, .pulse_scale = 1};
	View *base = &bar->base;
	view_init(base);
	base->view_class = &bar_class;
	base->responder = &bar_responder;
	base->sizing_rule_horizontal = SIZING_RULE_GROW;
	base->sizing_rule_vertical = SIZING_RULE_FIXED;
	base->height = BAR_HEIGHT;
	base->hidden = true;
	bar->search_field = search_field_create();
	bar->replace_field = text_field_create(NULL);
	bar->step_buttons = segmented_control_create(SEGMENT_SWITCH_TRACKING_MOMENTARY);
	bar->replace_buttons = segmented_control_create(SEGMENT_SWITCH_TRACKING_MOMENTARY);
	bar->done_button = button_create(translate("完成", "Done"));
	bar->replace_toggle = button_create_checkbox(translate("替换", "Replace"));
	if (!bar->search_field || !bar->replace_field || !bar->step_buttons || !bar->replace_buttons || !bar->done_button || !bar->replace_toggle) return false;
	// 顺序也是按 Tab 切换的顺序。
	add(bar, &bar->search_field->base);
	add(bar, &bar->step_buttons->base);
	add(bar, &bar->replace_field->base);
	add(bar, &bar->replace_buttons->base);
	add(bar, &bar->done_button->base);
	add(bar, &bar->replace_toggle->base);
	bar->match_label = create_count(bar);
	bar->replace_label = create_count(bar);
	if (!bar->match_label || !bar->replace_label) return false;

	SearchField *search = bar->search_field;
	search_field_set_control_size(search, CONTROL_SIZE_SMALL);
	search_field_set_shows_recents(search, true);
	text_field_set_placeholder(&search->field, translate("查找", "Find"));
	search->sends_whole_search_string = true; // 输入时由 on_change 查找，按回车时为下一个
	search->menu_needs_update = add_options;
	search->on_search = submit_search;
	search->field.on_change = search_text_changed;
	search->base.responder = get_field_responder(search->base.responder, &search_super, &search_responder);
	TextField *replace = bar->replace_field;
	text_field_set_control_size(replace, CONTROL_SIZE_SMALL);
	text_field_set_placeholder(replace, translate("替换", "Replace"));
	replace->on_submit = submit_replacement;
	replace->on_change = replacement_changed;
	replace->base.responder = get_field_responder(replace->base.responder, &replace_super, &replace_responder);
	for (int i = 0; i < 2; i++) {
		View *arrow = create_arrow(!i);
		segmented_control_add_segment(bar->step_buttons, NULL, arrow);
		view_release(arrow); // 由分段选择持有
	}
	segmented_control_set_control_size(bar->step_buttons, CONTROL_SIZE_SMALL);
	bar->step_buttons->on_change = step;
	segmented_control_add_segment(bar->replace_buttons, translate("替换", "Replace"), NULL);
	segmented_control_add_segment(bar->replace_buttons, translate("全部", "All"), NULL);
	segmented_control_set_control_size(bar->replace_buttons, CONTROL_SIZE_SMALL);
	bar->replace_buttons->on_change = perform_replace;
	button_set_control_size(bar->done_button, CONTROL_SIZE_SMALL);
	button_set_action(bar->done_button, close_bar, NULL, NULL);
	button_set_control_size(bar->replace_toggle, CONTROL_SIZE_SMALL);
	button_set_action(bar->replace_toggle, toggle_replace, NULL, NULL);
	set_shows_replace(bar, false);

	if (text_view && text_view->find_bar) find_bar_detach(text_view->find_bar);
	bar->text_view = text_view;
	if (text_view) text_view->find_bar = bar;
	update_buttons(bar);
	return true;
}

FindBar *find_bar_create(TextView *text_view) {
	FindBar *bar = calloc(1, sizeof *bar);
	if (!bar) return NULL;
	const bool ok = find_bar_init(bar, text_view);
	view_manage_allocation(&bar->base);
	if (ok) return bar;
	view_release(&bar->base);
	return NULL;
}
