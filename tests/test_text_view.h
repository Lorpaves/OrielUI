#pragma once
#include "Controls/TextDocument.h"
#include "Controls/TextView.h"
#include "test_tables.h"

static struct { int changes, selections, asks; bool refuses; TextView *destroys; } text_calls;

static void SDLCALL note_text_change(TextView *view) {
	text_calls.changes++;
	if (text_calls.destroys == view) view_destroy(&view->base);
}

static void SDLCALL note_text_selection(TextView *view) {
	(void)view;
	text_calls.selections++;
}

static bool SDLCALL ask_text_change(TextView *view, size_t start, size_t end, const char *text) {
	(void)view, (void)start, (void)end;
	text_calls.asks++;
	return !text_calls.refuses || SDL_strcmp(text, "\n") != 0;
}

static TextView *add_text_view(View *root, const char *text) {
	TextView *view = text_view_create(text);
	view->scroll.bar_style = SCROLL_BAR_OVERLAY; // 不受系统设置影响
	view->on_change = note_text_change;
	view->on_selection_change = note_text_selection;
	view->should_change = ask_text_change;
	view_add_subview(root, &view->base);
	view_release(&view->base);
	view_layout(root);
	view_become_first_responder(&view->base);
	SDL_zero(text_calls);
	return view;
}

static bool has_text(const TextView *view, const char *text, size_t start, size_t end) {
	size_t from, to;
	text_view_get_selection(view, &from, &to);
	if (SDL_strcmp(text_view_get_text(view), text) == 0 && text_view_get_length(view) == SDL_strlen(text) && from == start && to == end) return true;
	printf("内容为“%s”，选中 %zu–%zu，应为“%s”，%zu–%zu\n", text_view_get_text(view), from, to, text, start, end);
	return false;
}

static bool has_selected(const TextView *view, size_t start, size_t end) {
	size_t from, to;
	text_view_get_selection(view, &from, &to);
	if (from != start || to != end) printf("选中 %zu–%zu，应为 %zu–%zu\n", from, to, start, end);
	return from == start && to == end;
}

static CommandState validate_command_for(TextView *view, Command command) {
	return view->base.responder->validate_command(&view->base, command, NULL);
}

// 连续点击，最后一次不松开。
static void press_times(View *root, float x, float y, Uint8 count) {
	for (Uint8 i = 1; i <= count; i++) {
		view_handle_event(root, &(SDL_Event){.button = {.type = SDL_EVENT_MOUSE_BUTTON_DOWN, .button = SDL_BUTTON_LEFT, .clicks = i, .x = x, .y = y, .down = true}});
		if (i < count) view_handle_event(root, &(SDL_Event){.button = {.type = SDL_EVENT_MOUSE_BUTTON_UP, .button = SDL_BUTTON_LEFT, .clicks = i, .x = x, .y = y}});
	}
}

static void drag_held(View *root, float x, float y) {
	view_handle_event(root, &(SDL_Event){.motion = {.type = SDL_EVENT_MOUSE_MOTION, .state = SDL_BUTTON_LMASK, .x = x, .y = y}});
	view_layout(root);
}

#ifdef SDL_PLATFORM_APPLE
#define WORD_KEY_MOD SDL_KMOD_LALT
#define LINE_START_KEY SDLK_LEFT
#define LINE_END_KEY SDLK_RIGHT
#define LINE_EDGE_MOD SDL_KMOD_LGUI
#else
#define WORD_KEY_MOD SDL_KMOD_LCTRL
#define LINE_START_KEY SDLK_HOME
#define LINE_END_KEY SDLK_END
#define LINE_EDGE_MOD SDL_KMOD_NONE
#endif

static void check_document(TextDocument *document, const char *expected) {
	assert(document->length == SDL_strlen(expected) && SDL_strcmp(document->text, expected) == 0);
	text_document_get_height(document);
	size_t start = 0;
	double y = 0;
	for (int i = 0; i < document->count; i++) {
		const TextParagraph *paragraph = &document->paragraphs[i];
		const size_t length = strcspn(expected + start, "\n");
		assert(paragraph->start == start && paragraph->length == length && SDL_fabs(paragraph->y - y) < 0.01);
		y += (double)paragraph->height;
		start += length + 1;
	}
	assert(start == document->length + 1);
}

