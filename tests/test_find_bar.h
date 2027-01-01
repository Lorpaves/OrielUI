#pragma once
#include "Controls/FindBar.h"
#include "test_text_drag.h"

static bool finds(const char *text, const char *pattern, TextSearchOptions options, const char *expected) {
	char found[256] = "";
	int count;
	StringRange *ranges = text_search_find_all(text, SDL_strlen(text), pattern, options, &count);
	for (int i = 0; i < count; i++) {
		char part[32];
		SDL_snprintf(part, sizeof part, "%s%zu+%zu", i ? " " : "", ranges[i].start, ranges[i].length);
		SDL_strlcat(found, part, sizeof found);
		assert(text_search_get_index(ranges, count, ranges[i].start) == i && text_search_get_index(ranges, count, ranges[i].start + 1) == i + 1);
	}
	SDL_free(ranges);
	const bool same = SDL_strcmp(found, expected) == 0;
	if (!same) fprintf(stderr, "  %s 中的 %s：%s，应为 %s\n", text, pattern, found, expected);
	return same;
}

static void test_text_search(void) {
	const TextSearchOptions plain = {0}, exact = {.matches_case = true}, starts = {.match_type = TEXT_MATCH_STARTS_WITH}, whole = {.match_type = TEXT_MATCH_FULL_WORD};
	assert(finds("one two One", "one", plain, "0+3 8+3") && finds("one two One", "One", exact, "8+3") && finds("aaaa", "aa", plain, "0+2 2+2") && finds("abc", "", plain, "") && finds("", "a", plain, ""));
	assert(finds("ÀÉ àé", "àé", plain, "0+4 5+4") && finds("ÀÉ àé", "àé", exact, "5+4") && finds("ПРИВЕТ", "привет", plain, "0+12"));
	// 不区分全角和半角，区分重音符号，不会只找到一个字的一部分。
	assert(finds("ＡＢＣ abc", "abc", plain, "0+9 10+3") && finds("ＡＢＣ", "abc", exact, "") && finds("カナ ｶﾅ", "ｶﾅ", plain, "0+6 7+6"));
	assert(finds("cafe\xCC\x81 café", "cafe", plain, "") && finds("cafe\xCC\x81 cafe", "cafe", plain, "7+4"));
	assert(finds("中文，中文字", "中文", plain, "0+6 9+6"));
	assert(finds("catalog cat bobcat cat.", "cat", starts, "0+3 8+3 19+3") && finds("catalog cat bobcat cat.", "cat", whole, "8+3 19+3") && finds("a\ncat\nb", "cat", whole, "2+3"));
	printf("PASS: %s\n", __func__);
}

#define T(token) text_search_get_token(TEXT_SEARCH_##token)

static bool replaces(const char *matched, const char *pattern, const char *replacement, const char *expected) {
	char *text = text_search_create_replacement(matched, SDL_strlen(matched), pattern, (TextSearchOptions){0}, replacement);
	const bool same = text && SDL_strcmp(text, expected) == 0;
	if (!same) fprintf(stderr, "  得到 %s\n", text ? text : "NULL");
	SDL_free(text);
	return same;
}

static bool finds_first(const char *text, const char *pattern, size_t start, size_t length, int total) {
	int count;
	StringRange *ranges = text_search_find_all(text, SDL_strlen(text), pattern, (TextSearchOptions){0}, &count);
	const bool same = count == total && (!count || (ranges[0].start == start && ranges[0].length == length));
	if (!same) fprintf(stderr, "  得到 %d 处 %d+%d\n", count, count ? (int)ranges[0].start : 0, count ? (int)ranges[0].length : 0);
	SDL_free(ranges);
	return same;
}

