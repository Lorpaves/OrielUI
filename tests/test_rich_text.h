#pragma once
#include "test_text_view.h"

#ifdef SDL_PLATFORM_APPLE
#define LINE_COMMAND_MOD SDL_KMOD_LGUI
#define WORD_KEY_MOD SDL_KMOD_LALT
#else
#define LINE_COMMAND_MOD SDL_KMOD_LCTRL
#define WORD_KEY_MOD SDL_KMOD_LCTRL
#endif

// 随机修改富文本，与逐字节保存的样式对比。相邻的样式相同时总是合并。
static void test_attributed_editing(void) {
	enum { LIMIT = 2048 };
	static char expected[LIMIT], letters[LIMIT];
	static Uint8 sizes[LIMIT], spacings[LIMIT];
	AttributedText *text = attributed_text_create("ab\ncd");
	size_t length = SDL_strlcpy(expected, "ab\ncd", LIMIT);
	SDL_memset(sizes, 0, sizeof sizes);
	SDL_memset(spacings, 0, sizeof spacings);
	Uint64 state = 11;
	for (int step = 0; step < 1500; step++) {
		size_t start = (size_t)SDL_rand_r(&state, (Sint32)length + 1), count = (size_t)SDL_rand_r(&state, 9);
		count = SDL_min(count, length - start);
		const StringRange range = {start, count};
		const int kind = (int)SDL_rand_r(&state, 5);
		if (kind == 0 || length > LIMIT - 64) { // 替换为一种样式的文字
			const size_t added = (size_t)SDL_rand_r(&state, 12) * (length <= LIMIT - 64);
			const Uint8 size = (Uint8)SDL_rand_r(&state, 3);
			const bool first = !start || expected[start - 1] == '\n';
			const Uint8 spacing = length ? spacings[first ? SDL_min(start, length - 1) : start - 1] : 0;
			for (size_t i = 0; i < added; i++) letters[i] = SDL_rand_r(&state, 6) ? (char)('a' + SDL_rand_r(&state, 26)) : '\n';
			assert(attributed_text_replace_string(text, range, letters, added, (TextStyle){size ? TEXT_SIZE : 0, .size = size}));
			SDL_memmove(expected + start + added, expected + start + count, length - start - count + 1);
			SDL_memmove(sizes + start + added, sizes + start + count, length - start - count);
			SDL_memmove(spacings + start + added, spacings + start + count, length - start - count);
			SDL_memcpy(expected + start, letters, added);
			SDL_memset(sizes + start, size, added);
			SDL_memset(spacings + start, spacing, added);
			length = length - count + added;
		} else if (kind == 1) {
			const Uint8 size = (Uint8)(1 + SDL_rand_r(&state, 2));
			assert(attributed_text_add(text, range, (TextStyle){TEXT_SIZE, .size = size}));
			SDL_memset(sizes + start, size, count);
		} else if (kind == 2) {
			assert(attributed_text_remove_attributes(text, range, TEXT_SIZE));
			SDL_memset(sizes + start, 0, count);
		} else if (kind == 3) {
			const Uint8 spacing = (Uint8)SDL_rand_r(&state, 3);
			assert(attributed_text_set_paragraph(text, range, (ParagraphStyle){.spacing = spacing}));
			size_t from = start, to = start + count;
			while (from && expected[from - 1] != '\n') from--;
			while (to < length && (!to || expected[to - 1] != '\n')) to++;
			if (to > from) SDL_memset(spacings + from, spacing, to - from);
		} else { // 复制一段放到别处
			if (length > LIMIT - 64) continue;
			AttributedText *copy = attributed_text_copy(text, range);
			const size_t at = (size_t)SDL_rand_r(&state, (Sint32)length + 1);
			Uint8 copied[2][16];
			SDL_memcpy(letters, expected + start, count);
			SDL_memcpy(copied[0], sizes + start, count);
			SDL_memcpy(copied[1], spacings + start, count);
			assert(copy && attributed_text_replace(text, (StringRange){at, 0}, copy));
			attributed_text_destroy(copy);
			SDL_memmove(expected + at + count, expected + at, length - at + 1);
			SDL_memmove(sizes + at + count, sizes + at, length - at);
			SDL_memmove(spacings + at + count, spacings + at, length - at);
			SDL_memcpy(expected + at, letters, count);
			SDL_memcpy(sizes + at, copied[0], count);
			SDL_memcpy(spacings + at, copied[1], count);
			length += count;
		}
		assert(attributed_text_get_length(text) == length && SDL_strcmp(attributed_text_get_string(text), expected) == 0);
		int runs;
		const TextStyleRun *run = attributed_text_get_runs(text, &runs);
		for (int i = 0; i < runs; i++) {
			const size_t end = i + 1 < runs ? run[i + 1].start : length;
			assert(run[i].start < end && (i || !run[i].start));
			for (size_t k = run[i].start; k < end; k++) {
				const Uint8 size = run[i].style.attributes & TEXT_SIZE ? (Uint8)run[i].style.size : 0;
				assert(size == sizes[k] && (Uint8)run[i].paragraph.spacing == spacings[k]);
			}
			if (i) assert(!text_style_equals(&run[i].style, &run[i - 1].style) || !paragraph_style_equals(&run[i].paragraph, &run[i - 1].paragraph));
		}
	}
	StringRange effective;
	attributed_text_get_style(text, 0, &effective);
	assert(effective.start == 0 && effective.length > 0);
	attributed_text_destroy(text);
	printf("PASS: %s\n", __func__);
}

// 使用虚拟的视频驱动，拷贝只在测试内部有效，不会改变系统剪贴板。返回是否可以使用。
static bool begin_clipboard(void) {
	SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "dummy");
	return SDL_InitSubSystem(SDL_INIT_VIDEO) && SDL_strcmp(SDL_GetCurrentVideoDriver(), "dummy") == 0;
}

static void end_clipboard(void) {
	SDL_QuitSubSystem(SDL_INIT_VIDEO);
	SDL_ResetHint(SDL_HINT_VIDEO_DRIVER);
}

static struct { int links, edits; char link[64]; StringRange edited; } rich_calls;

static void SDLCALL note_link(TextView *view, const char *link) {
	(void)view;
	rich_calls.links++;
	SDL_strlcpy(rich_calls.link, link, sizeof rich_calls.link);
}

static void SDLCALL note_storage_edit(TextContentStorage *storage, StringRange old, StringRange new) {
	(void)storage, (void)old;
	rich_calls.edits++;
	rich_calls.edited = new;
}

static bool SDLCALL hides_marked(TextContentStorage *storage, StringRange range) {
	return text_content_storage_get_string(storage)[range.start] != '#';
}

static bool is_bold(const TextView *view, size_t offset) {
	const TextStyle style = attributed_text_get_style(text_view_get_attributed_text(view), offset, NULL);
	return style.attributes & TEXT_WEIGHT && style.weight == FONT_WEIGHT_BOLD;
}

