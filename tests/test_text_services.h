#pragma once
#include "Controls/MenuSource.h"
#include "Controls/SecureTextField.h"
#include "Controls/TextEditing.h"
#include "Controls/TextService.h"
#include "Platform/SystemTextService.h"
#include "test_spelling.h"

// 弹出之前更新菜单，写出看得见的各项，分隔线为 |。
static const char *describe_menu(View *view, Menu *menu) {
	static char text[1024];
	*text = 0;
	menu_update(menu, view, true);
	for (const MenuItem *item = menu->first_item; item; item = item->next) {
		if (item->hidden) continue;
		SDL_strlcat(text, item->is_separator ? "|" : menu_item_get_title(item), sizeof text);
		if (!item->is_separator) SDL_strlcat(text, item->enabled ? "+ " : "- ", sizeof text);
	}
	return text;
}

static CommandState validate_field(TextField *field, Command command) {
	return field->base.responder->validate_command(&field->base, command, NULL);
}

static const char *get_service_title(const char *selected) {
	static MenuItem *item;
	if (!item) item = menu_add_command(menu_create(), "", COMMAND_LOOK_UP, 0);
	item->menu->is_context = true;
	const CommandState state = text_service_validate(COMMAND_LOOK_UP, selected, true, item);
	assert(item->hidden == (state != COMMAND_ENABLED));
	return item->hidden ? "" : menu_item_get_title(item);
}

static bool title_has(const char *selected, const char *excerpt) {
	char quoted[300];
	SDL_snprintf(quoted, sizeof quoted, "“%s”", excerpt);
	const char *title = get_service_title(selected);
	if (!SDL_strstr(title, quoted)) fprintf(stderr, "  得到 %s\n", title);
	return SDL_strstr(title, quoted);
}

static void test_text_services(void) {
	SDL_SetHint(SDL_HINT_MAC_BACKGROUND_APP, "1");
	const bool ready = SDL_InitSubSystem(SDL_INIT_VIDEO);
	View root;
	init_box(&root, 400, 300);
	root.axis = AXIS_VERTICAL;
	TextField *field = text_field_create("hello world");
	SecureTextField *secure = secure_text_field_create();
	text_field_set_text(&secure->field, "secret");
	View *const views[] = {text_field_as_view(field), secure_text_field_as_view(secure)};
	for (int i = 0; i < 2; i++) view_add_subview(&root, views[i]), view_release(views[i]);
	TextView *view = add_text_view(&root, "one two\nthree");
	view_layout(&root);
	Menu *menu = text_get_edit_menu();

	// 没有选中时只有共享，共享全部文字。搜索三个平台都有。
	text_field_select(field, 0, 0);
	describe_menu(&field->base, menu);
	assert(menu->first_item->hidden && validate_field(field, COMMAND_SEARCH_WEB) == COMMAND_DISABLED);
	text_field_select(field, 0, 5);
	const char *text = describe_menu(&field->base, menu);
	assert(SDL_strstr(text, system_text_service_get_search_provider()) && validate_field(field, COMMAND_SEARCH_WEB) == COMMAND_ENABLED);
	assert(SDL_strstr(text, "hello") || !system_text_service_is_available(SYSTEM_TEXT_LOOK_UP, "hello"));
	text_field_select(field, 5, 6); // 只有空格
	assert(validate_field(field, COMMAND_SEARCH_WEB) == COMMAND_DISABLED);
	// 密码不能查询、搜索和共享。
	text_field_select(&secure->field, 0, 6);
	assert(views[1]->responder->menu_for_location(views[1], (SDL_FPoint){views[1]->x + 20, views[1]->y + 8}) == text_get_secure_edit_menu() && text_get_secure_edit_menu() != menu);
	for (Command command = COMMAND_LOOK_UP; command <= COMMAND_SHARE; command++) assert(validate_field(&secure->field, command) == COMMAND_DISABLED);
	// 多行输入框，很长时只读取开头。
	text_view_select(view, 4, 7);
	text = describe_menu(&view->base, menu);
	assert(SDL_strstr(text, "two") || !system_text_service_is_available(SYSTEM_TEXT_LOOK_UP, "two"));
	char *large = SDL_malloc(30001);
	for (int i = 0; i < 10000; i++) SDL_memcpy(large + i * 3, "字", 3);
	large[30000] = 0;
	text_view_set_text(view, large);
	SDL_free(large);
	text_view_select(view, 0, 30000);
	assert(validate_command_for(view, COMMAND_SEARCH_WEB) == COMMAND_ENABLED);

	// 标题中空白合并，太长时在词的边界截断，与 NSTextView 相同。
	if (system_text_service_is_available(SYSTEM_TEXT_LOOK_UP, "hello")) {
		assert(title_has("  hello \n world ", "hello world") && title_has("你好", "你好") && title_has("👍", "👍"));
		assert(title_has("The quick brown fox jumps over the lazy dog and then keeps running", "The quick brown fox jumps over…"));
		assert(title_has("The quick brown fox jumps overflowing the lazy dog", "The quick brown fox jumps…"));
		assert(title_has("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa", "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaa…"));
		assert(!*get_service_title(" \n\t") && !*get_service_title(NULL) && !*get_service_title("\xEF\xBF\xBC"));
	}
	view_destroy(&root);
	if (ready) SDL_QuitSubSystem(SDL_INIT_VIDEO);
	SDL_ResetHint(SDL_HINT_MAC_BACKGROUND_APP);
	printf("PASS: %s\n", __func__);
}