// 随机修改，与直接修改字符串的结果相同。全部撤销后回到开始，再重做回到最后。
static void test_text_document(void) {
	static const char *const pieces[] = {"a", "字", "\n", "one\ntwo", "\n\n", "", "tab\there", "x y z", "行\n"};
	TextDocument document;
	char expected[4096] = "start\nsecond line\n\nend", first[4096];
	Uint64 state = 7;
	assert(text_document_init(&document, font_manager_get_font(13, FONT_WEIGHT_REGULAR)));
	text_document_set_width(&document, 60);
	assert(text_document_replace(&document, 0, 0, expected, SDL_strlen(expected)));
	SDL_strlcpy(first, expected, sizeof first);
	for (int i = 0; i < 400; i++) {
		size_t start = (size_t)SDL_rand_r(&state, (Sint32)document.length + 1), end = start + (size_t)SDL_rand_r(&state, 12);
		end = SDL_min(end, document.length);
		while (start && ((Uint8)expected[start] & 0xC0) == 0x80) start--; // 不从字的中间断开
		while (end < document.length && ((Uint8)expected[end] & 0xC0) == 0x80) end++;
		const char *piece = pieces[SDL_rand_r(&state, SDL_arraysize(pieces))];
		const size_t length = SDL_strlen(piece);
		if (start == end && !length) continue;
		SDL_memmove(expected + start + length, expected + end, document.length - end + 1);
		SDL_memcpy(expected + start, piece, length);
		const TextEditKind kind = (TextEditKind)(1 + SDL_rand_r(&state, 3));
		assert(text_document_edit(&document, start, end, piece, length, length || kind != TEXT_EDIT_DELETE ? TEXT_EDIT_OTHER : kind, (TextSelection){0}));
		if (i % 7 == 0) text_document_measure_short(&document);
		if (i % 5 == 0) check_document(&document, expected);
		// 每个位置都能换算为坐标再换算回来。
		const size_t at = text_document_step(&document, (size_t)SDL_rand_r(&state, (Sint32)document.length + 1), true);
		const DocumentLine line = text_document_get_line_of(&document, at, false);
		assert(line.start <= at && at <= line.end);
		const size_t found = text_document_get_offset(&document, &line, text_document_get_x(&document, &line, at));
		assert(is_close(text_document_get_x(&document, &line, found), text_document_get_x(&document, &line, at), 0.01f));
	}
	check_document(&document, expected);
	TextSelection selection;
	while (text_document_restore(&document, false, &selection)) {}
	check_document(&document, first);
	while (text_document_restore(&document, true, &selection)) {}
	check_document(&document, expected);
	text_document_deinit(&document);
	assert(text_document_clean(NULL, "a\r\nb\rc\x01\td") == 7);
	printf("PASS: %s\n", __func__);
}