static void test_text_view_styles(void) {
	const TextStyle bold = {TEXT_WEIGHT, .weight = FONT_WEIGHT_BOLD};
	View root;
	init_box(&root, 300, 200);
	TextView *view = add_text_view(&root, "plain text");
	// 没有允许时，用户不能修改样式，应用可以。
	assert(validate_command_for(view, COMMAND_BOLD) == COMMAND_DISABLED);
	view->allows_editing_attributes = true;
	text_view_select(view, 0, 5);
	send_key(&root, SDLK_B, LINE_COMMAND_MOD, false);
	assert(is_bold(view, 0) && is_bold(view, 4) && !is_bold(view, 5) && text_view_has_style(view, bold) && text_calls.changes == 1 && has_selected(view, 0, 5));
	text_view_select(view, 3, 8);
	assert(!text_view_has_style(view, bold)); // 只有一部分
	send_key(&root, SDLK_B, LINE_COMMAND_MOD, false);
	assert(is_bold(view, 7) && !is_bold(view, 8));
	send_key(&root, SDLK_B, LINE_COMMAND_MOD, false); // 全部都是时去掉
	assert(is_bold(view, 2) && !is_bold(view, 3));
	for (int i = 0; i < 3; i++) view_send_command(&root, COMMAND_UNDO);
	assert(!is_bold(view, 0));
	view_send_command(&root, COMMAND_REDO);

	// 接着输入的内容使用光标前面的样式，没有选中时修改样式用于接着输入的内容。
	text_view_select(view, 5, 5);
	type_text(&root, "er");
	assert(is_bold(view, 6) && !is_bold(view, 7));
	text_view_select(view, text_view_get_length(view), text_view_get_length(view));
	text_view_add_style(view, bold);
	type_text(&root, "a");
	type_text(&root, "b");
	assert(is_bold(view, 12) && is_bold(view, 13) && !is_bold(view, 11));
	send_key(&root, SDLK_LEFT, 0, false);
	send_key(&root, SDLK_RIGHT, 0, false);
	assert(text_view_has_style(view, bold));
	// 拷贝之后粘贴，样式也在。
	const bool copies = begin_clipboard();
	text_view_select(view, 0, 7);
	view_send_command(&root, COMMAND_COPY);
	text_view_select(view, 11, 11);
	view_send_command(&root, COMMAND_PASTE);
	assert(!copies || (SDL_strcmp(text_view_get_text(view), "plainer tex" "plainer" "tab") == 0 && is_bold(view, 11) && is_bold(view, 17) && !is_bold(view, 18)));
	end_clipboard();

	// 点击链接，拖动选择时不打开。
	AttributedText *text = attributed_text_create_markdown("see [the link](https://a.b) here");
	text_view_set_attributed_text(view, text);
	attributed_text_destroy(text);
	view->on_link = note_link;
	SDL_zero(rich_calls);
	view_layout(&root);
	const TextLineFragment line = text_layout_manager_get_line(view->manager, 0, 0);
	const float x = view->content.x + text_layout_manager_get_x(view->manager, &line, 6) + 2, y = view->content.y + line.height / 2;
	click_toggle(&root, x, y);
	assert(rich_calls.links == 1 && SDL_strcmp(rich_calls.link, "https://a.b") == 0 && view->base.responder->cursor_for_location(&view->base, (SDL_FPoint){x, y}) == SDL_SYSTEM_CURSOR_POINTER);
	click_toggle(&root, view->content.x + 3, y);
	press_times(&root, x, y, 1);
	drag_held(&root, x + 40, y);
	view_handle_event(&root, &(SDL_Event){.button = {.type = SDL_EVENT_MOUSE_BUTTON_UP, .button = SDL_BUTTON_LEFT, .x = x + 40, .y = y}});
	assert(rich_calls.links == 1);
	// 在链接后面输入时，不属于链接。
	text_view_select(view, 12, 12);
	type_text(&root, "s");
	const TextStyle after = attributed_text_get_style(text_view_get_attributed_text(view), 12, NULL);
	assert(!text_style_is_link(&after));
	view_destroy(&root);
	printf("PASS: %s\n", __func__);
}

static int get_marker(const TextView *view, int fragment) {
	const ParagraphStyle style = text_layout_manager_get_paragraph_style(view->manager, fragment);
	return style.list_marker ? (style.list_level + 1) * 100 + text_layout_manager_get_list_number(view->manager, fragment) : 0;
}

static void test_text_view_lists(void) {
	View root;
	init_box(&root, 300, 200);
	TextView *view = add_text_view(&root, "one\ntwo");
	view_send_command(&root, COMMAND_SELECT_ALL);
	text_view_set_list(view, TEXT_LIST_DECIMAL);
	assert(get_marker(view, 0) == 101 && get_marker(view, 1) == 102);
	assert(text_layout_manager_get_line(view->manager, 0, 0).x == TEXT_LIST_INDENT);
	// 回车得到新的一项，Tab 加深一级，回到上一级后编号继续。
	text_view_select(view, 7, 7);
	send_key(&root, SDLK_RETURN, 0, false);
	assert(get_marker(view, 2) == 103);
	send_key(&root, SDLK_TAB, 0, false);
	type_text(&root, "in");
	assert(get_marker(view, 2) == 201 && SDL_strcmp(text_view_get_text(view), "one\ntwo\nin") == 0);
	send_key(&root, SDLK_RETURN, 0, false);
	assert(get_marker(view, 3) == 202);
	send_key(&root, SDLK_RETURN, 0, false); // 没有内容时结束这一级
	assert(get_marker(view, 3) == 103 && text_layout_manager_get_fragment_count(view->manager) == 4);
	send_key(&root, SDLK_RETURN, 0, false);
	assert(get_marker(view, 3) == 0);
	type_text(&root, "out");
	assert(get_marker(view, 3) == 0 && get_marker(view, 2) == 201);
	// 在开头退格，先去掉标记，再与上一段合并。
	text_view_select(view, 4, 4);
	send_key(&root, SDLK_BACKSPACE, 0, false);
	assert(get_marker(view, 1) == 0 && text_layout_manager_get_fragment_count(view->manager) == 4);
	send_key(&root, SDLK_BACKSPACE, 0, false);
	assert(text_layout_manager_get_fragment_count(view->manager) == 3);
	while (validate_command_for(view, COMMAND_UNDO) == COMMAND_ENABLED) view_send_command(&root, COMMAND_UNDO);
	assert(SDL_strcmp(text_view_get_text(view), "one\ntwo") == 0 && get_marker(view, 0) == 0);
	view_destroy(&root);
	printf("PASS: %s\n", __func__);
}

