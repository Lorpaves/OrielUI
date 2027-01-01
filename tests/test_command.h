#pragma once
#include "test_system_menu.h"

// 记录询问和执行的顺序，如 "i?" 表示询问 inner，"o!" 表示 outer 执行。
static char command_calls[32];
static CommandState inner_state, outer_state;
static const View *command_inner;

static CommandState SDLCALL validate_test_command(View *view, Command command, MenuItem *item) {
	(void)item;
	if (command != COMMAND_COPY) return COMMAND_UNHANDLED;
	bool inner = view == command_inner;
	CommandState state = inner ? inner_state : outer_state;
	if (state != COMMAND_UNHANDLED) SDL_strlcat(command_calls, inner ? "i?" : "o?", sizeof command_calls);
	return state;
}

static void SDLCALL perform_test_command(View *view, Command command) {
	assert(command == COMMAND_COPY);
	SDL_strlcat(command_calls, view == command_inner ? "i!" : "o!", sizeof command_calls);
}

static bool SDLCALL can_focus(const View *view) {
	(void)view;
	return true;
}

static bool commands_are(const char *expected) {
	bool same = SDL_strcmp(command_calls, expected) == 0;
	if (!same) printf("收到 %s，应为 %s\n", command_calls, expected);
	*command_calls = '\0';
	return same;
}

// 顺序由 NSApplication 的 targetForAction: 和 NSMenu 的 update 得到。
static void test_command_routing(void) {
	static const ViewResponder responder = {.validate_command = validate_test_command, .perform_command = perform_test_command, .can_become_first_responder = can_focus};
	View root, outer, inner, other;
	View *views[] = {&root, &outer, &inner, &other};
	for (int i = 0; i < 4; i++) init_box(views[i], 300 - (float)i * 60, 300 - (float)i * 60);
	outer.responder = inner.responder = &responder;
	inner.focus_rule = other.focus_rule = FOCUS_ALWAYS;
	command_inner = &inner;
	view_add_subview(&root, &outer);
	view_add_subview(&outer, &inner);
	view_add_subview(&outer, &other);
	view_layout(&root);
	Menu *menu = menu_create();
	MenuItem *item = menu_add_command(menu, "copy", COMMAND_COPY, SDLK_C), *paste = menu_add_command(menu, "paste", COMMAND_PASTE, SDLK_V);
	menu_set_main_menu(menu);

	// 第一个响应的视图决定是否可用，不可用时不再询问外层。
	const struct { CommandState inner, outer; const char *calls; } cases[] = {
		{COMMAND_DISABLED, COMMAND_ENABLED, "i?"}, {COMMAND_ENABLED, COMMAND_DISABLED, "i?i?i!"}, {COMMAND_UNHANDLED, COMMAND_ENABLED, "o?o?o!"},
		{COMMAND_UNHANDLED, COMMAND_DISABLED, "o?"}, {COMMAND_UNHANDLED, COMMAND_UNHANDLED, ""}
	};
	view_become_first_responder(&inner);
	for (int i = 0; i < 5; i++) {
		inner_state = cases[i].inner;
		outer_state = cases[i].outer;
		send_shortcut(&root, SDLK_C, SDL_SCANCODE_C, TEST_COMMAND, false);
		assert(commands_are(cases[i].calls) && item->enabled == (SDL_strlen(cases[i].calls) > 2) && !paste->enabled);
	}

	inner_state = COMMAND_ENABLED;
	outer_state = COMMAND_ENABLED;
	assert(view_send_command(&other, COMMAND_COPY) && commands_are("i?i!")); // 从第一响应者开始，与 view 在哪里无关
	assert(!view_send_command(&root, COMMAND_PASTE) && !view_send_command(NULL, COMMAND_COPY));
	inner_state = COMMAND_DISABLED;
	assert(!view_send_command(&root, COMMAND_COPY) && commands_are("i?"));
	view_become_first_responder(&other);
	assert(view_send_command(&root, COMMAND_COPY) && commands_are("o?o!"));
	view_end_editing(&root);
	assert(!view_send_command(&root, COMMAND_COPY) && commands_are("")); // 没有第一响应者时只询问最外层
	CommandState state;
	assert(view_find_command_target(&inner, COMMAND_COPY, NULL, &state) == &inner && state == COMMAND_DISABLED && commands_are("i?"));
	assert(!view_find_command_target(&inner, COMMAND_PASTE, NULL, &state) && state == COMMAND_UNHANDLED);

	// 右键菜单从点击的视图开始，按钮弹出的从第一响应者开始。
	inner_state = COMMAND_ENABLED;
	view_become_first_responder(&other);
	Menu *context = inner.menu = menu_create();
	menu_add_command(context, "copy", COMMAND_COPY, 0);
	menu_right_click(&root, inner.x + 5, inner.y + 5);
	assert(context->is_open && context->is_context && context->first_item->enabled);
	menu_key(&root, SDLK_DOWN, 0);
	menu_key(&root, SDLK_RETURN, 0);
	assert(!context->is_open && commands_are("i?i?i!"));
	menu_pop_up(context, &inner, (SDL_FPoint){inner.x, inner.y});
	menu_key(&root, SDLK_DOWN, 0);
	menu_key(&root, SDLK_RETURN, 0);
	assert(!context->is_context && commands_are("o?o?o!"));
	menu_right_click(&root, inner.x + 5, inner.y + 5);
	menu_key(&root, SDLK_DOWN, 0);
	view_remove_from_superview(&inner); // 菜单打开时移除，改为从最外层开始
	*command_calls = '\0';
	menu_key(&root, SDLK_RETURN, 0);
	assert(commands_are(""));

	menu_destroy(menu);
	menu_destroy(context);
	view_destroy(&inner);
	view_destroy(&root);
	printf("PASS: %s\n", __func__);
}

