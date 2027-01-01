#pragma once
#include "test_nested_tables.h"
#include "test_text_drag.h"

static int resize_questions;
static bool resize_allowed;

static bool SDLCALL ask_resize(TextView *view, size_t start, size_t end, const char *text) {
	(void)view;
	assert(end > start && SDL_strlen(text) == end - start);
	resize_questions++;
	return resize_allowed;
}

static void get_frames(const TextView *view, int first, int count, float *right) {
	text_layout_manager_ensure_layout(view->manager, STRING_RANGE_ALL);
	for (int i = 0; i < count; i++) {
		const SDL_FRect frame = text_layout_manager_get_fragment(view->manager, first + i).cell_frame;
		right[i] = frame.x + frame.w;
	}
}

// 从 (x, 第 fragment 段的中间) 拖动 distance，不松开。
static SDL_FPoint hold_edge(View *root, const TextView *view, int fragment, float x, float distance) {
	const SDL_FRect frame = text_layout_manager_get_fragment(view->manager, fragment).cell_frame;
	const SDL_FPoint start = view_convert_to_root(&view->content, (SDL_FPoint){view->content.x + x, view->content.y + frame.y + frame.h - 2});
	press_times(root, start.x, start.y, 1);
	drag_held(root, start.x + distance / 2, start.y);
	drag_held(root, start.x + distance, start.y + 40);
	return (SDL_FPoint){start.x + distance, start.y + 40};
}

static void drag_edge(View *root, const TextView *view, int fragment, float x, float distance) {
	const SDL_FPoint end = hold_edge(root, view, fragment, x, distance);
	release_held(root, end.x, end.y);
	view_layout(root);
}

static void test_column_resize(void) {
	View root;
	init_box(&root, 400, 300);
	TextView *view = add_text_view(&root, NULL);
	AttributedText *text = create_table_text(true, 0);
	text_view_set_attributed_text(view, text);
	attributed_text_destroy(text);
	view_layout(&root);
	view->should_change = ask_resize;
	resize_allowed = true;
	resize_questions = 0;
	text_calls.changes = 0;
	text_view_select(view, 2, 4);
	float before[3], after[3];
	get_frames(view, 1, 3, before);
	// 只改变边界左右的两列，选择不变，只需要撤销一次。
	drag_edge(&root, view, 1, before[0], 30);
	get_frames(view, 1, 3, after);
	assert(after[0] == before[0] + 30 && after[1] == before[1] && after[2] == before[2]);
	assert(resize_questions == 1 && text_calls.changes == 1 && has_selected(view, 2, 4));
	bool is_fraction = true;
	const TextTable *table = text_layout_manager_get_fragment(view->manager, 1).cell->table;
	for (int i = 0; i < 3; i++) assert(text_table_get_column_width(table, i, &is_fraction) > 0 && !is_fraction);
	view_send_command(&root, COMMAND_UNDO);
	view_layout(&root);
	get_frames(view, 1, 3, after);
	assert(after[0] == before[0] && after[2] == before[2] && validate_command_for(view, COMMAND_UNDO) == COMMAND_DISABLED);
	assert(text_table_get_column_width(text_layout_manager_get_fragment(view->manager, 1).cell->table, 0, NULL) == 0);
	// 到旁边的边界为止。最右边的没有限制。
	drag_edge(&root, view, 1, before[0], 1000);
	get_frames(view, 1, 3, after);
	assert(after[0] == before[1] - 1 && after[1] == before[1] && after[2] == before[2]);
	view_send_command(&root, COMMAND_UNDO);
	drag_edge(&root, view, 2, before[1] + 1, -1000); // 从右边一格的左边缘按下
	get_frames(view, 1, 3, after);
	assert(after[0] == before[0] && after[1] == before[0] + 1);
	view_send_command(&root, COMMAND_UNDO);
	view_layout(&root);
	drag_edge(&root, view, 3, before[2], -50);
	get_frames(view, 1, 3, after);
	assert(after[1] == before[1] && after[2] == before[2] - 50);
	view_send_command(&root, COMMAND_UNDO);
	view_layout(&root);
	// 拖动途中已经显示新的宽度，取消时恢复。原地松开没有修改。
	hold_edge(&root, view, 1, before[0], 20);
	get_frames(view, 1, 3, after);
	assert(after[0] == before[0] + 20 && view->base.responder->cursor_for_location(&view->base, (SDL_FPoint){2, 2}) == SDL_SYSTEM_CURSOR_EW_RESIZE);
	view_cancel_touch();
	view_layout(&root);
	get_frames(view, 1, 3, after);
	assert(after[0] == before[0] && !view->resize && validate_command_for(view, COMMAND_UNDO) == COMMAND_DISABLED);
	drag_edge(&root, view, 1, before[0], 0);
	assert(validate_command_for(view, COMMAND_UNDO) == COMMAND_DISABLED);
	const SDL_FRect cell = text_layout_manager_get_fragment(view->manager, 1).cell_frame;
	const SDL_FPoint edge = {view->content.x + cell.x + cell.w + 1, view->content.y + cell.y + 5};
	SDL_SystemCursor (SDLCALL *get_cursor)(View *view, SDL_FPoint location) = view->base.responder->cursor_for_location;
	assert(get_cursor(&view->base, edge) == SDL_SYSTEM_CURSOR_EW_RESIZE && get_cursor(&view->base, (SDL_FPoint){edge.x + 2, edge.y}) == SDL_SYSTEM_CURSOR_TEXT && get_cursor(&view->base, (SDL_FPoint){edge.x, view->content.y + 2}) == SDL_SYSTEM_CURSOR_TEXT);
	// 应用不允许、不能编辑或者离得太远时不能拖动。
	resize_allowed = false;
	drag_edge(&root, view, 1, before[0], 30);
	resize_allowed = true;
	get_frames(view, 1, 3, after);
	assert(after[0] == before[0]);
	resize_questions = 0;
	drag_edge(&root, view, 1, before[0] - 3, 30);
	text_view_set_editable(view, false);
	drag_edge(&root, view, 1, before[0], 30);
	text_view_set_editable(view, true);
	assert(resize_questions == 0);
	// 途中换掉内容。
	hold_edge(&root, view, 1, before[0], 20);
	text_view_set_text(view, "gone");
	drag_held(&root, 200, 30);
	release_held(&root, 200, 30);
	assert(SDL_strcmp(text_view_get_text(view), "gone") == 0 && !view->resize);
	// 里面的表格改变时，外面的不变。
	text = create_nested_text();
	text_view_set_attributed_text(view, text);
	attributed_text_destroy(text);
	view_layout(&root);
	float outer[2], inner[2], changed[2];
	get_frames(view, 4, 2, outer);
	get_frames(view, 2, 2, inner);
	drag_edge(&root, view, 2, inner[0], 20);
	get_frames(view, 2, 2, changed);
	assert(changed[0] == inner[0] + 20 && changed[1] == inner[1]);
	get_frames(view, 4, 2, changed);
	assert(changed[0] == outer[0] && changed[1] == outer[1]);
	view_destroy(&root);
	printf("PASS: %s\n", __func__);
}