static void test_text_view_multiple(void) {
	View root;
	init_box(&root, 300, 200);
	TextView *view = add_text_view(&root, "red green\nred green\nred green");
	const TextSelection places[] = {{.anchor = 4, .caret = 9}, {.anchor = 14, .caret = 19}, {.anchor = 24, .caret = 29}};
	int count;
	assert(text_view_set_selections(view, places, 3));
	type_text(&root, "b");
	type_text(&root, "l");
	assert(SDL_strcmp(text_view_get_text(view), "red bl\nred bl\nred bl") == 0 && text_view_get_selections(view, &count) && count == 3 && view->selections[1].caret == 13);
	send_key(&root, SDLK_LEFT, SDL_KMOD_LSHIFT, false);
	if (begin_clipboard()) {
		view_send_command(&root, COMMAND_COPY);
		char *text = SDL_GetClipboardText();
		assert(SDL_strcmp(text, "l\nl\nl") == 0);
		SDL_free(text);
	}
	end_clipboard();
	view_send_command(&root, COMMAND_UNDO);
	view_send_command(&root, COMMAND_UNDO);
	assert(SDL_strcmp(text_view_get_text(view), "red green\nred green\nred green") == 0 && view->selection_count == 3 && view->selections[2].caret == 29);
	send_key(&root, SDLK_ESCAPE, 0, false);
	assert(view->selection_count == 1);
	// 重叠的合并为一处。
	assert(text_view_set_selections(view, (TextSelection[]){{.anchor = 0, .caret = 5}, {.anchor = 8, .caret = 3}, {.anchor = 20, .caret = 20}}, 3));
	assert(view->selection_count == 2 && text_selection_get_start(&view->selections[0]) == 0 && text_selection_get_end(&view->selections[0]) == 8);
	// 按住 Option 拖动选择矩形。
	const float height = get_text_height(view), x = view->content.x;
	const TextLineFragment line = text_layout_manager_get_line(view->manager, 0, 0);
	const float left = x + text_layout_manager_get_x(view->manager, &line, 4), right = x + text_layout_manager_get_x(view->manager, &line, 7);
	SDL_SetModState(SDL_KMOD_LALT);
	press_times(&root, left, height / 2, 1);
	drag_held(&root, right, height * 2.5f);
	SDL_SetModState(SDL_KMOD_NONE);
	view_handle_event(&root, &(SDL_Event){.button = {.type = SDL_EVENT_MOUSE_BUTTON_UP, .button = SDL_BUTTON_LEFT, .x = right, .y = height * 2.5f}});
	assert(view->selection_count == 3 && view->selections[1].anchor == 14 && view->selections[1].caret == 17);
	view_destroy(&root);
	printf("PASS: %s\n", __func__);
}

static bool SDLCALL sum_segment(void *context, StringRange range, SDL_FRect rect, float baseline) {
	(void)range, (void)baseline;
	float *total = context;
	total[0] += rect.w;
	total[1] += 1;
	return true;
}

static void test_layout_manager(void) {
	TextContentStorage *storage = text_content_storage_create();
	TextLayoutManager *manager = text_layout_manager_create(storage, font_manager_get_font(13, FONT_WEIGHT_REGULAR));
	const TextContentStorageDelegate delegate = {.should_enumerate_paragraph = hides_marked, .did_edit = note_storage_edit};
	text_layout_manager_set_container(manager, (TextContainer){.width = 200});
	text_content_storage_replace_string(storage, (StringRange){0}, "one\n#two\n#three\nfour", 20, (TextStyle){0});
	// 折叠的段落不显示，也不能停在里面。
	text_content_storage_set_delegate(storage, &delegate);
	const float height = text_layout_manager_get_line(manager, 0, 0).height;
	assert(text_layout_manager_get_usage_size(manager).y == height * 2 && text_layout_manager_get_fragment(manager, 1).state == TEXT_FRAGMENT_NONE);
	assert(text_layout_manager_step(manager, 3, false) == 16 && text_layout_manager_step(manager, 16, true) == 3);
	const TextSelection down = text_selection_move(manager, (TextSelection){.anchor = 1, .caret = 1}, TEXT_DIRECTION_DOWN, TEXT_DESTINATION_CHARACTER, false);
	assert(down.caret == 17);
	// 几次修改合并为一次通知。
	SDL_zero(rich_calls);
	text_content_storage_begin_editing(storage);
	text_content_storage_replace_string(storage, (StringRange){0, 3}, "1", 1, (TextStyle){0});
	text_content_storage_replace_string(storage, (StringRange){2, 1}, "", 0, (TextStyle){0}); // 展开第二段
	text_content_storage_end_editing(storage);
	assert(rich_calls.edits == 1 && rich_calls.edited.start == 0 && rich_calls.edited.length == 2 && SDL_strcmp(text_content_storage_get_string(storage), "1\ntwo\n#three\nfour") == 0);
	assert(text_layout_manager_get_usage_size(manager).y == height * 3);
	text_content_storage_set_delegate(storage, NULL);

	// 渲染属性随内容移动，改变的部分会清除，不影响排版。
	const Uint32 version = attributed_text_get_version(text_content_storage_get_text(storage));
	StringRange effective;
	assert(text_layout_manager_add_rendering(manager, (StringRange){2, 3}, (TextStyle){TEXT_COLOR, .color = {255, 0, 0, 255}}));
	assert(version == attributed_text_get_version(text_content_storage_get_text(storage)));
	text_content_storage_replace_string(storage, (StringRange){0, 0}, "00", 2, (TextStyle){0});
	assert(text_layout_manager_get_rendering(manager, 5, &effective).attributes == TEXT_COLOR && effective.start == 4 && effective.length == 3);

	// 选中的底色铺满到右边，光标宽度为 0。
	float total[2] = {0};
	text_layout_manager_enumerate_segments(manager, (StringRange){0, 7}, TEXT_SEGMENT_SELECTION, sum_segment, total);
	assert(total[1] == 2 && total[0] > 200 && total[0] < 400);
	SDL_zero(total);
	text_layout_manager_enumerate_segments(manager, (StringRange){1, 0}, TEXT_SEGMENT_STANDARD, sum_segment, total);
	assert(total[1] == 1 && total[0] == 0);

	// 环绕：同一排在区域的两边各有一段，下面恢复整行。
	char text[600] = "";
	for (int i = 0; i < 60; i++) SDL_strlcat(text, "word ", sizeof text);
	AttributedText *words = attributed_text_create(text);
	text_content_storage_set_text(storage, words);
	attributed_text_destroy(words);
	const SDL_FRect hole = {80, 0, 40, height * 2};
	text_layout_manager_set_container(manager, (TextContainer){.width = 200, .exclusion_rects = &hole, .exclusion_count = 1});
	const TextLineFragment left = text_layout_manager_get_line(manager, 0, 0), right = text_layout_manager_get_line(manager, 0, 1), below = text_layout_manager_get_line(manager, 0, 4);
	assert(left.y == right.y && left.x + left.width <= 80 && right.x == 120 && right.x + right.width <= 200 && below.x == 0 && below.y == height * 2);
	assert(text_layout_manager_get_line_at(manager, (SDL_FPoint){150, height / 2}).index == 1 && text_layout_manager_get_line_at(manager, (SDL_FPoint){10, height / 2}).index == 0);
	// 限制行数，之后的不显示。
	text_layout_manager_set_container(manager, (TextContainer){.width = 200, .max_lines = 3});
	assert(text_layout_manager_get_line_count(manager, 0) == 3 && text_layout_manager_get_usage_size(manager).y == height * 3);
	// 不换行
	text_layout_manager_set_container(manager, (TextContainer){0});
	assert(text_layout_manager_get_line_count(manager, 0) == 1 && text_layout_manager_get_usage_size(manager).x > 1000);
	text_layout_manager_release(manager);
	text_content_storage_release(storage);
	printf("PASS: %s\n", __func__);
}

