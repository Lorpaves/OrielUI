#pragma once
#include "Controls/TextSpelling.h"
#include "test_find_bar.h"

// 代替系统的词典：含有 x 的词都是拼错的。
static struct { int requests; char ignored[32], learned[32]; size_t checked; } spelling_calls;

static bool check_stub(const char *text, size_t length, const char *language, int document, bool grammar, SystemSpellingHandler done, void *context) {
	(void)language, (void)document;
	SystemSpellingRange ranges[32];
	int count = 0;
	spelling_calls.requests++;
	spelling_calls.checked += length;
	for (size_t at = 0; at < length;) {
		size_t end = at;
		while (end < length && SDL_isalpha(text[end])) end++;
		char word[32] = "";
		SDL_strlcpy(word, text + at, SDL_min(end - at + 1, sizeof word));
		if (SDL_strchr(word, 'x') && SDL_strcmp(word, spelling_calls.ignored) != 0 && SDL_strcmp(word, spelling_calls.learned) != 0 && count < 32) ranges[count++] = (SystemSpellingRange){at, end - at, false};
		if (grammar && SDL_strcmp(word, "are") == 0 && count < 32) ranges[count++] = (SystemSpellingRange){at, end - at, true}; // 代替语法问题
		at = SDL_max(end, at + 1);
	}
	done(context, ranges, count);
	return true;
}

static char **guess_stub(const char *word, const char *language, int document, int *count) {
	(void)language, (void)document;
	char **words = SDL_malloc(2 * sizeof *words);
	words[0] = SDL_strdup("good");
	words[1] = SDL_strdup(word);
	*count = 2;
	return words;
}

static void ignore_stub(const char *word, int document) {
	(void)document;
	SDL_strlcpy(spelling_calls.ignored, word, sizeof spelling_calls.ignored);
}

static void learn_stub(const char *word) {
	SDL_strlcpy(spelling_calls.learned, word, sizeof spelling_calls.learned);
}

static bool spelling_is(const TextView *view, const char *expected) {
	char found[256] = "";
	int count;
	const StringRange *words = text_spelling_get_words(view->spelling, &count);
	for (int i = 0; i < count; i++) {
		char part[40];
		SDL_snprintf(part, sizeof part, "%s%.*s@%zu", i ? " " : "", (int)words[i].length, text_view_get_text(view) + words[i].start, words[i].start);
		SDL_strlcat(found, part, sizeof found);
	}
	const bool same = SDL_strcmp(found, expected) == 0;
	if (!same) fprintf(stderr, "  拼错的词：%s，应为 %s\n", found, expected);
	return same;
}

static MenuItem *find_menu_item(Menu *menu, int index) {
	MenuItem *item = menu->first_item;
	while (index-- > 0) item = item->next;
	return item;
}

