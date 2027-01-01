#pragma once
#include "test_text_formats.h"

// 表格的第一格里有一段文字、一个 1×2 的表格，再接一段文字。
static AttributedText *create_nested_text(void) {
	static const char *const outer_texts[] = {"c0\n", "c1", "c2", "c3"}, *const inner_texts[] = {"n0", "n1"};
	AttributedText *text = attributed_text_create("before\n");
	TextTable *table = text_table_create(2), *inner = text_table_create(2);
	text_table_set_collapses_borders(table, false);
	text_table_set_collapses_borders(inner, false);
	for (int i = 0; i < 4; i++) {
		TextTableCell *cell = text_table_cell_create(table, i / 2, i % 2, 1, 1, text_table_default_style());
		AttributedText *content = attributed_text_create(outer_texts[i]);
		for (int k = 0; !i && k < 2; k++) {
			TextTableCell *inner_cell = text_table_cell_create(inner, 0, k, 1, 1, text_table_default_style());
			AttributedText *inner_content = attributed_text_create(inner_texts[k]);
			assert(attributed_text_append_cell(content, inner_cell, inner_content));
			attributed_text_destroy(inner_content);
			text_table_cell_release(inner_cell);
		}
		if (!i) attributed_text_append(content, "tail", (TextStyle){0});
		assert(attributed_text_append_cell(text, cell, content));
		attributed_text_destroy(content);
		text_table_cell_release(cell);
	}
	text_table_release(table);
	text_table_release(inner);
	attributed_text_append(text, "after", (TextStyle){0});
	return text;
}

static void test_nested_table_layout(void) {
	TextContentStorage *storage = text_content_storage_create();
	TextLayoutManager *manager = text_layout_manager_create(storage, font_manager_get_font(13, FONT_WEIGHT_REGULAR));
	text_layout_manager_set_container(manager, (TextContainer){.width = 400, .line_fragment_padding = 5});
	AttributedText *text = create_nested_text();
	text_content_storage_set_text(storage, text);
	attributed_text_destroy(text);
	text_layout_manager_ensure_layout(manager, STRING_RANGE_ALL);
	// NSLayoutManager 给出的每一段：最里面和最外面的格子，以及文字的位置。平分宽度时系统每一列都去掉小数，这里允许差 1。
	static const float expected[][10] = {
		{5, 16, 195, 68, 5, 16, 195, 68, 10, 21}, {10, 37, 92, 26, 5, 16, 195, 68, 15, 42}, {102, 37, 92, 26, 5, 16, 195, 68, 107, 42}, {5, 16, 195, 68, 5, 16, 195, 68, 10, 63},
		{200, 16, 195, 68, 200, 16, 195, 68, 205, 21}, {5, 84, 195, 26, 5, 84, 195, 26, 10, 89}, {200, 84, 195, 26, 200, 84, 195, 26, 205, 89}
	};
	for (int i = 0; i < (int)SDL_arraysize(expected); i++) {
		const TextLayoutFragment fragment = text_layout_manager_get_fragment(manager, i + 1);
		const SDL_FRect *cell = &fragment.cell_frame, *outer = &fragment.outer_cell_frame;
		const float *e = expected[i], found[] = {cell->x, cell->y, cell->w, cell->h, outer->x, outer->y, outer->w, outer->h, fragment.frame.x, fragment.frame.y};
		for (int k = 0; k < 10; k++) {
			const bool is_horizontal = k % 2 == 0 && k != 3 && k != 7;
			assert(is_horizontal ? is_close(found[k], e[k], 1) : found[k] == e[k] || !uses_system_font()); // 高度由字体决定
		}
		assert(text_table_cell_get_depth(fragment.cell) == (i == 1 || i == 2 ? 2 : 1));
	}
	assert((text_layout_manager_get_fragment(manager, 8).frame.y == 110 || !uses_system_font()) && !text_layout_manager_get_fragment(manager, 8).cell);
	// 点击的位置，以及从每一段开始的格子。
	static const struct { SDL_FPoint point; int fragment; } hits[] = {{{20, 25}, 1}, {{20, 50}, 2}, {{150, 50}, 3}, {{150, 36}, 1}, {{150, 38}, 3}, {{20, 75}, 4}, {{300, 75}, 5}, {{196, 50}, 3}};
	for (size_t i = 0; i < SDL_arraysize(hits) && uses_system_font(); i++) assert(text_layout_manager_get_line_at(manager, hits[i].point).fragment == hits[i].fragment);
	TextCellBox boxes[TEXT_TABLE_DEPTH_LIMIT];
	assert(text_layout_manager_get_cells(manager, 2, boxes) == 2 && !boxes[0].is_first && boxes[1].is_first && boxes[1].draws_bottom && !boxes[1].draws_right);
	assert(text_layout_manager_get_cells(manager, 1, boxes) == 1 && boxes[0].is_first && text_layout_manager_get_cells(manager, 0, boxes) == 0);
	text_layout_manager_release(manager);
	text_content_storage_release(storage);
	printf("PASS: %s\n", __func__);
}

