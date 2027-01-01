#pragma once
#include "test_text_formats.h"

static void release_held(View *root, float x, float y) {
	view_handle_event(root, &(SDL_Event){.button = {.type = SDL_EVENT_MOUSE_BUTTON_UP, .button = SDL_BUTTON_LEFT, .x = x, .y = y}});
}

// offset 处的字在窗口中的中点。
static SDL_FPoint get_character_point(const TextView *view, size_t offset) {
	const TextLineFragment line = text_layout_manager_get_line_for(view->manager, offset, false);
	const float left = text_layout_manager_get_x(view->manager, &line, offset), right = text_layout_manager_get_x(view->manager, &line, text_layout_manager_step(view->manager, offset, false));
	return view_convert_to_root(&view->content, (SDL_FPoint){view->content.x + (left + right) / 2, view->content.y + line.y + line.height / 2});
}

// 在 from 处按住 delay 毫秒，拖到 to 的左边松开。
static SDL_Keymod drag_modifiers; // 按下之后再按住的键，如复制。其他平台上按住 Ctrl 点击为再选一处

static void drag_text(View *root, const TextView *view, size_t from, const TextView *target, size_t to, int delay) {
	const SDL_FPoint start = get_character_point(view, from), middle = get_character_point(target, to), end = {middle.x - 2, middle.y};
	press_times(root, start.x, start.y, 1);
	SDL_Delay((Uint32)delay);
	SDL_SetModState(drag_modifiers);
	drag_held(root, start.x + 5, start.y);
	drag_held(root, end.x, end.y);
	release_held(root, end.x, end.y);
	Uint64 next = VIEW_UPDATE_NEVER; // 预览图滑回去之后才结束
	view_update(root, SDL_GetTicksNS(), &next);
	view_update(root, SDL_GetTicksNS() + SDL_NS_PER_SECOND, &next);
}

static void test_text_drag(void) {
	View root;
	init_box(&root, 300, 200);
	root.axis = AXIS_VERTICAL;
	TextView *view = add_text_view(&root, "one two three"), *other = text_view_create("other");
	view_add_subview(&root, &other->base);
	view_release(&other->base);
	view_layout(&root);
	// 按住 0.15 秒之后拖动，在自己里面为移动，放下之后选中它。
	text_view_select(view, 4, 8);
	text_calls.changes = 0;
	drag_text(&root, view, 5, view, 0, 160);
	assert(SDL_strcmp(text_view_get_text(view), "two one three") == 0 && has_selected(view, 0, 4) && text_calls.changes == 1);
	view_send_command(&root, COMMAND_UNDO);
	assert(SDL_strcmp(text_view_get_text(view), "one two three") == 0 && has_selected(view, 4, 8) && validate_command_for(view, COMMAND_UNDO) == COMMAND_DISABLED);
	drag_text(&root, view, 5, view, 12, 160); // 往后移动
	assert(SDL_strcmp(text_view_get_text(view), "one threetwo e") == 0 || SDL_strcmp(text_view_get_text(view), "one thretwo e") == 0);
	assert(has_selected(view, 8, 12));
	view_send_command(&root, COMMAND_UNDO);
	// 没有等够时为重新选择，原地松开为点击。
	text_view_select(view, 4, 8);
	drag_text(&root, view, 5, view, 10, 0);
	assert(SDL_strcmp(text_view_get_text(view), "one two three") == 0 && !view_is_dragging() && text_selection_get_end(&view->selections[0]) == 10);
	text_view_select(view, 4, 8);
	const SDL_FPoint point = get_character_point(view, 5);
	press_times(&root, point.x - 2, point.y, 1);
	assert(has_selected(view, 4, 8));
	release_held(&root, point.x - 2, point.y);
	assert(has_selected(view, 5, 5));
	// 放在自己里面没有效果。
	text_view_select(view, 4, 8);
	drag_text(&root, view, 5, view, 7, 160);
	assert(SDL_strcmp(text_view_get_text(view), "one two three") == 0 && has_selected(view, 4, 8));
	// 按住 Option 为复制，拖到另一个输入框也是复制。
	drag_modifiers = SDL_KMOD_LALT;
#ifndef SDL_PLATFORM_APPLE
	drag_modifiers = SDL_KMOD_LCTRL;
#endif
	drag_text(&root, view, 5, view, 0, 160);
	drag_modifiers = SDL_KMOD_NONE;
	SDL_SetModState(SDL_KMOD_NONE);
	assert(SDL_strcmp(text_view_get_text(view), "two one two three") == 0 && has_selected(view, 0, 4));
	drag_text(&root, view, 1, other, 2, 160);
	assert(SDL_strcmp(text_view_get_text(other), "ottwo her") == 0 && SDL_strcmp(text_view_get_text(view), "two one two three") == 0 && has_selected(other, 2, 6) && other->base.is_first_responder);
	// 样式随着移动，另一个输入框不允许样式时只有文字。不能修改的输入框不接收。
	text_view_set_text(view, "abc def");
	text_view_select(view, 0, 2);
	text_view_add_style(view, (TextStyle){TEXT_WEIGHT, .weight = FONT_WEIGHT_BOLD});
	drag_text(&root, view, 0, view, 5, 160);
	assert(SDL_strcmp(text_view_get_text(view), "c dabef") == 0 && is_bold(view, 3) && is_bold(view, 4) && !is_bold(view, 2) && !is_bold(view, 5));
	text_view_set_text(other, "xy");
	drag_text(&root, view, 3, other, 1, 160);
	assert(SDL_strcmp(text_view_get_text(other), "xaby") == 0 && !is_bold(other, 1));
	other->allows_editing_attributes = true;
	text_view_set_text(other, "xy");
	drag_text(&root, view, 3, other, 1, 160);
	assert(SDL_strcmp(text_view_get_text(other), "xaby") == 0 && is_bold(other, 1) && is_bold(other, 2) && !is_bold(other, 3));
	text_view_set_editable(other, false);
	drag_text(&root, view, 3, other, 1, 160);
	assert(SDL_strcmp(text_view_get_text(other), "xaby") == 0);
	// 表格中的文字移出来之后，格子还在。
	AttributedText *text = create_table_text(true, 0);
	text_view_set_attributed_text(view, text);
	attributed_text_destroy(text);
	view_layout(&root);
	text_view_select(view, 7, 20);
	drag_text(&root, view, 7, view, 2, 160);
	assert(SDL_strncmp(text_view_get_text(view), "be\na\nsecond colu\nfore\n", 22) == 0);
	assert(text_layout_manager_has_tables(view->manager));
	view_send_command(&root, COMMAND_UNDO);
	assert(SDL_strncmp(text_view_get_text(view), "before\na\nsecond column", 22) == 0);
	view_destroy(&root);
	printf("PASS: %s\n", __func__);
}