// 视图附件像一个字一样可以删除和撤销，由输入框持有。
static void test_text_view_attachments(void) {
	Renderer *r = create_offscreen();
	if (!r) {
		printf("SKIP: %s，没有可用的显卡\n", __func__);
		return;
	}
	View root;
	init_box(&root, 300, 200);
	TextView *view = add_text_view(&root, NULL);
	AttributedText *text = attributed_text_create("a ");
	Button *button = button_create("OK");
	int destroyed = 1;
	view_set_associated_object(&button->base, &destroyed, &destroyed, destroy_owned);
	attributed_text_append_attachment(text, (TextAttachment){.view = &button->base, .alignment = TEXT_ATTACHMENT_CENTER}, (TextStyle){0});
	attributed_text_append(text, " b", (TextStyle){0});
	text_view_set_attributed_text(view, text);
	attributed_text_destroy(text);
	bool ok = refresh_table(&root, r);
	view_release(&button->base); // 已经由输入框持有
	SDL_FRect rect;
	assert(ok && button->base.parent == &view->content && text_layout_manager_get_attachment_rect(view->manager, 2, &rect) && is_close(button->base.x, view->content.x + rect.x, 0.01f) && rect.w == button->base.width);
	text_view_select(view, 5, 5);
	send_key(&root, SDLK_BACKSPACE, 0, false);
	ok = refresh_table(&root, r);
	assert(ok && !button->base.parent && destroyed == 1 && SDL_strcmp(text_view_get_text(view), "a  b") == 0);
	view_send_command(&root, COMMAND_UNDO);
	ok = refresh_table(&root, r);
	assert(ok && button->base.parent == &view->content);
	view_destroy(&root);
	assert(destroyed == -1);
	destroy_offscreen(r);
	printf("PASS: %s\n", __func__);
}

// 每行的内容用 | 分隔，行尾的空格去掉，断开单词的行加上 -。
static void describe_lines(TextLayoutManager *manager, char *result, size_t size) {
	*result = 0;
	const char *string = text_content_storage_get_string(text_layout_manager_get_storage(manager));
	for (int i = 0; i < text_layout_manager_get_fragment_count(manager); i++) {
		const TextLine *lines;
		int count;
		const size_t start = text_layout_manager_get_fragment(manager, i).range.start;
		text_layout_manager_get_layout(manager, i, &lines, &count);
		for (int k = 0; k < count; k++) {
			char line[256];
			SDL_strlcpy(line, string + start + lines[k].start_index, SDL_min(lines[k].draw_length + 1, sizeof line));
			SDL_strlcat(result, *result ? "|" : "", size);
			SDL_strlcat(result, line, size);
			if (lines[k].hyphen) SDL_strlcat(result, "-", size);
		}
	}
}

static void test_hyphenation(void) {
	// 词典的算法，规则取自 Liang 的论文。
	static const char rules[] = "UTF-8\nLEFTHYPHENMIN 2\nRIGHTHYPHENMIN 3\n% comment\nhy3ph\nhe2n\nhena4\nhen5at\n1na\nn2at\n1tio\n2io\no2n\n";
	HyphenationDictionary *dictionary = hyphenation_dictionary_create(rules, sizeof rules - 1);
	assert(dictionary && !hyphenation_dictionary_create("UTF-8\n", 6));
	assert(hyphenation_dictionary_find(dictionary, "Hyphenation", 11, 11) == 6 && hyphenation_dictionary_find(dictionary, "hyphenation", 11, 6) == 2);
	assert(hyphenation_dictionary_find(dictionary, "hyphenation", 11, 2) == 0 && hyphenation_dictionary_find(dictionary, "", 0, 5) == 0);
	hyphenation_dictionary_destroy(dictionary);

	TextContentStorage *storage = text_content_storage_create();
	TextLayoutManager *manager = text_layout_manager_create(storage, font_manager_get_font(13, FONT_WEIGHT_REGULAR));
	char lines[1024];
	AttributedText *text = attributed_text_create("The representative explained international extraordinary programming responsibilities enthusiastically.");
	attributed_text_add(text, STRING_RANGE_ALL, (TextStyle){TEXT_LANGUAGE, .language = "en"});
	text_content_storage_set_text(storage, text);
	attributed_text_destroy(text);
	text_layout_manager_set_container(manager, (TextContainer){.width = 150});
	describe_lines(manager, lines, sizeof lines);
	assert(SDL_strcmp(lines, "The representative|explained international|extraordinary|programming|responsibilities|enthusiastically.") == 0);
	text_layout_manager_set_hyphenation_factor(manager, 1);
#ifdef SDL_PLATFORM_APPLE // 与 NSTextLayoutManager 相同
	describe_lines(manager, lines, sizeof lines);
	assert(SDL_strcmp(lines, "The representative ex-|plained international ex-|traordinary program-|ming responsibilities en-|thusiastically.") == 0);
	text_layout_manager_set_container(manager, (TextContainer){.width = 120});
	describe_lines(manager, lines, sizeof lines);
	assert(SDL_strcmp(lines, "The representative|explained in-|ternational ex-|traordinary pro-|gramming respon-|sibilities enthusias-|tically.") == 0);
	const TextLineFragment broken = text_layout_manager_get_line(manager, 0, 1);
	assert(broken.width <= 120 && text_layout_manager_get_x(manager, &broken, broken.end) < broken.width && text_layout_manager_get_line_for(manager, broken.end, false).index == 2);
	// 系数为 0.5 时，只有不到一半宽的行才断开。
	text_layout_manager_set_hyphenation_factor(manager, 0.5f);
	describe_lines(manager, lines, sizeof lines);
	assert(SDL_strcmp(lines, "The representative|explained|international|extraordinary|programming|responsibilities|enthusiastically.") == 0);
#endif
	// 段落可以不断开，软连字符仍然有效，显示出来的只有行尾的一个。
	text_layout_manager_set_hyphenation_factor(manager, 1);
	text_content_storage_replace_string(storage, STRING_RANGE_ALL, "extra\xC2\xADordinary ordi\xC2\xADnary\0", 27, (TextStyle){0});
	text_content_storage_set_paragraph(storage, STRING_RANGE_ALL, (ParagraphStyle){.hyphenation_factor = -1});
	text_layout_manager_set_container(manager, (TextContainer){.width = 60});
	describe_lines(manager, lines, sizeof lines);
	assert(SDL_strcmp(lines, "extra\xC2\xAD-|ordinary|ordi\xC2\xADnary") == 0); // 结束符换成了空格
	TextLayout *soft = text_layout_measure(NULL, "ordi\xC2\xADnary", NULL, text_layout_manager_get_font(manager), NULL), *plain = text_layout_measure(NULL, "ordinary", NULL, text_layout_manager_get_font(manager), NULL);
	assert(is_close(text_layout_get_natural_width(soft), text_layout_get_natural_width(plain), 1.5f));
	text_layout_destroy(soft);
	text_layout_destroy(plain);
	text_layout_manager_release(manager);
	text_content_storage_release(storage);
	printf("PASS: %s\n", __func__);
}

// MARK: ---自定义来源---
// 第 i 行为 "line i"，没有保存在任何地方。修改过的行另外保存。
typedef struct LineSource {
	int count, reads;
	char *changed[64];
	bool destroyed;
} LineSource;