static void test_text_view_editing(void) {
	View root;
	init_box(&root, 300, 200);
	TextView *view = add_text_view(&root, "one\r\ntwo");
	assert(has_text(view, "one\ntwo", 0, 0));

	// 连续输入包括换行合并为一步，移动光标之后为新的一步。
	text_view_select(view, 7, 7);
	type_text(&root, "a");
	send_key(&root, SDLK_RETURN, 0, false);
	type_text(&root, "b");
	send_key(&root, SDLK_TAB, 0, false);
	assert(has_text(view, "one\ntwoa\nb\t", 11, 11) && text_calls.changes == 4 && text_calls.asks == 4 && text_calls.selections == 4);
	send_key(&root, SDLK_LEFT, 0, false);
	type_text(&root, "c");
	assert(has_text(view, "one\ntwoa\nbc\t", 11, 11));
	view_send_command(&root, COMMAND_UNDO);
	assert(has_text(view, "one\ntwoa\nb\t", 10, 10));
	view_send_command(&root, COMMAND_UNDO);
	assert(has_text(view, "one\ntwo", 7, 7));
	view_send_command(&root, COMMAND_REDO);
	assert(has_text(view, "one\ntwoa\nb\t", 11, 11));
	view_send_command(&root, COMMAND_UNDO);

	// 代替选中的内容，连续删除合并为一步，可以删除换行符。
	text_view_select(view, 2, 5);
	type_text(&root, "-");
	assert(has_text(view, "on-wo", 3, 3));
	view_send_command(&root, COMMAND_UNDO);
	assert(has_text(view, "one\ntwo", 2, 5));
	text_view_select(view, 5, 5);
	for (int i = 0; i < 3; i++) send_key(&root, SDLK_BACKSPACE, 0, false);
	assert(has_text(view, "onwo", 2, 2));
	send_key(&root, SDLK_DELETE, 0, false);
	view_send_command(&root, COMMAND_UNDO);
	assert(has_text(view, "one\ntwo", 5, 5));

	// 应用不同意时不改变。
	text_calls.refuses = true;
	const int changes = text_calls.changes;
	send_key(&root, SDLK_RETURN, 0, false);
	assert(has_text(view, "one\ntwo", 5, 5) && text_calls.changes == changes);
	assert(text_view_insert_text(view, "\n") && has_text(view, "one\nt\nwo", 6, 6) && text_calls.changes == changes); // 由应用插入时不询问
	view_send_command(&root, COMMAND_UNDO);
	text_calls.refuses = false;

	// 只读时可以选择，不能修改。
	text_view_set_editable(view, false);
	type_text(&root, "x");
	send_key(&root, SDLK_BACKSPACE, 0, false);
	view_send_command(&root, COMMAND_SELECT_ALL);
	assert(has_text(view, "one\ntwo", 0, 7) && validate_command_for(view, COMMAND_CUT) == COMMAND_DISABLED && validate_command_for(view, COMMAND_COPY) == COMMAND_ENABLED);
	text_view_set_editable(view, true);

	// 关闭后 Tab 用来切换。
	TextView *other = add_text_view(&root, NULL);
	view_become_first_responder(&view->base);
	view->inserts_tabs = false;
	send_key(&root, SDLK_TAB, 0, false);
	assert(other->base.is_first_responder && SDL_strcmp(text_view_get_text(view), "one\ntwo") == 0);
	send_key(&root, SDLK_TAB, SDL_KMOD_LCTRL | SDL_KMOD_LSHIFT, false);
	assert(view->base.is_first_responder);

	text_calls.destroys = other; // 回调中销毁
	view_become_first_responder(&other->base);
	type_text(&root, "z");
	assert(root.last_child == &view->base);
	view_destroy(&root);
	printf("PASS: %s\n", __func__);
}

