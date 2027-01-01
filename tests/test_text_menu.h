#pragma once
#include "Controls/MenuSource.h"
#include "Controls/SecureTextField.h"
#include "Controls/TextEditing.h"
#include "Platform/SystemSearch.h"
#include "test_spelling.h"

// 打开 view 的右键菜单，返回提供给系统的内容。用 free_menu_text 释放。
static const TextMenuSource *open_text_menu(View *view, SDL_FPoint point, SystemTextMenu *menu) {
	const Menu *shown = view->responder->menu_for_location(view, point);
	assert(shown && shown->text_source && shown->text_source->describe(view, menu));
	return shown->text_source;
}

static void free_menu_text(SystemTextMenu *menu) {
	SDL_free((void *)menu->text);
	SDL_free((void *)menu->selections);
}

static bool menu_selects(const SystemTextMenu *menu, int index, const char *expected) {
	const SystemTextRange range = menu->selections[index];
	return SDL_strlen(expected) == range.length && SDL_strncmp(menu->text + range.start, expected, range.length) == 0;
}

static void edit_from_menu(const TextMenuSource *source, View *view, size_t start, size_t length, const char *text) {
	SystemTextEdit edit = {{start, length}, (char *)text};
	SystemTextRange selection = {start, SDL_strlen(text)};
	source->perform(view, SYSTEM_TEXT_ACTION_EDIT, &(SystemTextChanges){&edit, &selection, 1, 1});
}

static bool SDLCALL refuse_change(TextView *view, size_t start, size_t end, const char *text) {
	(void)view, (void)start, (void)end, (void)text;
	return false;
}

static CommandState validate_search(const View *view) {
	return view->responder->validate_command((View *)view, COMMAND_SEARCH_WEB, NULL);
}

static void test_text_menu_fields(void) {
	View root;
	init_box(&root, 400, 100);
	root.axis = AXIS_VERTICAL;
	TextField *field = text_field_create("hello world");
	SecureTextField *secure = secure_text_field_create();
	text_field_set_text(&secure->field, "secret");
	View *const views[] = {text_field_as_view(field), secure_text_field_as_view(secure)};
	for (int i = 0; i < 2; i++) view_add_subview(&root, views[i]), view_release(views[i]);
	view_layout(&root);
	SystemTextMenu menu;
	// 右键选中一个词，修改之后仍然选中，只需要撤销一次。
	const TextMenuSource *source = open_text_menu(views[0], (SDL_FPoint){views[0]->x + 15, views[0]->y + 10}, &menu);
	assert(menu_selects(&menu, 0, "hello") && menu.editable && !(menu.supported & 1u << SYSTEM_TEXT_ACTION_TOGGLE_SPELLING) && menu.actions & 1u << SYSTEM_TEXT_ACTION_COPY && validate_search(views[0]) == COMMAND_ENABLED);
	free_menu_text(&menu);
	edit_from_menu(source, views[0], 0, 5, "HELLO");
	assert(SDL_strcmp(field->text, "HELLO world") == 0 && field->anchor == 0 && field->caret == 5);
	assert(view_send_command(&root, COMMAND_UNDO) && SDL_strcmp(field->text, "hello world") == 0);
	edit_from_menu(source, views[0], 9, 50, "x"); // 内容已经改变，超出范围
	assert(SDL_strcmp(field->text, "hello world") == 0);
	text_field_select(field, 5, 6); // 只有空格时不能搜索
	assert(validate_search(views[0]) == COMMAND_DISABLED);
	// 不把密码交给系统，也不能搜索。
	source = open_text_menu(views[1], (SDL_FPoint){views[1]->x + 15, views[1]->y + 10}, &menu);
	assert(!menu.text && !(menu.actions & (1u << SYSTEM_TEXT_ACTION_COPY | 1u << SYSTEM_TEXT_ACTION_CUT)) && validate_search(views[1]) == COMMAND_DISABLED);
	free_menu_text(&menu);
	edit_from_menu(source, views[1], 0, 6, "SECRET");
	assert(SDL_strcmp(secure->field.text, "secret") == 0);
	source->perform(views[1], SYSTEM_TEXT_ACTION_DELETE, &(SystemTextChanges){0});
	assert(!*secure->field.text);
	// 搜索一项显示搜索引擎的名称，没有选中时在右键菜单中隐藏。
	Menu *edit = text_get_edit_menu(NULL);
	text_field_select(field, 0, 5);
	menu_update(edit, views[0], true);
	assert(SDL_strstr(menu_item_get_title(edit->first_item), system_search_get_provider()) && !edit->first_item->hidden);
	text_field_select(field, 3, 3);
	menu_update(edit, views[0], true);
	assert(edit->first_item->hidden);
	view_destroy(&root);
	printf("PASS: %s\n", __func__);
}