static size_t SDLCALL get_source_length(void *context) {
	return (size_t)((LineSource *)context)->count * 10 - 1; // 每行 9 个字节和换行符
}

static StringRange SDLCALL get_source_paragraph(void *context, size_t offset) {
	const LineSource *source = context;
	const size_t line = SDL_min(offset / 10, (size_t)source->count - 1);
	return (StringRange){line * 10, line + 1 == (size_t)source->count ? 9 : 10};
}

static AttributedText *SDLCALL copy_source_paragraph(void *context, StringRange range) {
	LineSource *source = context;
	char line[16];
	const int index = (int)(range.start / 10);
	source->reads++;
	if (index < 64 && source->changed[index]) SDL_strlcpy(line, source->changed[index], sizeof line);
	else SDL_snprintf(line, sizeof line, "L%08d", index);
	if (range.length == 10) SDL_strlcat(line, "\n", sizeof line);
	AttributedText *text = attributed_text_create(line);
	if (index % 2) attributed_text_add(text, STRING_RANGE_ALL, (TextStyle){TEXT_WEIGHT, .weight = FONT_WEIGHT_BOLD});
	return text;
}

// 只能在一行里改成同样长的内容。
static bool SDLCALL replace_source_text(void *context, StringRange range, const AttributedText *replacement) {
	LineSource *source = context;
	const size_t line = range.start / 10, length = replacement ? attributed_text_get_length(replacement) : 0;
	if (length != range.length || (range.start + length - 1) / 10 != line || line >= 64) return false;
	if (!source->changed[line]) SDL_asprintf(&source->changed[line], "L%08d", (int)line);
	SDL_memcpy(source->changed[line] + range.start % 10, attributed_text_get_string(replacement), length);
	return true;
}

static void SDLCALL destroy_source(void *context) {
	LineSource *source = context;
	for (int i = 0; i < 64; i++) SDL_free(source->changed[i]);
	source->destroyed = true;
}

static void test_content_source(void) {
	LineSource source = {.count = 100000};
	const TextContentSource callbacks = {get_source_length, get_source_paragraph, copy_source_paragraph, replace_source_text};
	TextContentStorage *storage = text_content_storage_create_with_source(&callbacks, &source, destroy_source);
	View root;
	init_box(&root, 300, 200);
	TextView *view = text_view_create_with_storage(storage);
	view_add_subview(&root, &view->base);
	view_release(&view->base);
	view->base.sizing_rule_vertical = SIZING_RULE_GROW;
	view_layout(&root);
	view_become_first_responder(&view->base);
	// 只读取看得见的几十行。
	assert(text_view_get_length(view) == 999999 && source.reads < 200 && text_layout_manager_get_fragment_count(view->manager) == 100000);
	text_view_select(view, 500003, 500003);
	send_key(&root, SDLK_DOWN, 0, false);
	assert(view->selections[0].caret == 500013 && source.reads < 400);
	assert(is_bold(view, 500015) && text_content_storage_get_style(storage, 500015, NULL).attributes == TEXT_WEIGHT);
	TextStyle style = text_view_get_typing_style(view);
	assert(style.weight == FONT_WEIGHT_BOLD);
	send_key(&root, SDLK_LEFT, WORD_KEY_MOD, false);
	assert(view->selections[0].caret == 500010);
	// 修改由来源决定，可以撤销。
	text_view_select(view, 25, 28);
	type_text(&root, "abc");
	assert(SDL_strcmp(source.changed[2], "L0000abc2") == 0 && view->selections[0].caret == 28);
	type_text(&root, "abcd"); // 来源不接受
	assert(SDL_strcmp(source.changed[2], "L0000abc2") == 0 && text_view_get_length(view) == 999999);
	view_send_command(&root, COMMAND_UNDO);
	assert(SDL_strcmp(source.changed[2], "L00000002") == 0);
	AttributedText *piece = text_content_storage_copy(storage, (StringRange){18, 14});
	assert(piece && SDL_strcmp(attributed_text_get_string(piece), "1\nL00000002\nL0") == 0);
	attributed_text_destroy(piece);
	// 来源自己增加了几行。
	source.count += 2;
	text_content_storage_source_did_change(storage, (StringRange){999999, 0}, (StringRange){999999, 20});
	assert(text_layout_manager_get_fragment_count(view->manager) == 100002 && text_view_get_length(view) == 1000019);
	send_key(&root, SDLK_A, LINE_COMMAND_MOD, false);
	assert(has_selected(view, 0, 1000019));
	source.count = 3;
	text_content_storage_source_did_change(storage, (StringRange){29, 999990}, (StringRange){29, 0});
	assert(has_selected(view, 0, 29) && SDL_strcmp(text_view_get_text(view), "L00000000\nL00000001\nL00000002") == 0);
	assert(text_layout_manager_add_rendering(view->manager, (StringRange){0, 5}, (TextStyle){TEXT_COLOR, .color = {255, 0, 0, 255}}));
	text_content_storage_release(storage);
	view_destroy(&root);
	assert(source.destroyed);
	printf("PASS: %s\n", __func__);
}

// 长短、语言和样式都不同的许多段。
static AttributedText *create_long_text(int count) {
	static const char *const parts[] = {"The quick brown fox jumps over the lazy dog. ", "中文段落，包括标点和 English 单词。", "ภาษาไทยไม่มีช่องว่าง ", "🎉👍🏽 emoji ", "مرحبا بالعالم ", "한국어 문장 "};
	AttributedText *text = attributed_text_create(NULL);
	for (int i = 0; i < count; i++) {
		TextStyle style = {0};
		if (i % 5 == 1) style = (TextStyle){TEXT_WEIGHT | TEXT_SIZE, .weight = FONT_WEIGHT_BOLD, .size = (float)(10 + i % 17)};
		if (i % 7 == 3) style = (TextStyle){TEXT_LANGUAGE | TEXT_LINK, .language = "en", .link = "https://a.b"};
		const size_t start = attributed_text_get_length(text);
		for (int k = 0; k < i % 11; k++) attributed_text_append(text, parts[(i + k * k) % 6], k % 3 ? (TextStyle){0} : style);
		attributed_text_append(text, "\n", (TextStyle){0});
		if (i % 4 == 2) attributed_text_set_paragraph(text, (StringRange){start, 1}, (ParagraphStyle){.list_marker = TEXT_LIST_DISC, .spacing = 3, .hyphenation_factor = 1});
		else attributed_text_set_paragraph(text, (StringRange){start, 1}, (ParagraphStyle){.spacing_before = (float)(i % 3)});
	}
	return text;
}

static void assert_same_layout(TextLayoutManager *a, TextLayoutManager *b) {
	assert(text_layout_manager_get_fragment_count(a) == text_layout_manager_get_fragment_count(b));
	for (int i = 0; i < text_layout_manager_get_fragment_count(a); i++) {
		const TextLayoutFragment first = text_layout_manager_get_fragment(a, i), second = text_layout_manager_get_fragment(b, i);
		assert(first.frame.y == second.frame.y && first.frame.h == second.frame.h && first.range.start == second.range.start);
	}
}