static void test_text_search_tokens(void) {
	char pattern[64], replacement[64];
	assert(finds_first("ab 12 345", T(DIGITS), 3, 2, 2));
	assert(finds_first("ab 中文_1, x", T(WORD), 0, 2, 3));
	assert(finds_first("a \t b", T(WHITE_SPACE), 1, 3, 1));
	assert(finds_first("a\tb\nc", T(TAB), 1, 1, 1));
	assert(finds_first("a\tb\nc", T(PARAGRAPH_BREAK), 3, 1, 1));
	assert(finds_first("x me.b@ex-a.com. y", T(EMAIL), 2, 13, 1));
	assert(finds_first("x me@b y", T(EMAIL), 0, 0, 0));
	assert(finds_first("see https://a.com/b?c=1#d now", T(URL), 4, 21, 1));
	assert(finds_first("call (212) 555-0123 now", T(PHONE), 5, 14, 1));
	assert(finds_first("call +1 212.555.0123", T(PHONE), 5, 15, 1));
	assert(finds_first("no 12345", T(PHONE), 0, 0, 0));
	SDL_snprintf(pattern, sizeof pattern, "a%sc", T(ANY)); // 尽量短，不跨行
	assert(finds_first("abc abbc ac\na\nc", pattern, 0, 3, 2));
	SDL_snprintf(pattern, sizeof pattern, "%scat", T(WORD_BREAK));
	assert(finds_first("concat cat", pattern, 7, 3, 1));
	SDL_snprintf(pattern, sizeof pattern, "%s5", T(DIGITS)); // 先取最长的，再退回
	assert(finds_first("1255", pattern, 0, 4, 1));
	assert(finds_first("123 45 5 65", pattern, 4, 2, 2));

	SDL_snprintf(pattern, sizeof pattern, "%s-%s", T(DIGITS), T(DIGITS));
	SDL_snprintf(replacement, sizeof replacement, "%s/%s%s", T(DIGITS), T(DIGITS), T(TAB));
	assert(replaces("10-20", pattern, replacement, "10/20\t"));
	SDL_snprintf(pattern, sizeof pattern, "%s %s", T(WORD_BREAK), T(DIGITS)); // 前面的文字不在找到的一处里
	assert(replaces(" 123", pattern, T(DIGITS), "123"));

	// 很长的一行也不会卡住。
	enum { LONG = 300000 };
	char *text = SDL_malloc(LONG + 1);
	assert(text);
	SDL_memset(text, 'a', LONG);
	text[LONG] = 0;
	const char *const first[] = {T(ANY), T(WORD)};
	for (int i = 0; i < 2; i++) {
		SDL_snprintf(pattern, sizeof pattern, "%sz", first[i]);
		const Uint64 start = SDL_GetTicks();
		assert(finds_first(text, pattern, 0, 0, 0) && SDL_GetTicks() - start < 10000);
	}
	SDL_free(text);
	printf("PASS: %s\n", __func__);
}

static void advance(View *root, int milliseconds) {
	static Uint64 now;
	if (now < SDL_GetTicksNS()) now = SDL_GetTicksNS();
	Uint64 next = VIEW_UPDATE_NEVER;
	view_update(root, now, &next);
	now += SDL_MS_TO_NS(milliseconds);
	view_update(root, now, &next);
}

static MenuItem *find_item(Menu *menu, const char *chinese, const char *english) {
	for (MenuItem *item = menu->first_item; item; item = item->next) {
		const char *title = menu_item_get_title(item);
		if (title && (SDL_strcmp(title, chinese) == 0 || SDL_strcmp(title, english) == 0)) return item;
	}
	return NULL;
}