static void test_text_menu(void) {
	View root;
	init_box(&root, 400, 300);
	TextView *view = add_text_view(&root, "first line\nsecond stra\xC3\x9F" "e pie\nlast");
	view->allows_editing_attributes = true;
	SystemTextMenu menu;
	view_layout(&root);
	// 只有选中的段落，位置从这一段算起。
	const TextMenuSource *source = open_text_menu(&view->base, get_character_point(view, 13), &menu);
	assert(menu_selects(&menu, 0, "second") && SDL_strncmp(menu.text, "second", 6) == 0 && menu.supported & 1u << SYSTEM_TEXT_ACTION_TOGGLE_SPELLING && !menu.checked && !menu.misspelled);
	free_menu_text(&menu);
	// 字数不变时保留每个字的样式，包括跨段落的。
	text_view_select(view, 6, 15);
	text_view_add_style(view, (TextStyle){TEXT_WEIGHT, .weight = FONT_WEIGHT_BOLD});
	text_view_select(view, 2, 17);
	source->describe(&view->base, &menu);
	assert(menu.selections[0].start == 2 && menu.selections[0].length == 15);
	free_menu_text(&menu);
	text_calls.changes = 0;
	edit_from_menu(source, &view->base, 0, 17, "FIRST LINE\nSECOND");
	assert(SDL_strncmp(text_view_get_text(view), "FIRST LINE\nSECOND stra", 22) == 0 && text_calls.changes == 1 && has_selected(view, 0, 17));
	assert(!is_bold(view, 2) && is_bold(view, 7) && is_bold(view, 12) && !is_bold(view, 16));
	view_send_command(&root, COMMAND_UNDO);
	assert(SDL_strncmp(text_view_get_text(view), "first line\nsecond stra", 22) == 0 && is_bold(view, 7) && !is_bold(view, 2));
	// 长度改变：ß 变成 SS。
	text_view_select(view, 18, 25);
	source->describe(&view->base, &menu);
	assert(menu_selects(&menu, 0, "stra\xC3\x9F" "e"));
	free_menu_text(&menu);
	edit_from_menu(source, &view->base, 7, 7, "STRASSE");
	assert(SDL_strcmp(text_view_get_text(view), "first line\nsecond STRASSE pie\nlast") == 0 && has_selected(view, 18, 25));
	// 几处选中依次修改，只需要撤销一次。
	text_view_set_text(view, "one two three");
	const TextSelection both[] = {{.anchor = 0, .caret = 3}, {.anchor = 8, .caret = 13}};
	text_view_set_selections(view, both, 2);
	source->describe(&view->base, &menu);
	assert(menu.selection_count == 2 && menu_selects(&menu, 0, "one") && menu_selects(&menu, 1, "three"));
	free_menu_text(&menu);
	SystemTextEdit edits[] = {{{0, 3}, "ONES"}, {{9, 5}, "THREE"}};
	SystemTextRange selected[] = {{0, 4}, {9, 5}};
	source->perform(&view->base, SYSTEM_TEXT_ACTION_EDIT, &(SystemTextChanges){edits, selected, 2, 2});
	assert(SDL_strcmp(text_view_get_text(view), "ONES two THREE") == 0 && view->selection_count == 2);
	view_send_command(&root, COMMAND_UNDO);
	assert(SDL_strcmp(text_view_get_text(view), "one two three") == 0);
	// 应用拒绝、超出范围和只读时不改变。
	text_view_select(view, 0, 3);
	source->describe(&view->base, &menu);
	free_menu_text(&menu);
	view->should_change = refuse_change;
	edit_from_menu(source, &view->base, 0, 3, "ONE");
	view->should_change = NULL;
	edit_from_menu(source, &view->base, 10, 30, "x");
	text_view_set_editable(view, false);
	edit_from_menu(source, &view->base, 0, 3, "ONE");
	assert(SDL_strcmp(text_view_get_text(view), "one two three") == 0);
	text_view_set_editable(view, true);
	source->perform(&view->base, SYSTEM_TEXT_ACTION_TOGGLE_SPELLING, &(SystemTextChanges){0});
	assert(view->checks_spelling);
	text_view_set_checks_spelling(view, false);
	// 没有选中时为全部文字。
	text_view_select(view, 5, 5);
	source->describe(&view->base, &menu);
	assert(SDL_strcmp(menu.text, "one two three") == 0 && menu.selections[0].start == 5 && !menu.selections[0].length);
	free_menu_text(&menu);
	view_destroy(&root);
	printf("PASS: %s\n", __func__);
	test_text_menu_fields();
}