static int completed_layouts;

static void SDLCALL note_layout_complete(TextLayoutManager *manager) {
	(void)manager;
	completed_layouts++;
}

static void test_background_layout(void) {
	const TextLayoutManagerDelegate delegate = {.layout_did_complete = note_layout_complete};
	TextContentStorage *storage = text_content_storage_create();
	TextLayoutManager *manager = text_layout_manager_create(storage, font_manager_get_font(13, FONT_WEIGHT_REGULAR));
	TextLayoutManager *reference = text_layout_manager_create(storage, font_manager_get_font(13, FONT_WEIGHT_REGULAR));
	text_layout_manager_set_container(manager, (TextContainer){.width = 260});
	text_layout_manager_set_container(reference, (TextContainer){.width = 260});
	AttributedText *text = create_long_text(3000);
	text_content_storage_set_text(storage, text);
	attributed_text_destroy(text);
	completed_layouts = 0;
	text_layout_manager_set_delegate(manager, &delegate);
	text_layout_manager_set_background_layout(manager, true);
	assert(!text_layout_manager_is_complete(manager));
	text_layout_manager_finish_background_layout(manager);
	text_layout_manager_ensure_layout(reference, STRING_RANGE_ALL);
	assert(text_layout_manager_is_complete(manager) && completed_layouts == 1);
	assert_same_layout(manager, reference);
	assert(text_layout_manager_get_fragment(manager, 2500).state != TEXT_FRAGMENT_ESTIMATED);

	// 测量途中修改内容、宽度，结果仍然正确。
	SDL_srand(7);
	for (int round = 0; round < 12; round++) {
		if (round % 3 == 0) {
			const float width = 150 + (float)SDL_rand(300);
			text_layout_manager_set_container(manager, (TextContainer){.width = width});
			text_layout_manager_set_container(reference, (TextContainer){.width = width});
		}
		text_layout_manager_set_background_layout(manager, true);
		for (int i = 0; i < 20; i++) {
			const size_t length = text_content_storage_get_length(storage), at = (size_t)SDL_rand((Sint32)length);
			text_content_storage_replace_string(storage, (StringRange){at, (size_t)SDL_rand(3) * 40}, "new\nline one\n", (size_t)SDL_rand(14), (TextStyle){0});
			double shift;
			if (i % 6 == 0) text_layout_manager_layout_viewport(manager, 3000.0 * i, 3000.0 * i + 400, &shift);
			if (i % 9 == 0) SDL_Delay(2);
		}
		text_layout_manager_finish_background_layout(manager);
		text_layout_manager_ensure_layout(reference, STRING_RANGE_ALL);
		assert_same_layout(manager, reference);
	}
	// 途中销毁。
	text_layout_manager_set_container(manager, (TextContainer){.width = 333});
	text_layout_manager_set_background_layout(manager, true);
	text_layout_manager_release(manager);
	text_layout_manager_release(reference);

	// 输入框：上面的高度改变时，看得见的文字不动。
	View root;
	init_box(&root, 300, 200);
	TextView *view = text_view_create_with_storage(storage);
	view_add_subview(&root, &view->base);
	view_release(&view->base);
	view->base.sizing_rule_vertical = SIZING_RULE_GROW;
	view_layout(&root);
	view_become_first_responder(&view->base);
	const size_t middle = text_content_storage_get_paragraph(storage, text_view_get_length(view) / 2).range.start;
	text_view_select(view, middle, middle);
	text_view_scroll_to_selection(view);
	view_layout(&root);
	view->base.view_class->prepare_draw(&view->base);
	for (int i = 0; i < 200 && !text_layout_manager_is_complete(view->manager); i++) {
		const float before = text_layout_manager_get_line_for(view->manager, middle, false).y - scroll_view_get_offset(&view->scroll).y;
		SDL_Delay(5);
		view->base.view_class->prepare_draw(&view->base);
		if (view->manager) assert(is_close(text_layout_manager_get_line_for(view->manager, middle, false).y - scroll_view_get_offset(&view->scroll).y, before, 0.51f));
		if (i % 4 == 0) text_layout_manager_finish_background_layout(view->manager);
	}
	assert(text_layout_manager_is_complete(view->manager));
	text_content_storage_release(storage);
	view_destroy(&root);
	printf("PASS: %s\n", __func__);
}

// MARK: ---表格---
static const char *const cell_texts[] = {"a", "second column is long", "c", "d", "e", "the sixth cell has quite a lot of words that must wrap"};

// 与 NSTextTable 对照时使用的内容。
static AttributedText *create_table_text(bool collapses, float first_width) {
	AttributedText *text = attributed_text_create("before\n");
	TextTable *table = text_table_create(3);
	text_table_set_collapses_borders(table, collapses);
	text_table_set_column_width(table, 0, first_width, false);
	for (int i = 0; i < 6; i++) {
		TextTableCell *cell = text_table_cell_create(table, i / 3, i % 3, 1, 1, text_table_default_style());
		AttributedText *content = attributed_text_create(cell_texts[i]);
		assert(attributed_text_append_cell(text, cell, content));
		attributed_text_destroy(content);
		text_table_cell_release(cell);
	}
	text_table_release(table);
	attributed_text_append(text, "after", (TextStyle){0});
	return text;
}

static void test_table_layout(void) {
	TextContentStorage *storage = text_content_storage_create();
	TextLayoutManager *manager = text_layout_manager_create(storage, font_manager_get_font(13, FONT_WEIGHT_REGULAR));
	text_layout_manager_set_container(manager, (TextContainer){.width = 400, .line_fragment_padding = 5});
	// 依次为 NSLayoutManager 给出的每一格：boundsRectForTextBlock 和 layoutRectForTextBlock。
	static const float expected[][7] = {
		{5, 16, 130, 42, 10, 21, 120}, {135, 16, 130, 42, 140, 21, 120}, {265, 16, 130, 42, 270, 21, 120}, {5, 58, 130, 58, 10, 63, 120}, {135, 58, 130, 58, 140, 63, 120}, {265, 58, 130, 58, 270, 63, 120},
		{5, 16, 70, 26, 10, 21, 60}, {75, 16, 160, 26, 80, 21, 150}, {235, 16, 160, 26, 240, 21, 150}, {5, 42, 70, 58, 10, 47, 60}, {75, 42, 160, 58, 80, 47, 150}, {235, 42, 160, 58, 240, 47, 150}
	};
	for (int i = 0; i < 12; i++) {
		if (i % 6 == 0) {
			AttributedText *text = create_table_text(false, i ? 70 : 0);
			text_content_storage_set_text(storage, text);
			attributed_text_destroy(text);
			text_layout_manager_ensure_layout(manager, STRING_RANGE_ALL);
		}
		const TextLayoutFragment fragment = text_layout_manager_get_fragment(manager, i % 6 + 1);
		const float *e = expected[i];
		assert(fragment.cell && fragment.cell_frame.x == e[0] && fragment.cell_frame.w == e[2] && fragment.frame.x == e[4] && fragment.frame.w == e[6]);
		if (!uses_system_font()) continue; // 高度由字体决定
		assert(fragment.cell && fragment.cell_frame.x == e[0] && fragment.cell_frame.y == e[1] && fragment.cell_frame.w == e[2] && fragment.cell_frame.h == e[3]);
		assert(fragment.frame.x == e[4] && fragment.frame.y == e[5] && fragment.frame.w == e[6]);
	}
	assert((text_layout_manager_get_fragment(manager, 7).frame.y == 100 || !uses_system_font()) && !text_layout_manager_get_fragment(manager, 7).cell);
	// 共用边框时，每一格宽 1，一行矮 1。
	AttributedText *text = create_table_text(true, 0);
	text_content_storage_set_text(storage, text);
	attributed_text_destroy(text);
	text_layout_manager_ensure_layout(manager, STRING_RANGE_ALL);
	const TextLayoutFragment corner = text_layout_manager_get_fragment(manager, 6), after = text_layout_manager_get_fragment(manager, 7);
	assert(corner.frame.x == 270 && corner.frame.w == 121 && (!uses_system_font() || (corner.frame.y == 62 && after.frame.y == 16 + 41 + 57 + 1)));
	// 点击较矮的一格下面的空白，仍然是这一格。
	assert(text_layout_manager_get_line_at(manager, (SDL_FPoint){20, 54}).fragment == 1 && text_layout_manager_get_line_at(manager, (SDL_FPoint){200, 100}).fragment == 5);
	assert(text_layout_manager_get_line_at(manager, (SDL_FPoint){399, 80}).fragment == 6 && text_layout_manager_get_line_at(manager, (SDL_FPoint){200, 5}).fragment == 0);
	text_layout_manager_release(manager);
	text_content_storage_release(storage);
	printf("PASS: %s\n", __func__);
}