static void test_spelling(void) {
	static const TextSpellingProvider stub = {check_stub, guess_stub, ignore_stub, learn_stub};
	text_spelling_set_provider(&stub);
	SDL_zero(spelling_calls);
	View root;
	init_box(&root, 300, 100);
	TextView *view = add_text_view(&root, "fix the box\nall good\nmax");
	text_view_set_checks_spelling(view, true);
	view_layout(&root);
	view->base.view_class->prepare_draw(&view->base);
	// 停下 0.3 秒之后才检查，几段一起。
	advance(&root, 200);
	assert(spelling_calls.requests == 0);
	advance(&root, 200);
	advance(&root, 10);
	assert(spelling_calls.requests == 1 && spelling_is(view, "fix@0 box@8 max@21"));
	advance(&root, 2000);
	assert(spelling_calls.requests == 1);
	// 修改之后后面的跟着移动，只重新检查这一段。正在输入的词离开之后才标出来。
	view_become_first_responder(&view->base);
	text_view_select(view, 11, 11);
	type_text(&root, " xa");
	assert(spelling_is(view, "fix@0 box@8 max@24") || spelling_is(view, "fix@0 max@24"));
	spelling_calls.checked = 0;
	advance(&root, 400);
	advance(&root, 10);
	assert(spelling_calls.checked == 15 && spelling_is(view, "fix@0 box@8 max@24"));
	send_key(&root, SDLK_LEFT, 0, false);
	send_key(&root, SDLK_LEFT, 0, false);
	send_key(&root, SDLK_LEFT, 0, false);
	advance(&root, 400);
	advance(&root, 10);
	assert(spelling_is(view, "fix@0 box@8 xa@12 max@24"));
	// 连续修改时最多隔 1 秒。
	text_view_select(view, 20, 20);
	const int before = spelling_calls.requests;
	for (int i = 0; i < 6; i++) {
		type_text(&root, "a");
		advance(&root, 200);
	}
	assert(spelling_calls.requests == before + 1);
	view_send_command(&root, COMMAND_UNDO);
	advance(&root, 400);
	advance(&root, 10);
	assert(spelling_is(view, "fix@0 box@8 xa@12 max@24"));
	// 右键菜单：两个建议、忽略和学习，再接上平时的菜单。
	const SDL_FPoint point = get_character_point(view, 9);
	Menu *(SDLCALL *get_menu)(View *view, SDL_FPoint location) = view->base.responder->menu_for_location;
	Menu *menu = get_menu(&view->base, point);
	assert(SDL_strcmp(menu_item_get_title(find_menu_item(menu, 0)), "good") == 0 && find_menu_item(menu, 2)->is_separator && find_menu_item(menu, 5)->is_separator && find_menu_item(menu, 6)->command == COMMAND_SEARCH_WEB && has_selected(view, 8, 11));
	text_calls.changes = 0;
	menu_perform_action(find_menu_item(menu, 0), &view->base);
	assert(SDL_strncmp(text_view_get_text(view), "fix the good xa", 15) == 0 && text_calls.changes == 1 && spelling_is(view, "fix@0 xa@13 max@25"));
	view_send_command(&root, COMMAND_UNDO);
	assert(SDL_strncmp(text_view_get_text(view), "fix the box xa", 14) == 0);
	advance(&root, 400);
	advance(&root, 10);
	// 忽略只影响这一个，学习之后所有输入框重新检查。
	menu = get_menu(&view->base, get_character_point(view, 1));
	menu_perform_action(find_menu_item(menu, 3), &view->base);
	advance(&root, 400);
	advance(&root, 10);
	assert(SDL_strcmp(spelling_calls.ignored, "fix") == 0 && spelling_is(view, "box@8 xa@12 max@24"));
	menu = get_menu(&view->base, point);
	menu_perform_action(find_menu_item(menu, 4), &view->base);
	advance(&root, 400);
	advance(&root, 10);
	assert(SDL_strcmp(spelling_calls.learned, "box") == 0 && spelling_is(view, "xa@12 max@24"));
	assert(get_menu(&view->base, get_character_point(view, 5))->first_item->command == COMMAND_SEARCH_WEB);
	// 很长时只检查看得见的。
	char *many = SDL_calloc(1, 40001);
	for (int i = 0; i < 5000; i++) SDL_memcpy(many + i * 8, "xy a bb\n", 8);
	text_view_set_text(view, many);
	SDL_free(many);
	view_layout(&root);
	view->base.view_class->prepare_draw(&view->base);
	spelling_calls.checked = 0;
	advance(&root, 400);
	advance(&root, 10);
	assert(spelling_calls.checked > 0 && spelling_calls.checked < 1000);
	text_view_set_checks_spelling(view, false);
	assert(!view->spelling);
	text_view_set_checks_spelling(view, true);
	view_destroy(&root);
	text_spelling_set_provider(NULL);
	printf("PASS: %s\n", __func__);
}

// 随机修改，拼错的词和重新检查的结果相同。
static void test_spelling_random(void) {
	static const TextSpellingProvider stub = {check_stub, guess_stub, ignore_stub, learn_stub};
	text_spelling_set_provider(&stub);
	SDL_zero(spelling_calls);
	View root;
	init_box(&root, 300, 2000);
	TextView *view = add_text_view(&root, "xa b xc\nd xe f\n\ng");
	text_view_set_checks_spelling(view, true);
	SDL_srand(3);
	for (int i = 0; i < 400; i++) {
		static const char *const pieces[] = {"x", "a", " ", "\n", "xb c", "q\nx", "", ""};
		const size_t length = text_view_get_length(view), start = (size_t)SDL_rand((Sint32)length + 1);
		text_view_select(view, start, SDL_min(start + (size_t)SDL_rand(6), length));
		text_view_insert_text(view, pieces[SDL_rand((int)SDL_arraysize(pieces))]);
		if (SDL_rand(3) == 0) advance(&root, SDL_rand(500));
		if (i % 5) continue;
		text_view_select(view, 0, 0);
		view_layout(&root);
		view->base.view_class->prepare_draw(&view->base);
		for (int k = 0; k < 3; k++) advance(&root, 1100);
		char expected[4096] = "", found[4096] = "", part[32];
		const char *text = text_view_get_text(view);
		for (size_t at = 0; text[at];) {
			size_t end = at;
			bool wrong = false;
			for (; SDL_isalpha(text[end]); end++) wrong |= text[end] == 'x';
			if (wrong) SDL_snprintf(part, sizeof part, "%zu+%zu ", at, end - at), SDL_strlcat(expected, part, sizeof expected);
			at = SDL_max(end, at + 1);
		}
		int count;
		const StringRange *words = text_spelling_get_words(view->spelling, &count);
		for (int k = 0; k < count; k++) SDL_snprintf(part, sizeof part, "%zu+%zu ", words[k].start, words[k].length), SDL_strlcat(found, part, sizeof found);
		if (SDL_strcmp(found, expected) != 0) fprintf(stderr, "第 %d 次：%s\n应为：%s\n", i, found, expected);
		assert(SDL_strcmp(found, expected) == 0);
	}
	view_destroy(&root);
	text_spelling_set_provider(NULL);
	printf("PASS: %s\n", __func__);
}