static bool nested_is(const TextView *view, const char *expected) {
	const AttributedText *text = text_view_get_attributed_text(view);
	const char *found = describe_text(text);
	const bool same = SDL_strcmp(found, expected) == 0;
	if (!same) fprintf(stderr, "得到：\n%s应为：\n%s", found, expected);
	return same;
}

static void test_nested_table_editing(void) {
	static const char whole[] = "before|c0|n0|n1|tail|c1|c2|c3|after";
	View root;
	init_box(&root, 400, 300);
	TextView *view = add_text_view(&root, NULL);
	#define RESET() do { AttributedText *text = create_nested_text(); text_view_set_attributed_text(view, text); attributed_text_destroy(text); view_layout(&root); } while (0)
	// Tab 依次经过里外的每一格，与 NSTextView 相同。
	static const struct { size_t caret; SDL_Keycode key; bool shift; size_t expected; } moves[] = {
		{7, SDLK_TAB, false, 10}, {10, SDLK_TAB, false, 13}, {13, SDLK_TAB, false, 16}, {16, SDLK_TAB, false, 21}, {21, SDLK_TAB, true, 20}, {16, SDLK_TAB, true, 15}, {10, SDLK_TAB, true, 9},
		{7, SDLK_DOWN, false, 10}, {10, SDLK_DOWN, false, 17}, {13, SDLK_DOWN, false, 20}, {16, SDLK_DOWN, false, 24}, {24, SDLK_UP, false, 16}, {16, SDLK_UP, false, 10}, {10, SDLK_UP, false, 8}, {7, SDLK_UP, false, 1},
		{10, SDLK_BACKSPACE, false, 10}, {16, SDLK_BACKSPACE, false, 16}, {9, SDLK_DELETE, false, 9}, {12, SDLK_DELETE, false, 12}, {20, SDLK_DELETE, false, 20}
	};
	RESET();
	for (size_t i = 0; i < SDL_arraysize(moves); i++) {
		text_view_select(view, moves[i].caret, moves[i].caret);
		send_key(&root, moves[i].key, moves[i].shift ? SDL_KMOD_LSHIFT : 0, false);
		if (!table_text_is(view, whole, moves[i].expected)) fprintf(stderr, "  第 %zu 项\n", i);
		assert(table_text_is(view, whole, moves[i].expected));
	}
	// 删除时保留没有整个选中的表格。
	text_view_select(view, 8, 14);
	send_key(&root, SDLK_BACKSPACE, 0, false);
	assert(table_text_is(view, "before|c||1|tail|c1|c2|c3|after", 8));
	view_send_command(&root, COMMAND_UNDO);
	text_view_select(view, 8, 18);
	send_key(&root, SDLK_BACKSPACE, 0, false);
	assert(table_text_is(view, "before|cil|c1|c2|c3|after", 8) && text_table_cell_get_depth(text_view_get_cell(view)) == 1);
	view_send_command(&root, COMMAND_UNDO);
	assert(table_text_is(view, whole, 18));
	// 修改里面的表格不影响外面的。
	text_view_select(view, 10, 10);
	assert(text_view_edit_table(view, TEXT_TABLE_INSERT_ROW_BELOW) && table_text_is(view, "before|c0|n0|n1|||tail|c1|c2|c3|after", 10));
	assert(text_view_edit_table(view, TEXT_TABLE_REMOVE_COLUMNS) && table_text_is(view, "before|c0|n1||tail|c1|c2|c3|after", 10));
	text_view_select(view, 7, 7);
	assert(text_view_edit_table(view, TEXT_TABLE_INSERT_COLUMN_AFTER) && table_text_is(view, "before|c0|n1||tail||c1|c2||c3|after", 7));
	text_view_select(view, 10, 10);
	assert(text_table_cell_get_depth(text_view_get_cell(view)) == 2 && text_view_edit_table(view, TEXT_TABLE_REMOVE) && table_text_is(view, "before|c0|tail||c1|c2||c3|after", 10));
	while (validate_command_for(view, COMMAND_UNDO) == COMMAND_ENABLED) view_send_command(&root, COMMAND_UNDO);
	assert(nested_is(view, "[before|]\n[c0|] (0,0 1x1/2)\n[n0|] (0,0 1x1/2)@2\n[n1|] (0,1 1x1/2)@2\n[tail|] (0,0 1x1/2)\n[c1|] (0,1 1x1/2)\n[c2|] (1,0 1x1/2)\n[c3|] (1,1 1x1/2)\n[after]\n"));
	// 从里面选到外面时，操作外面的表格。
	text_view_select(view, 10, 22);
	assert(text_view_edit_table(view, TEXT_TABLE_MERGE_CELLS));
	assert(nested_is(view, "[before|]\n[c0|] (0,0 1x2/2)\n[n0|] (0,0 1x1/2)@2\n[n1|] (0,1 1x1/2)@2\n[tail|c1|] (0,0 1x2/2)\n[c2|] (1,0 1x1/2)\n[c3|] (1,1 1x1/2)\n[after]\n"));
	// 在格子里插入，直到最多的层数。里面的表格是一格的全部内容时，删除之后留下一段。
	text_view_set_text(view, "");
	for (int i = 0; i < TEXT_TABLE_DEPTH_LIMIT; i++) assert(text_view_insert_table(view, 1, 1) && text_table_cell_get_depth(text_view_get_cell(view)) == i + 1);
	assert(!text_view_insert_table(view, 1, 1));
	type_text(&root, "deep");
	view_layout(&root);
	text_layout_manager_ensure_layout(view->manager, STRING_RANGE_ALL);
	assert(text_layout_manager_get_fragment_for(view->manager, view->selections[0].caret).cell_frame.w > 1);
	static const char html[] = "<table border=1><tr><td><table border=1><tr><td>only</td></tr></table></td><td>x</td></tr></table>";
	AttributedText *text = attributed_text_create_html(html, sizeof html - 1);
	text_view_set_attributed_text(view, text);
	attributed_text_destroy(text);
	assert(nested_is(view, "[only|] (0,0 1x1/1)@2\n[x|] (0,1 1x1/2)\n"));
	text_view_select(view, 1, 1);
	assert(text_view_edit_table(view, TEXT_TABLE_REMOVE) && nested_is(view, "[|] (0,0 1x1/2)\n[x|] (0,1 1x1/2)\n"));
	#undef RESET
	view_destroy(&root);
	printf("PASS: %s\n", __func__);
}

