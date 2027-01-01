#pragma once
#include "Controls/TextSubstitution.h"
#include "test_text_rtl.h"

// 各项写成 起点+长度=内容。
static const char *describe_checks(const char *text, Uint32 types) {
	static char out[512];
	SystemTextCheck *checks;
	const int count = text_substitution_find_plain(text, SDL_strlen(text), 0, SDL_strlen(text), types, &checks);
	*out = 0;
	for (int i = 0; i < count; i++) SDL_snprintf(out + SDL_strlen(out), sizeof out - SDL_strlen(out), "%s%zu+%zu=%s", i ? " " : "", checks[i].start, checks[i].length, checks[i].text);
	text_substitution_free(checks, count);
	return out;
}

static void type_slowly(View *root, const char *text) {
	for (const char *p = text; *p;) {
		const char *start = p;
		char one[8] = "";
		SDL_StepUTF8(&p, NULL);
		SDL_memcpy(one, start, (size_t)(p - start));
		type_text(root, one);
		advance(root, 10);
	}
}

static bool text_is(const TextView *view, const char *expected) {
	const bool same = SDL_strcmp(text_view_get_text(view), expected) == 0;
	if (!same) fprintf(stderr, "  得到 %s\n", text_view_get_text(view));
	return same;
}

static void test_substitutions(void) {
	// macOS 以外使用的规则，结果与系统相同。
	assert(SDL_strcmp(describe_checks("\"Hi\" it's ('ok')", SYSTEM_TEXT_CHECK_QUOTES), "0+1=“ 3+1=” 7+1=’ 11+1=‘ 14+1=’") == 0);
	assert(SDL_strcmp(describe_checks("a--b - c---d ----", SYSTEM_TEXT_CHECK_DASHES), "1+2=— 8+3=—") == 0);
	assert(SDL_strcmp(describe_checks("see www.a.com, https://b.org/x--y'z. www. http://", SYSTEM_TEXT_CHECK_LINKS | SYSTEM_TEXT_CHECK_DASHES | SYSTEM_TEXT_CHECK_QUOTES), "4+9=http://www.a.com 15+20=https://b.org/x--y'z") == 0);

	View root;
	init_box(&root, 400, 200);
	TextView *view = add_text_view(&root, "");
	view_become_first_responder(&view->base);
	type_slowly(&root, "\"a\" ");
	assert(text_is(view, "\"a\" ")); // 默认关闭
	text_view_set_text(view, "");
	text_view_set_substitutions(view, TEXT_SUBSTITUTE_QUOTES | TEXT_SUBSTITUTE_DASHES | TEXT_SUBSTITUTE_LINKS);
	type_slowly(&root, "say \"hello\"");
	assert(text_is(view, "say “hello\"") || text_is(view, "say \"hello\"")); // 这个词还没有结束
	text_calls.changes = 0;
	type_slowly(&root, " ");
	assert(text_is(view, "say “hello” ") && has_selected(view, 16, 16) && text_calls.changes >= 1);
	// 撤销之后不会再换，接着输入也不会。
	view_send_command(&root, COMMAND_UNDO);
	view_send_command(&root, COMMAND_UNDO);
	assert(text_is(view, "say \"hello\" "));
	type_slowly(&root, "it's ");
	assert(text_is(view, "say \"hello\" it’s "));
	// 停下来之后也会替换。
	text_view_set_text(view, "");
	type_slowly(&root, "x--y");
	assert(text_is(view, "x--y"));
	advance(&root, 200);
	assert(text_is(view, "x--y"));
	advance(&root, 150);
	advance(&root, 10);
	assert(text_is(view, "x—y") && has_selected(view, 5, 5));
	// 光标离开之后不再替换，粘贴的内容也不替换。
	text_view_set_text(view, "");
	type_slowly(&root, "a--b");
	send_key(&root, SDLK_LEFT, 0, false);
	advance(&root, 400);
	advance(&root, 10);
	assert(text_is(view, "a--b"));
	// 链接只增加样式，可以撤销。
	text_view_set_text(view, "");
	type_slowly(&root, "go www.a.com ");
	const TextStyle style = text_content_storage_get_style(view->storage, 5, NULL);
	assert(text_is(view, "go www.a.com ") && style.attributes & TEXT_LINK && SDL_strcmp(style.link, "http://www.a.com") == 0);
	assert(!(text_content_storage_get_style(view->storage, 12, NULL).attributes & TEXT_LINK));
	// 应用可以拒绝。
	text_view_set_text(view, "");
	type_slowly(&root, "b--c");
	view->should_change = refuse_change;
	advance(&root, 400);
	advance(&root, 10);
	view->should_change = NULL;
	assert(text_is(view, "b--c"));

	// 右键菜单中的开关和样式。
	view->allows_editing_attributes = true;
	text_view_set_text(view, "one two");
	text_view_select(view, 0, 3);
	SystemTextMenu menu;
	const TextMenuSource *source = open_text_menu(&view->base, get_character_point(view, 1), &menu);
	assert(menu.rich && menu.checked == (1u << SYSTEM_TEXT_ACTION_TOGGLE_QUOTES | 1u << SYSTEM_TEXT_ACTION_TOGGLE_DASHES | 1u << SYSTEM_TEXT_ACTION_TOGGLE_LINKS));
	free_menu_text(&menu);
	source->perform(&view->base, SYSTEM_TEXT_ACTION_TOGGLE_QUOTES, &(SystemTextChanges){0});
	source->perform(&view->base, SYSTEM_TEXT_ACTION_BOLD, &(SystemTextChanges){0});
	source->perform(&view->base, SYSTEM_TEXT_ACTION_HIGHLIGHT_MINT, &(SystemTextChanges){0});
	assert(!(view->substitutions & TEXT_SUBSTITUTE_QUOTES) && is_bold(view, 1) && !is_bold(view, 5));
	TextStyle marked = text_content_storage_get_style(view->storage, 1, NULL);
	assert(marked.background.a == 38 && marked.background.g == marked.color.g && marked.attributes & TEXT_COLOR);
	source->perform(&view->base, SYSTEM_TEXT_ACTION_HIGHLIGHT_MINT, &(SystemTextChanges){0});
	marked = text_content_storage_get_style(view->storage, 1, NULL);
	assert(!(marked.attributes & (TEXT_COLOR | TEXT_BACKGROUND)) && is_bold(view, 1));
	source->describe(&view->base, &menu);
	assert(menu.checked & 1u << SYSTEM_TEXT_ACTION_BOLD && !(menu.checked & 1u << SYSTEM_TEXT_ACTION_TOGGLE_QUOTES));
	free_menu_text(&menu);
	// 语法和拼写一起检查。
	static const TextSpellingProvider stub = {check_stub, guess_stub, ignore_stub, learn_stub};
	SDL_zero(spelling_calls);
	text_spelling_set_provider(&stub);
	source->perform(&view->base, SYSTEM_TEXT_ACTION_TOGGLE_GRAMMAR, &(SystemTextChanges){0});
	assert(view->checks_grammar && view->checks_spelling);
	text_view_set_text(view, "we are max. ok");
	text_view_select(view, 14, 14);
	advance(&root, 10);
	advance(&root, 400);
	advance(&root, 10);
	int count;
	const StringRange *grammar = text_spelling_get_grammar(view->spelling, &count);
	assert(count == 1 && grammar[0].start == 3 && grammar[0].length == 3 && spelling_is(view, "max@7"));
	text_view_set_checks_grammar(view, false);
	text_spelling_get_grammar(view->spelling, &count);
	assert(count == 0);
	text_spelling_set_provider(NULL);
	view_destroy(&root);
	printf("PASS: %s\n", __func__);
}