static bool table_text_is(const TextView *view, const char *expected, size_t caret) {
	char text[512];
	SDL_strlcpy(text, text_view_get_text(view), sizeof text);
	for (char *p = text; *p; p++) if (*p == '\n') *p = '|';
	const bool same = SDL_strcmp(text, expected) == 0 && view->selections[view->primary].caret == caret;
	if (!same) fprintf(stderr, "  [%s] %zu，应为 [%s] %zu\n", text, view->selections[view->primary].caret, expected, caret);
	return same;
}

static void test_table_editing(void) {
	static const char whole[] = "before|a|second column is long|c|d|e|the sixth cell has quite a lot of words that must wrap|after";
	View root;
	init_box(&root, 400, 300);
	TextView *view = add_text_view(&root, NULL);
	#define RESET() do { AttributedText *text = create_table_text(true, 0); text_view_set_attributed_text(view, text); attributed_text_destroy(text); view_layout(&root); } while (0)
	// 以下与 NSTextView 相同。
	static const struct { size_t caret; SDL_Keycode key; bool shift; size_t expected; } moves[] = {
		{7, SDLK_TAB, false, 9}, {9, SDLK_TAB, true, 8}, {7, SDLK_TAB, true, 6}, {90, SDLK_TAB, false, 92}, {35, SDLK_UP, false, 26},
		{9, SDLK_BACKSPACE, false, 9}, {7, SDLK_BACKSPACE, false, 7}, {8, SDLK_DELETE, false, 8}, {8, SDLK_RIGHT, false, 9}
	};
	RESET();
	for (size_t i = 0; i < SDL_arraysize(moves); i++) {
		text_view_select(view, moves[i].caret, moves[i].caret);
		send_key(&root, moves[i].key, moves[i].shift ? SDL_KMOD_LSHIFT : 0, false);
		assert(table_text_is(view, whole, moves[i].expected));
	}
	// 上下移动时到同一列的格子，没有时离开表格。
	text_view_select(view, 7, 7);
	send_key(&root, SDLK_DOWN, 0, false);
	assert(table_text_is(view, whole, 33));
	send_key(&root, SDLK_DOWN, 0, false);
	assert(view->selections[0].caret >= 92);
	send_key(&root, SDLK_UP, 0, false);
	assert(table_text_is(view, whole, 33));
	send_key(&root, SDLK_UP, 0, false);
	send_key(&root, SDLK_UP, 0, false);
	assert(view->selections[0].caret < 7);
	// 删除几格中的内容时保留格子。
	text_view_select(view, 8, 18);
	send_key(&root, SDLK_BACKSPACE, 0, false);
	assert(table_text_is(view, "before|a|lumn is long|c|d|e|the sixth cell has quite a lot of words that must wrap|after", 9));
	view_send_command(&root, COMMAND_UNDO);
	assert(table_text_is(view, whole, 18));
	text_view_select(view, 7, 91);
	send_key(&root, SDLK_BACKSPACE, 0, false);
	assert(SDL_strcmp(text_view_get_text(view), "before\n\n\n\n\n\n\nafter") == 0 && text_layout_manager_get_fragment(view->manager, 6).cell->column == 2);
	type_text(&root, "x");
	assert(text_layout_manager_get_fragment_for(view->manager, view->selections[0].caret).cell);
	view_send_command(&root, COMMAND_UNDO);
	view_send_command(&root, COMMAND_UNDO);
	assert(table_text_is(view, whole, 91));
	// 范围更大时连表格一起删除。
	text_view_select(view, 5, 93);
	send_key(&root, SDLK_BACKSPACE, 0, false);
	assert(table_text_is(view, "beforfter", 5) && !text_layout_manager_has_tables(view->manager));
	view_send_command(&root, COMMAND_UNDO);
	assert(table_text_is(view, whole, 93) && text_layout_manager_has_tables(view->manager));
	// 一格中可以有几段和列表。
	text_view_select(view, 8, 8);
	send_key(&root, SDLK_RETURN, 0, false);
	type_text(&root, "b");
	text_view_set_list(view, TEXT_LIST_DECIMAL);
	const TextLayoutFragment second = text_layout_manager_get_fragment(view->manager, 2);
	assert(second.cell == text_layout_manager_get_fragment(view->manager, 1).cell && second.leading_padding == TEXT_LIST_INDENT && text_view_get_cell(view) == second.cell);
	while (validate_command_for(view, COMMAND_UNDO) == COMMAND_ENABLED) view_send_command(&root, COMMAND_UNDO);
	assert(SDL_strlen(text_view_get_text(view)) == SDL_strlen(whole));

	// 插入表格，增加和删除行列，合并和拆分。
	text_view_set_text(view, "ab");
	text_view_select(view, 1, 1);
	assert(text_view_insert_table(view, 2, 2) && table_text_is(view, "a|||||b", 2));
	static const char letters[] = "1234";
	for (int i = 0; i < 4; i++) {
		type_text(&root, (char[]){letters[i], 0});
		if (i < 3) send_key(&root, SDLK_TAB, 0, false);
	}
	assert(table_text_is(view, "a|1|2|3|4|b", 9));
	assert(text_view_edit_table(view, TEXT_TABLE_INSERT_ROW_ABOVE) && table_text_is(view, "a|1|2|||3|4|b", 10)); // 光标仍然在 4 这一格
	assert(text_view_edit_table(view, TEXT_TABLE_INSERT_COLUMN_AFTER) && SDL_strcmp(text_view_get_text(view), "a\n1\n2\n\n\n\n\n3\n4\n\nb") == 0);
	assert(text_table_get_column_count(text_view_get_cell(view)->table) == 3);
	view_send_command(&root, COMMAND_UNDO);
	view_send_command(&root, COMMAND_UNDO);
	assert(SDL_strcmp(text_view_get_text(view), "a\n1\n2\n3\n4\nb") == 0);
	text_view_select(view, 2, 5); // 1 和 2
	assert(text_view_edit_table(view, TEXT_TABLE_MERGE_CELLS) && SDL_strcmp(text_view_get_text(view), "a\n1\n2\n3\n4\nb") == 0 && text_view_get_cell(view)->column_span == 2);
	view_layout(&root);
	text_layout_manager_ensure_layout(view->manager, STRING_RANGE_ALL);
	const TextLayoutFragment merged = text_layout_manager_get_fragment(view->manager, 1);
	assert(merged.cell == text_layout_manager_get_fragment(view->manager, 2).cell && merged.cell_frame.w > text_layout_manager_get_fragment(view->manager, 3).cell_frame.w * 1.9f);
	assert(text_view_edit_table(view, TEXT_TABLE_SPLIT_CELL) && SDL_strcmp(text_view_get_text(view), "a\n1\n2\n\n3\n4\nb") == 0 && !text_view_edit_table(view, TEXT_TABLE_SPLIT_CELL));
	text_view_select(view, 2, 2);
	assert(text_view_edit_table(view, TEXT_TABLE_REMOVE_ROWS) && SDL_strcmp(text_view_get_text(view), "a\n3\n4\nb") == 0);
	assert(text_view_edit_table(view, TEXT_TABLE_REMOVE_COLUMNS) && SDL_strcmp(text_view_get_text(view), "a\n4\nb") == 0);
	TextTableCellStyle style = text_table_default_style();
	style.background = (SDL_Color){255, 0, 0, 255};
	assert(text_view_set_cell_style(view, style) && text_view_get_cell(view)->style.background.r == 255);
	assert(text_view_edit_table(view, TEXT_TABLE_REMOVE) && SDL_strcmp(text_view_get_text(view), "a\nb") == 0 && !text_view_get_cell(view) && !text_view_edit_table(view, TEXT_TABLE_REMOVE));
	// 在末尾插入时，表格后面仍然有一段。
	text_view_select(view, 3, 3);
	assert(text_view_insert_table(view, 1, 1) && SDL_strcmp(text_view_get_text(view), "a\nb\n\n") == 0 && text_layout_manager_get_fragment_count(view->manager) == 4 && !text_layout_manager_get_fragment(view->manager, 3).cell);
	send_key(&root, SDLK_TAB, 0, false);
	type_text(&root, "z");
	assert(SDL_strcmp(text_view_get_text(view), "a\nb\n\nz") == 0 && !text_view_get_cell(view));
	send_key(&root, SDLK_A, LINE_COMMAND_MOD, false);
	send_key(&root, SDLK_BACKSPACE, 0, false);
	assert(text_view_get_length(view) == 0);
	#undef RESET
	view_destroy(&root);
	printf("PASS: %s\n", __func__);
}