static void test_nested_table_formats(void) {
	static const char expected[] = "[before|]\n[c0|] (0,0 1x1/2)\n[n0|] (0,0 1x1/2)@2\n[n1|] (0,1 1x1/2)@2\n[tail|] (0,0 1x1/2)\n[c1|] (0,1 1x1/2)\n[c2|] (1,0 1x1/2)\n[c3|] (1,1 1x1/2)\n[after]\n";
	AttributedText *text = create_nested_text();
	for (int pass = 0; pass < 2; pass++) {
		size_t length;
		char *data = pass ? attributed_text_copy_rtf(text, &length) : attributed_text_copy_html(text, &length);
		AttributedText *again = pass ? attributed_text_create_rtf(data, length) : attributed_text_create_html(data, length);
		attributed_text_set_style(again, STRING_RANGE_ALL, (TextStyle){0}); // RTF 总是写明字号
		assert(parses_to(again, expected));
		SDL_free(data);
	}
	attributed_text_destroy(text);
	// 依次为 Word 和 TextEdit 的写法，最后一段是空的时也保留。
	static const char word[] = "{\\rtf1\\ansi\\trowd\\cellx4000\\cellx8000\\pard\\intbl a\\par\\pard\\intbl\\itap2 n0\\nestcell n1\\nestcell{\\*\\nesttableprops\\trowd\\cellx1000\\cellx3000\\nestrow}{\\nonesttables\\par}\\pard\\intbl\\itap1\\cell b\\cell\\row\\pard after}";
	static const char edit[] = "{\\rtf1\\ansi\\itap1\\trowd\\cellx4000\\cellx8000\\pard\\intbl\\itap1 a\\\n\\itap2\\trowd\\cellx1000\\cellx3000\\pard\\intbl\\itap2 n0\\nestcell\\pard\\intbl\\itap2 n1\\nestcell\\lastrow\\nestrow\\pard\\intbl\\itap1 tail\\cell\\pard\\intbl\\itap1 b\\cell\\lastrow\\row\\pard after}";
	for (int i = 0; i < 2; i++) {
		AttributedText *parsed = i ? attributed_text_create_rtf(edit, sizeof edit - 1) : attributed_text_create_rtf(word, sizeof word - 1);
		const TextTableCell *cell = attributed_text_get_paragraph(parsed, 2).cell;
		bool is_fraction;
		assert(is_close(text_table_get_column_width(cell->table, 0, &is_fraction), 1.0f / 3, 0.01f) && is_fraction);
		attributed_text_set_style(parsed, STRING_RANGE_ALL, (TextStyle){0});
		assert(parses_to(parsed, i ? "[a|] (0,0 1x1/2)\n[n0|] (0,0 1x1/2)@2\n[n1|] (0,1 1x1/2)@2\n[tail|] (0,0 1x1/2)\n[b|] (0,1 1x1/2)\n[after]\n"
			: "[a|] (0,0 1x1/2)\n[n0|] (0,0 1x1/2)@2\n[n1|] (0,1 1x1/2)@2\n[|] (0,0 1x1/2)\n[b|] (0,1 1x1/2)\n[after]\n"));
	}
	// 太深的只保留文字。
	char html[2000] = "";
	for (int i = 0; i < 12; i++) SDL_strlcat(html, "<table><tr><td>", sizeof html);
	SDL_strlcat(html, "x</td><td>y", sizeof html);
	for (int i = 0; i < 12; i++) SDL_strlcat(html, "</td></tr></table>", sizeof html);
	assert(html_is(html, "[x y|] (0,0 1x1/1)@8\n"));
	printf("PASS: %s\n", __func__);
}