static void test_text_view_keys(void) {
	View root;
	init_box(&root, 300, 200);
	TextView *view = add_text_view(&root, "first line here\nab\n\nlonger line here");
	const SDL_Keymod shift = SDL_KMOD_LSHIFT, word = WORD_KEY_MOD;
	text_view_select(view, 10, 10);
	// 经过短的行和空行之后，回到原来的横坐标。
	const size_t down[] = {18, 19, 30, 36};
	for (int i = 0; i < 4; i++) {
		send_key(&root, SDLK_DOWN, 0, false);
		if (i != 2) assert(view->caret == down[i]);
	}
	assert(view->caret == text_view_get_length(view));
	text_view_select(view, 10, 10);
	for (int i = 0; i < 3; i++) send_key(&root, SDLK_DOWN, 0, false);
	for (int i = 0; i < 3; i++) send_key(&root, SDLK_UP, 0, false);
	assert(view->caret == 10);
	send_key(&root, SDLK_UP, 0, false);
	assert(view->caret == 0);

	// 有选中时，从选中范围的两端开始。按住 Shift 时从光标开始。
	text_view_select(view, 2, 8);
	send_key(&root, SDLK_LEFT, 0, false);
	assert(has_selected(view, 2, 2));
	text_view_select(view, 2, 8);
	send_key(&root, SDLK_RIGHT, 0, false);
	assert(has_selected(view, 8, 8));
	text_view_select(view, 2, 8);
	send_key(&root, SDLK_RIGHT, shift, false);
	assert(has_selected(view, 2, 9) && view->anchor == 2);
	text_view_select(view, 17, 17);
	send_key(&root, SDLK_LEFT, word, false);
	assert(view->caret == 16);
	send_key(&root, SDLK_LEFT, word, false);
	assert(view->caret == 11); // 越过换行符
	text_view_select(view, 15, 15);
	send_key(&root, SDLK_RIGHT, word | shift, false);
	assert(has_selected(view, 15, 18));
	send_key(&root, SDLK_BACKSPACE, 0, false);
	assert(SDL_strcmp(text_view_get_text(view), "first line here\n\nlonger line here") == 0);

	// 自动换行的位置：在上一行的末尾和下一行的开头时，光标显示在不同的地方。
	text_view_set_text(view, "aaaa bbbb cccc dddd eeee ffff gggg");
	view_set_sizing_rules(&view->base, SIZING_RULE_FIXED, SIZING_RULE_FIXED);
	view_set_size(&view->base, 90, 200);
	view_layout(&root);
	const DocumentLine line = text_document_get_line_of(view->document, 0, false), next = text_document_get_line_of(view->document, line.end, false);
	assert(line.wraps && next.start == line.end && next.y > line.y);
	text_view_select(view, 1, 1);
	send_key(&root, LINE_END_KEY, LINE_EDGE_MOD, false);
	assert(view->caret == line.end && view->upstream && text_document_get_line_of(view->document, view->caret, view->upstream).y == line.y);
	send_key(&root, LINE_START_KEY, LINE_EDGE_MOD, false);
	assert(view->caret == 0);
	send_key(&root, LINE_END_KEY, LINE_EDGE_MOD, false);
	send_key(&root, SDLK_RIGHT, 0, false);
	assert(view->caret == line.end + 1 && !view->upstream);
	view_destroy(&root);
	printf("PASS: %s\n", __func__);
}

static void test_text_view_pointer(void) {
	View root;
	init_box(&root, 300, 200);
	TextView *view = add_text_view(&root, "alpha beta\n\ngamma delta");
	const float height = text_document_get_line_height(view->document);
	const DocumentLine first = text_document_get_line_of(view->document, 0, false), last = text_document_get_line_of(view->document, 12, false);
	const float x = view->content.x + text_document_get_x(view->document, &first, 7) + 1, y = view->content.y + height / 2;
	click_toggle(&root, x, y);
	assert(has_selected(view, 7, 7) && view->base.is_first_responder);
	click_toggle(&root, x, 190);
	assert(has_selected(view, 23, 23)); // 最后一行下面
	click_toggle(&root, 290, y);
	assert(has_selected(view, 10, 10));
	// 双击为一个词，三击为一段，拖动时按词或按段扩大。
	press_times(&root, x, y, 2);
	assert(has_selected(view, 6, 10));
	drag_held(&root, view->content.x + text_document_get_x(view->document, &last, 14), view->content.y + last.y + height / 2);
	assert(has_selected(view, 6, 17));
	drag_held(&root, view->content.x + 2, y);
	assert(has_selected(view, 0, 10));
	send_mouse(&root, SDL_EVENT_MOUSE_BUTTON_UP, view->content.x + 2, y);
	press_times(&root, x, y, 3);
	assert(has_selected(view, 0, 11));
	send_mouse(&root, SDL_EVENT_MOUSE_BUTTON_UP, x, y);
	// 普通拖动
	send_mouse(&root, SDL_EVENT_MOUSE_BUTTON_DOWN, view->content.x, y);
	drag_held(&root, x, view->content.y + last.y + height / 2);
	assert(view->anchor == 0 && view->caret > 12);
	send_mouse(&root, SDL_EVENT_MOUSE_BUTTON_UP, x, view->content.y + last.y + height / 2);
	view_destroy(&root);
	printf("PASS: %s\n", __func__);
}