// 随机修改表格和文字，排版的结果与重新排版的相同，全部撤销之后与开始时相同。
static void test_table_random(void) {
	View root;
	init_box(&root, 360, 300);
	TextView *view = add_text_view(&root, "start");
	SDL_srand(11);
	for (int round = 0; round < 25; round++) {
		AttributedText *text = create_table_text(round % 2, (float)(round % 3 * 40));
		text_view_set_attributed_text(view, text);
		attributed_text_destroy(text);
		char *before = SDL_strdup(text_view_get_text(view));
		for (int i = 0; i < 24; i++) {
			const size_t length = text_view_get_length(view);
			size_t start = (size_t)SDL_rand((Sint32)length + 1), end = SDL_rand(2) ? start : (size_t)SDL_rand((Sint32)length + 1);
			if (SDL_rand(12)) end = SDL_min(end, start + 12);
			text_view_select(view, start, end);
			switch (SDL_rand(8)) {
				case 0: type_text(&root, "word "); break;
				case 1: send_key(&root, SDLK_BACKSPACE, SDL_rand(3) ? 0 : WORD_KEY_MOD, false); break;
				case 2: send_key(&root, SDLK_DELETE, 0, false); break;
				case 3: send_key(&root, SDLK_RETURN, 0, false); break;
				case 4: text_view_insert_table(view, 1 + SDL_rand(3), 1 + SDL_rand(4)); break;
				case 5: text_view_insert_text(view, "two\nlines"); break;
				default: text_view_edit_table(view, (TextTableEdit)SDL_rand(TEXT_TABLE_REMOVE)); break;
			}
			view_layout(&root);
			text_layout_manager_ensure_layout(view->manager, STRING_RANGE_ALL);
			TextLayoutManager *fresh = text_layout_manager_create(view->storage, text_layout_manager_get_font(view->manager));
			text_layout_manager_set_attachment_measurer(fresh, NULL);
			text_layout_manager_set_container(fresh, text_layout_manager_get_container(view->manager));
			text_layout_manager_ensure_layout(fresh, STRING_RANGE_ALL);
			assert_same_layout(view->manager, fresh);
			// 每一格都在文字中，最后一段不在表格中。
			const int count = text_layout_manager_get_fragment_count(fresh);
			assert(!text_layout_manager_get_fragment(fresh, count - 1).cell);
			for (int k = 0; k < count; k++) {
				const TextLayoutFragment fragment = text_layout_manager_get_fragment(fresh, k);
				if (!fragment.cell) continue;
				assert(fragment.frame.y >= fragment.cell_frame.y && fragment.frame.y + fragment.frame.h <= fragment.cell_frame.y + fragment.cell_frame.h + 0.1f);
				const SDL_FPoint center = {fragment.cell_frame.x + fragment.cell_frame.w / 2, fragment.cell_frame.y + fragment.cell_frame.h / 2};
				const TextLineFragment hit = text_layout_manager_get_line_at(fresh, center);
				TextCellBox boxes[TEXT_TABLE_DEPTH_LIMIT];
				bool fits = true; // 太窄时里面的表格可能伸到旁边的格子上
				for (int m = text_layout_manager_get_cells(fresh, k, boxes) - 1; m >= 0; m--) fits &= center.x < boxes[m].frame.x + boxes[m].frame.w;
				assert(!fits || text_table_cell_contains(fragment.cell, text_layout_manager_get_fragment(fresh, hit.fragment).cell)); // 可能在里面的表格中
				assert(fragment.cell_frame.y >= fragment.outer_cell_frame.y && fragment.cell_frame.y + fragment.cell_frame.h <= fragment.outer_cell_frame.y + fragment.outer_cell_frame.h + 0.1f);
			}
			text_layout_manager_release(fresh);
		}
		while (validate_command_for(view, COMMAND_UNDO) == COMMAND_ENABLED) view_send_command(&root, COMMAND_UNDO);
		assert(SDL_strcmp(text_view_get_text(view), before) == 0 && text_layout_manager_get_fragment(view->manager, 3).cell->column == 2);
		SDL_free(before);
	}
	view_destroy(&root);
	printf("PASS: %s\n", __func__);
}