// 插入匹配符：查找、替换时用找到的内容、整个删除、只需要撤销一次。
static void test_find_bar_tokens(void) {
	View root;
	init_box(&root, 510, 300);
	root.axis = AXIS_VERTICAL;
	TextView *view = add_text_view(&root, "a1-22 b333-4");
	FindBar *bar = find_bar_create(view);
	view_insert_subview_left(&root, &bar->base, &view->base);
	view_release(&bar->base);
	view_layout(&root);
	find_bar_show(bar, true);
	view_layout(&root);
	view_become_first_responder(&bar->search_field->base);
	find_bar_set_search_string(bar, "");
	Menu *menu = menu_create();
	menu->userdata = bar->search_field;
	bar->search_field->menu_needs_update(bar->search_field, menu);
	MenuItem *patterns = find_item(menu, "插入匹配符", "Insert Pattern");
	assert(patterns && patterns->submenu);
	MenuItem *digits = find_item(patterns->submenu, "数字", "Digits");
	assert(digits);
	digits->action(digits);
	type_text(&root, "-");
	digits->action(digits);
	assert(bar->match_count == 2 && bar->matches[0].start == 1 && bar->matches[0].length == 4 && bar->matches[1].start == 7 && bar->matches[1].length == 5);
	view_become_first_responder(&bar->replace_field->base);
	digits->action(digits);
	type_text(&root, "+");
	digits->action(digits);
	text_calls.changes = 0;
	assert(find_bar_replace_all(bar, false) == 2 && SDL_strcmp(text_view_get_text(view), "a1+22 b333+4") == 0 && text_calls.changes == 1);
	view_become_first_responder(&view->base);
	view_send_command(&root, COMMAND_UNDO);
	assert(SDL_strcmp(text_view_get_text(view), "a1-22 b333-4") == 0);
	// 一个删除键去掉整个匹配符，再按一次去掉普通的字。
	view_become_first_responder(&bar->search_field->base);
	text_field_select(&bar->search_field->field, bar->search_field->field.length, bar->search_field->field.length);
	const size_t length = bar->search_field->field.length;
	send_key(&root, SDLK_BACKSPACE, 0, false);
	const size_t token = length - bar->search_field->field.length;
	assert(token > 4 && length == token * 2 + 1);
	send_key(&root, SDLK_BACKSPACE, 0, false);
	assert(bar->search_field->field.length == token);
	// 很多处也合成一次修改。
	char *many = SDL_calloc(1, 200 * 3 + 1);
	for (int i = 0; i < 200; i++) SDL_memcpy(many + i * 3, i % 2 ? "x1\n" : "x2\n", 3);
	text_view_set_text(view, many);
	char text[64];
	SDL_snprintf(text, sizeof text, "x%s", bar->search_field->field.text);
	find_bar_set_search_string(bar, text);
	SDL_snprintf(text, sizeof text, "%sy", bar->search_field->field.text + 1);
	find_bar_set_replacement(bar, text);
	assert(find_bar_replace_all(bar, false) == 200 && SDL_strncmp(text_view_get_text(view), "2y\n1y\n2y\n", 9) == 0);
	SDL_free(many);
	menu_destroy(menu);
	view_destroy(&root);
	printf("PASS: %s\n", __func__);
}