// 组字中的内容显示在原来选中的地方，确定之后只需要撤销一次。
static void test_text_view_composition(void) {
	View root;
	init_box(&root, 300, 200);
	TextView *view = add_text_view(&root, "one\ntwo");
	text_view_select(view, 2, 5);
	view->base.responder->set_marked_text(&view->base, "ni", 2, 0);
	assert(has_text(view, "onniwo", 4, 4) && view->mark_start == 2 && view->mark_length == 2 && text_calls.changes == 0);
	view->base.responder->set_marked_text(&view->base, "你 hao", 2, 3);
	assert(has_text(view, "on你 haowo", 9, 9) && view->clause_start == 6 && view->clause_length == 3);
	send_key(&root, SDLK_BACKSPACE, 0, false); // 组字时由输入法处理
	assert(has_text(view, "on你 haowo", 9, 9));
	type_text(&root, "你好");
	assert(has_text(view, "on你好wo", 8, 8) && !view->mark_length && text_calls.changes == 1);
	view_send_command(&root, COMMAND_UNDO);
	assert(has_text(view, "one\ntwo", 2, 5));
	// 取消
	text_view_select(view, 3, 3);
	view->base.responder->set_marked_text(&view->base, "x", 1, 0);
	view->base.responder->set_marked_text(&view->base, "", 0, 0);
	assert(has_text(view, "one\ntwo", 3, 3) && !view->mark_length);
	// 组字时点到别处，保留已经输入的。
	view->base.responder->set_marked_text(&view->base, "ab", 2, 0);
	text_view_select(view, 0, 0);
	assert(has_text(view, "oneab\ntwo", 0, 0) && !view->mark_length);
	view_destroy(&root);
	printf("PASS: %s\n", __func__);
}