static void test_nested_table_paste(void) {
	View root;
	init_box(&root, 400, 300);
	TextView *view = add_text_view(&root, "a");
	if (!begin_clipboard()) {
		end_clipboard();
		view_destroy(&root);
		printf("SKIP: %s\n", __func__);
		return;
	}
	view->allows_editing_attributes = true;
	text_view_insert_table(view, 1, 2);
	AttributedText *text = create_nested_text();
	text_view_insert_attributed_text(view, text);
	attributed_text_destroy(text);
	// 整个表格粘贴到格子里，成为嵌套的表格。只有一格中的几个字时没有表格。
	static const char inserted[] = "[before|] (0,0 1x1/2)\n[c0|] (0,0 1x1/2)@2\n[n0|] (0,0 1x1/2)@3\n[n1|] (0,1 1x1/2)@3\n[tail|] (0,0 1x1/2)@2\n[c1|] (0,1 1x1/2)@2\n[c2|] (1,0 1x1/2)@2\n[c3|] (1,1 1x1/2)@2\n[after|] (0,0 1x1/2)\n[|] (0,1 1x1/2)\n[a]\n";
	assert(nested_is(view, inserted));
	text_view_select(view, 10, 16); // n0 和 n1
	view_send_command(&root, COMMAND_COPY);
	text_view_select(view, text_view_get_length(view), text_view_get_length(view));
	view_send_command(&root, COMMAND_PASTE);
	assert(SDL_strstr(describe_text(text_view_get_attributed_text(view)), "[a|]\n[n0|] (0,0 1x1/2)\n[n1|] (0,1 1x1/2)\n"));
	view_send_command(&root, COMMAND_UNDO);
	assert(nested_is(view, inserted));
	SDL_ClearClipboardData();
	end_clipboard();
	view_destroy(&root);
	printf("PASS: %s\n", __func__);
}