static bool edit_items_are(View *root, Menu *edit, const char *expected) {
	char states[16] = "";
	send_shortcut(root, SDLK_F9, SDL_SCANCODE_F9, TEST_COMMAND, false); // 查找快捷键时更新
	for (const MenuItem *item = edit->first_item; item; item = item->next) {
		if (!item->is_separator) SDL_strlcat(states, item->enabled ? "1" : "0", sizeof states);
	}
	bool same = SDL_strcmp(states, expected) == 0;
	if (!same) printf("可用的命令 %s，应为 %s\n", states, expected);
	return same;
}

// 依次为撤销、重做、剪切、拷贝、粘贴、粘贴并匹配样式、删除、全选，期望的结果由 NSTextView 得到。
static void test_edit_menu(void) {
	// 使用虚拟的视频驱动，不会改变系统剪贴板。
	bool started = !SDL_WasInit(SDL_INIT_VIDEO);
	if (started) {
		SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "dummy");
		started = SDL_InitSubSystem(SDL_INIT_VIDEO) && SDL_strcmp(SDL_GetCurrentVideoDriver(), "dummy") == 0;
		SDL_ResetHint(SDL_HINT_VIDEO_DRIVER);
	}
	View root;
	TextField field;
	TableView table;
	init_box(&root, 400, 300);
	text_field_init(&field, "");
	view_add_subview(&root, &field.base);
	table_view_init(&table);
	table.row_count = count_five;
	table.cell_for_row = create_plain_cell;
	table.row_height = 30;
	table.base.sizing_rule_horizontal = table.base.sizing_rule_vertical = SIZING_RULE_FIXED;
	table.base.width = table.base.height = 150;
	view_add_subview(&root, &table.base);
	view_layout(&root);
	Menu *menu = menu_create(), *edit = menu_create_edit_menu();
	menu_add_item(menu, "edit", NULL, 0)->submenu = edit;
	menu_set_main_menu(menu);

	assert(edit_items_are(&root, edit, "00000000")); // 没有正在使用的控件
	view_become_first_responder(&field.base);
	assert(edit_items_are(&root, edit, "00000001")); // 内容为空也可以全选
	view_send_text(&root, "hello");
	assert(edit_items_are(&root, edit, "10000001"));
	text_field_select(&field, 0, 3);
	assert(edit_items_are(&root, edit, "10110011"));
	assert(view_send_command(&root, COMMAND_DELETE) && SDL_strcmp(field.text, "lo") == 0);
	send_shortcut(&root, SDLK_Z, SDL_SCANCODE_Z, TEST_COMMAND, false);
	assert(SDL_strcmp(field.text, "hello") == 0 && edit_items_are(&root, edit, "11110011"));
#ifndef SDL_PLATFORM_WINDOWS
	send_shortcut(&root, SDLK_Z, SDL_SCANCODE_Z, TEST_COMMAND | SDL_KMOD_LSHIFT, false);
	assert(SDL_strcmp(field.text, "lo") == 0);
#endif
	if (started) {
		send_shortcut(&root, SDLK_A, SDL_SCANCODE_A, TEST_COMMAND, false);
		assert(view_send_command(&root, COMMAND_CUT) && !*field.text);
		assert(edit_items_are(&root, edit, "10001101"));
		send_shortcut(&root, SDLK_V, SDL_SCANCODE_V, TEST_COMMAND, false);
		assert(*field.text && SDL_strstr("hello", field.text));
	}

	// 表格只有允许多选时才能全选。
	view_become_first_responder(&table.base);
	assert(edit_items_are(&root, edit, "00000000"));
	table.allows_multiple_selection = true;
	assert(edit_items_are(&root, edit, "00000001"));
	send_shortcut(&root, SDLK_A, SDL_SCANCODE_A, TEST_COMMAND, false);
	assert(table_view_get_selected_count(&table) == 5);

	menu_destroy(menu);
	view_destroy(&root);
	if (started) SDL_QuitSubSystem(SDL_INIT_VIDEO);
	printf("PASS: %s\n", __func__);
}