static void test_text_view_scrolling(void) {
	Renderer *r = create_offscreen();
	if (!r) {
		printf("SKIP: %s，没有可用的显卡\n", __func__);
		return;
	}
	View root;
	init_box(&root, 300, 200);
	TextView *view = add_text_view(&root, NULL);
	TextDocument *document = view->document;
	const float height = text_document_get_line_height(document);
	// 光标总是显示出来，点到边缘之外时不滚动。
	for (int i = 0; i < 40; i++) send_key(&root, SDLK_RETURN, 0, false);
	bool ok = refresh_table(&root, r);
	assert(ok && document->count == 41 && is_close(text_document_get_height(document), 41 * height, 0.01f));
	assert(is_close(scroll_view_get_offset(&view->scroll).y, 41 * height - 200, 0.5f));
	text_view_select(view, 0, 0);
	ok = refresh_table(&root, r);
	assert(ok && scroll_view_get_offset(&view->scroll).y > 100);
	text_view_scroll_to_selection(view);
	ok = refresh_table(&root, r);
	assert(ok && scroll_view_get_offset(&view->scroll).y == 0);

	// 很长的文字只排版看得见的部分，逐渐得到准确的高度。修改一行很快。
	const int lines = 50000;
	char *text = SDL_malloc((size_t)lines * 40), *end = text;
	for (int i = 0; i < lines; i++) end += SDL_snprintf(end, 40, i % 5 ? "line %d\n" : "line %d with more words\n", i);
	Uint64 began = SDL_GetTicksNS();
	assert(text_view_set_text(view, text));
	ok = refresh_table(&root, r);
	int measured = 0;
	for (int i = 0; i < document->count; i++) measured += document->paragraphs[i].measured;
	assert(ok && document->count == lines + 1 && measured < 100);
	scroll_view_scroll_to(&view->scroll, 0, 400000);
	ok = refresh_table(&root, r);
	const int top = text_document_find_paragraph_at(document, (double)scroll_view_get_offset(&view->scroll).y);
	assert(ok && top > 10000 && document->paragraphs[top].measured);
	// 向上滚动到还没有排版过的地方时，已经看得见的不动。
	const float before = (float)document->paragraphs[top + 2].y - scroll_view_get_offset(&view->scroll).y;
	scroll_view_scroll_to(&view->scroll, 0, scroll_view_get_offset(&view->scroll).y - 60);
	ok = refresh_table(&root, r);
	text_document_get_height(document);
	assert(ok && is_close((float)document->paragraphs[top + 2].y - scroll_view_get_offset(&view->scroll).y, before + 60, 1));
	// 按住并拖到边缘之外时，一直滚动并扩大选中的范围，离得越远越快。
	Uint64 now = SDL_NS_PER_SECOND * 10, next = 0;
	const float from = scroll_view_get_offset(&view->scroll).y;
	press_times(&root, 50, 100, 1);
	drag_held(&root, 50, 240);
	for (int i = 0; i < 10; i++) view_update(&root, now += SDL_MS_TO_NS(10), &next);
	const float moved = scroll_view_get_offset(&view->scroll).y - from;
	assert(moved > 60 && moved < 90 && view->caret > view->anchor && text_document_get_line_of(document, view->caret, view->upstream).y > from + 200);
	drag_held(&root, 50, -300);
	for (int i = 0; i < 10; i++) view_update(&root, now += SDL_MS_TO_NS(10), &next);
	assert(scroll_view_get_offset(&view->scroll).y < from - 400 && view->caret < view->anchor);
	view_handle_event(&root, &(SDL_Event){.button = {.type = SDL_EVENT_MOUSE_BUTTON_UP, .button = SDL_BUTTON_LEFT, .x = 50, .y = -300}});
#ifdef SDL_PLATFORM_APPLE
	// 这些键只滚动，不移动光标。
	const size_t caret = view->caret;
	send_key(&root, SDLK_END, 0, false);
	for (int i = 0; i < 120; i++) view_update(&root, now += SDL_MS_TO_NS(16), &next);
	assert(view->caret == caret && is_close(scroll_view_get_offset(&view->scroll).y, (float)view->scroll.y.content - 200, 1));
	send_key(&root, SDLK_PAGEUP, 0, false);
	for (int i = 0; i < 120; i++) view_update(&root, now += SDL_MS_TO_NS(16), &next);
	assert(view->caret == caret && is_close(scroll_view_get_offset(&view->scroll).y, (float)view->scroll.y.content - 200 - 190, 1));
#endif
	text_view_select(view, document->length, document->length);
	type_text(&root, "end");
	ok = refresh_table(&root, r);
	const DocumentLine last = text_document_get_line_of(document, document->length, false);
	assert(ok && is_close(last.y + last.height - scroll_view_get_offset(&view->scroll).y, 200, 1));
	const Uint64 elapsed = SDL_NS_TO_MS(SDL_GetTicksNS() - began);
	if (elapsed > 2000) printf("五万行用了 %d 毫秒\n", (int)elapsed);
	SDL_free(text);
	view_destroy(&view->base);

	// 高度跟随内容，到最大高度之后开始滚动。
	view = add_text_view(&root, "a");
	view->base.sizing_rule_vertical = SIZING_RULE_FIT;
	view->base.max_height = height * 3;
	view_layout(&root);
	assert(view->base.height == height);
	send_key(&root, SDLK_RETURN, 0, false);
	view_layout(&root);
	assert(view->base.height == height * 2);
	for (int i = 0; i < 3; i++) send_key(&root, SDLK_RETURN, 0, false);
	ok = refresh_table(&root, r);
	assert(ok && view->base.height == height * 3 && is_close(scroll_view_get_offset(&view->scroll).y, height * 2, 0.5f));

	// 始终显示的滚动条占用一列，文字重新换行。
	view->base.sizing_rule_vertical = SIZING_RULE_GROW;
	view->base.max_height = 0;
	view->scroll.bar_style = SCROLL_BAR_LEGACY;
	text_view_set_text(view, "aaaa bbbb cccc dddd eeee ffff gggg hhhh iiii jjjj kkkk llll\n\n\n\n\n\n\n\n\n\n\n\n\n\n\n\n\n\n");
	ok = refresh_table(&root, r);
	assert(ok && document != NULL && view->document->width < 290 - 10 && view->document->width == view->content.width);
	view_destroy(&root);
	destroy_offscreen(r);
	printf("PASS: %s\n", __func__);
}