static void test_find_bar(void) {
	View root;
	init_box(&root, 510, 300);
	root.axis = AXIS_VERTICAL;
	TextView *view = add_text_view(&root, "one two One three\none");
	FindBar *bar = find_bar_create(view);
	view_insert_subview_left(&root, &bar->base, &view->base);
	view_release(&bar->base);
	view_layout(&root);
	view_become_first_responder(&view->base);
	const float height = view->base.height;
	assert(!find_bar_is_visible(bar) && validate_command_for(view, COMMAND_FIND) == COMMAND_ENABLED && validate_command_for(view, COMMAND_USE_SELECTION_FOR_FIND) == COMMAND_DISABLED);
	// 显示之后占 32，开始输入。尺寸与系统相同。
	find_bar_set_search_string(bar, "");
	send_key(&root, SDLK_F, LINE_COMMAND_MOD, false);
	view_layout(&root);
	assert(find_bar_is_visible(bar) && bar->base.height == 32 && view->base.height == height - 32 && bar->search_field->base.is_first_responder);
	assert(bar->search_field->base.x == bar->base.x + 8 && bar->search_field->base.y == bar->base.y + 6 && bar->search_field->base.height == 20 && !segmented_control_is_selected(bar->step_buttons, 0));
	assert(is_close(bar->replace_toggle->base.x + bar->replace_toggle->base.width, bar->base.x + bar->base.width - 8, 0.01f));
	// 边输入边查找，从光标开始，不改变选择。
	type_text(&root, "one");
	assert(bar->match_count == 3 && bar->current_match == 0 && bar->is_searching && has_selected(view, 0, 0) && SDL_strcmp(label_get_text(bar->match_label), "3") == 0);
	advance(&root, 1000);
	assert(bar->overlay_alpha == 1 && bar->indicator_alpha == 1 && bar->pulse_scale == 1);
	send_key(&root, SDLK_RETURN, 0, false);
	assert(bar->current_match == 1 && bar->indicated.start == 8 && bar->search_field->base.is_first_responder);
	send_key(&root, SDLK_G, LINE_COMMAND_MOD, false);
	send_key(&root, SDLK_G, LINE_COMMAND_MOD, false);
	assert(bar->current_match == 0 && bar->wrap_start);
	send_key(&root, SDLK_G, LINE_COMMAND_MOD | SDL_KMOD_LSHIFT, false);
	assert(bar->current_match == 2);
	advance(&root, 1000);
	assert(!bar->wrap_start && !bar->pulse_start);
	bar->wraps_around = false;
	assert(!find_bar_find_next(bar, false) && bar->current_match == 2);
	bar->wraps_around = true;
	// 点两个箭头，焦点留在输入框。
	const View *arrows = &bar->step_buttons->base;
	for (int i = 0; i < 2; i++) { // 先到开头，再回到最后
		const SDL_FPoint arrow = {arrows->x + arrows->width * (i ? 0.25f : 0.75f), arrows->y + arrows->height / 2};
		press_times(&root, arrow.x, arrow.y, 1);
		release_held(&root, arrow.x, arrow.y);
		assert(bar->current_match == (i ? 2 : 0) && bar->search_field->base.is_first_responder);
		advance(&root, 1000);
	}
	// 只有一个字时等一会儿再显示。
	find_bar_hide(bar);
	assert(!find_bar_is_visible(bar) && view->base.is_first_responder && has_selected(view, 18, 21) && !bar->is_searching);
	send_key(&root, SDLK_F, LINE_COMMAND_MOD, false);
	assert(SDL_strcmp(find_bar_get_search_string(bar), "one") == 0 && bar->is_searching && bar->current_match == -1);
	find_bar_hide(bar);
	find_bar_set_search_string(bar, "");
	find_bar_show(bar, false);
	type_text(&root, "t");
	assert(bar->waits && bar->match_count == 2);
	advance(&root, 400);
	assert(bar->waits);
	advance(&root, 200);
	assert(!bar->waits && bar->indicator_alpha == 1);
	// 选项。
	find_bar_set_search_string(bar, "One");
	assert(bar->match_count == 3);
	find_bar_set_options(bar, (TextSearchOptions){.matches_case = true});
	assert(bar->match_count == 1);
	find_bar_set_options(bar, (TextSearchOptions){0});
	// 点击文字之后不再变暗，这时选中找到的一处。
	view_become_first_responder(&view->base);
	find_bar_end_searching(bar, false);
	text_view_select(view, 0, 0);
	send_key(&root, SDLK_G, LINE_COMMAND_MOD, false);
	assert(has_selected(view, 0, 3) && !bar->is_searching && bar->fades);
	send_key(&root, SDLK_G, LINE_COMMAND_MOD, false);
	assert(has_selected(view, 8, 11));
	advance(&root, 1000);
	assert(bar->indicator_alpha == 0);
	// 选中的文字用来查找。
	text_view_select(view, 4, 7);
	send_key(&root, SDLK_E, LINE_COMMAND_MOD, false);
	assert(SDL_strcmp(find_bar_get_search_string(bar), "two") == 0);
	// 替换：第一行和第二行的输入框一样宽，样式不变，每次只需要撤销一次。
	find_bar_set_search_string(bar, "one");
	text_view_select(view, 0, 3);
	text_view_add_style(view, (TextStyle){TEXT_WEIGHT, .weight = FONT_WEIGHT_BOLD});
	text_view_select(view, 0, 0);
	find_bar_show(bar, true);
	view_layout(&root);
	assert(bar->base.height == 58 && bar->replace_field->base.is_first_responder && bar->replace_field->base.width == bar->search_field->base.width && bar->replace_field->base.y == bar->base.y + 30);
	type_text(&root, "1");
	text_calls.changes = 0;
	send_key(&root, SDLK_RETURN, 0, false); // 还没有找到，先找第一处
	assert(bar->current_match == 0 && text_calls.changes == 0);
	send_key(&root, SDLK_RETURN, 0, false);
	assert(SDL_strcmp(text_view_get_text(view), "1 two One three\none") == 0 && is_bold(view, 0) && !is_bold(view, 2) && bar->match_count == 2 && bar->matches[bar->current_match].start == 6 && text_calls.changes == 1);
	assert(find_bar_replace_all(bar, false) == 2 && SDL_strcmp(text_view_get_text(view), "1 two 1 three\n1") == 0 && SDL_strcmp(label_get_text(bar->replace_label), "2") == 0 && text_calls.changes == 2);
	view_send_command(&view->base, COMMAND_NONE);
	view_become_first_responder(&view->base);
	view_send_command(&root, COMMAND_UNDO);
	assert(SDL_strcmp(text_view_get_text(view), "1 two One three\none") == 0);
	view_send_command(&root, COMMAND_UNDO);
	assert(SDL_strcmp(text_view_get_text(view), "one two One three\none") == 0 && is_bold(view, 0));
	text_view_select(view, 4, 21);
	assert(find_bar_replace_all(bar, true) == 2 && SDL_strcmp(text_view_get_text(view), "one two 1 three\n1") == 0);
	// 应用不允许、不能编辑时不能替换。
	text_calls.refuses = false;
	text_view_set_editable(view, false);
	assert(find_bar_replace_all(bar, false) == 0 && validate_command_for(view, COMMAND_FIND_AND_REPLACE) == COMMAND_DISABLED && validate_command_for(view, COMMAND_FIND) == COMMAND_ENABLED);
	text_view_set_editable(view, true);
	// 内容改变之后重新查找，输入时不再变暗。
	find_bar_show(bar, false);
	assert(bar->is_searching && bar->match_count == 1);
	text_view_insert_text(view, "one ");
	assert(!bar->is_searching && !bar->is_valid);
	assert(find_bar_find_next(bar, false) && bar->match_count == 2);
	// 很多处合成一次修改。
	char *many = SDL_calloc(1, 3001);
	for (int i = 0; i < 1000; i++) SDL_memcpy(many + i * 3, i % 2 ? "ab\n" : "cb\n", 3);
	text_view_set_text(view, many);
	find_bar_set_search_string(bar, "b");
	find_bar_set_replacement(bar, "xyz");
	assert(find_bar_replace_all(bar, false) == 1000 && text_view_get_length(view) == 5000 && SDL_strncmp(text_view_get_text(view), "cxyz\naxyz\n", 10) == 0 && SDL_strcmp(label_get_text(bar->replace_label), "1,000") == 0);
	view_become_first_responder(&view->base);
	view_send_command(&root, COMMAND_UNDO);
	assert(SDL_strcmp(text_view_get_text(view), many) == 0);
	SDL_free(many);
	// 看不见时滚动到正中间。
	find_bar_set_search_string(bar, "ab");
	text_view_select(view, 1500, 1500);
	find_bar_hide(bar);
	assert(find_bar_find_next(bar, false));
	size_t start;
	text_view_get_selection(view, &start, NULL);
	assert(start == 1503);
	// 先销毁任意一个都可以。
	find_bar_show(bar, false);
	view_destroy(&view->base);
	assert(!bar->text_view && !find_bar_find_next(bar, false));
	find_bar_hide(bar);
	view_destroy(&root);
	printf("PASS: %s\n", __func__);
}
