#pragma once
#include "test_text_menu.h"

#define HEBREW "\u05E9\u05DC\u05D5\u05DD \u05E2\u05D5\u05DC\u05DD" // 18 个字节，中间一个空格

static bool SDLCALL keep_segment(void *context, StringRange range, SDL_FRect rect, float baseline) {
	(void)range, (void)baseline;
	*(SDL_FRect *)context = rect;
	return false; // 只要第一段
}

static SDL_FRect get_segment(TextView *view, size_t start, size_t length, TextSegmentType type) {
	SDL_FRect rect = {0};
	text_layout_manager_enumerate_segments(view->manager, (StringRange){start, length}, type, keep_segment, &rect);
	return rect;
}

// 没有指定对齐时，从右向左的段落靠右，规则由 NSTextView 得到。
static void test_right_to_left(void) {
	View root;
	init_box(&root, 300, 300);
	TextView *view = add_text_view(&root, HEBREW "\n\n123\nabc " HEBREW "\n(1) " HEBREW);
	const float width = view->content.width, padding = text_layout_manager_get_container(view->manager).line_fragment_padding, right = width - padding;
	TextLayoutManager *manager = view->manager;
	const TextLineFragment first = text_layout_manager_get_line(manager, 0, 0), empty = text_layout_manager_get_line(manager, 1, 0);
	assert(first.right_to_left && is_close(first.x + first.width, right, 1) && first.width < 100);
	assert(!empty.right_to_left && is_close(empty.x, padding, 0.01f)); // 空段落、数字和先出现英文的靠左
	assert(is_close(text_layout_manager_get_line(manager, 2, 0).x, padding, 0.01f) && is_close(text_layout_manager_get_line(manager, 3, 0).x, padding, 0.01f));
	assert(text_layout_manager_get_line(manager, 4, 0).right_to_left); // 忽略开头没有方向的字符
	// 光标在右边开始，选中换行时底色到左边缘。
	assert(is_close(text_layout_manager_get_x(manager, &first, 0), right, 1));
	const SDL_FRect over = get_segment(view, 8, 15, TEXT_SEGMENT_SELECTION);
	assert(is_close(over.x, padding, 0.01f) && over.x + over.w < right - 5 && over.x + over.w > first.x);
	// 缩进不分方向，列表在右边。
	text_view_select(view, 0, 0);
	text_view_set_paragraph_style(view, (ParagraphStyle){.first_line_indent = 20, .indent = 40, .tail_indent = 10});
	const TextLineFragment indented = text_layout_manager_get_line(manager, 0, 0);
	assert(is_close(indented.x + indented.width, right - 10, 1) && is_close(indented.left, padding + 20, 0.01f));
	text_view_set_paragraph_style(view, (ParagraphStyle){.list_marker = TEXT_LIST_DECIMAL});
	const TextLineFragment item = text_layout_manager_get_line(manager, 0, 0);
	assert(is_close(item.left, padding, 0.01f) && item.right < right - 10 && is_close(item.x + item.width, item.right, 1));
	text_view_set_paragraph_style(view, (ParagraphStyle){.alignment = TEXT_ALIGN_LEFT});
	assert(is_close(text_layout_manager_get_line(manager, 0, 0).x, padding, 0.01f));
	// 两端对齐的最后一行靠右。
	text_view_set_text(view, HEBREW " " HEBREW " " HEBREW " " HEBREW " " HEBREW " " HEBREW " " HEBREW " " HEBREW " " HEBREW);
	text_view_set_paragraph_style(view, (ParagraphStyle){.alignment = TEXT_ALIGN_JUSTIFIED});
	view_layout(&root);
	const int count = text_layout_manager_get_line_count(manager, 0);
	const TextLineFragment last = text_layout_manager_get_line(manager, 0, count - 1);
	assert(count > 1 && is_close(text_layout_manager_get_line(manager, 0, 0).width, right - padding, 1) && is_close(last.x + last.width, right, 1));
	view_destroy(&root);

	// 单行输入框，光标在右边。放不下时从右边开始显示。
	init_box(&root, 200, 60);
	TextField *field = text_field_create(HEBREW);
	view_add_subview(&root, text_field_as_view(field));
	view_release(text_field_as_view(field));
	view_layout(&root);
	SDL_FRect caret;
	text_field_select(field, 0, 0);
	const float edge = field->base.x + field->base.width - field->base.padding.right;
	assert(field->base.responder->selection_anchor_rect(&field->base, &caret) && is_close(caret.x, edge, 1));
	text_field_select(field, field->length, field->length);
	field->base.responder->selection_anchor_rect(&field->base, &caret);
	assert(caret.x < edge - 30);
	field->base.alignment_x = 0.5f;
	text_field_select(field, 0, 0);
	field->base.responder->selection_anchor_rect(&field->base, &caret);
	assert(caret.x < edge - 20);
	view_destroy(&root);
	printf("PASS: %s\n", __func__);
}
