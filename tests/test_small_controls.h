#pragma once
#include "Controls/BrowserView.h"
#include "Controls/LevelIndicator.h"
#include "Controls/PathControl.h"
#include "Controls/TokenField.h"
#include "test_accessibility.h"

static struct { int count, index; double value; void *item; } small_calls;

static void SDLCALL note_level(LevelIndicator *indicator) {
	small_calls.count++;
	small_calls.value = indicator->value;
}

static void test_level_indicator(void) {
	View root;
	init_box(&root, 200, 100);
	root.axis = AXIS_VERTICAL;
	LevelIndicator *bar = level_indicator_create(LEVEL_INDICATOR_STYLE_CONTINUOUS_CAPACITY), *stars = level_indicator_create(LEVEL_INDICATOR_STYLE_RATING);
	view_add_subview(&root, level_indicator_as_view(bar));
	view_add_subview(&root, level_indicator_as_view(stars));
	view_release(level_indicator_as_view(bar));
	view_release(level_indicator_as_view(stars));
	view_layout(&root);
	assert(bar->base.width == 200 && bar->base.height == 16 && stars->base.width == 60 && stars->base.height == 12);
	level_indicator_set_value(bar, 9);
	assert(bar->value == 5);
	// 放进横着排列的一行时占据剩下的宽度。
	View *row = view_create();
	LevelIndicator *inner = level_indicator_create(LEVEL_INDICATOR_STYLE_DISCRETE_CAPACITY);
	row->axis = AXIS_HORIZONTAL;
	row->sizing_rule_horizontal = SIZING_RULE_GROW;
	view_add_subview(row, level_indicator_as_view(inner));
	view_add_subview(&root, row);
	view_release(level_indicator_as_view(inner));
	view_release(row);
	view_layout(&root);
	assert(inner->base.width == 200);
	// 默认不能修改。
	SDL_zero(small_calls);
	stars->on_change = bar->on_change = note_level;
	press_times(&root, stars->base.x + 30, stars->base.y + 6, 1);
	release_held(&root, stars->base.x + 30, stars->base.y + 6);
	assert(!small_calls.count);
	// 点到第三颗，拖到第五颗，再点第五颗清空。
	level_indicator_set_editable(stars, true);
	press_times(&root, stars->base.x + 30, stars->base.y + 6, 1);
	assert(small_calls.value == 3);
	drag_held(&root, stars->base.x + 55, stars->base.y + 6);
	release_held(&root, stars->base.x + 55, stars->base.y + 6);
	assert(small_calls.value == 5 && small_calls.count == 2);
	press_times(&root, stars->base.x + 55, stars->base.y + 6, 1);
	release_held(&root, stars->base.x + 55, stars->base.y + 6);
	assert(stars->value == 0);
	view_become_first_responder(&stars->base);
	stars->base.focus_rule = FOCUS_ALWAYS;
	view_become_first_responder(&stars->base);
	send_key(&root, SDLK_RIGHT, 0, false);
	assert(stars->value == 1);
	view_destroy(&root);
	printf("PASS: %s\n", __func__);
}

static void SDLCALL note_path(PathControl *control, int index) {
	(void)control;
	small_calls.count++;
	small_calls.index = index;
}

static void test_path_control(void) {
	View root;
	init_box(&root, 400, 60);
	PathControl *path = path_control_create();
	view_add_subview(&root, path_control_as_view(path));
	view_release(path_control_as_view(path));
	assert(path_control_set_path(path, "/Users/me//Documents/") && path->item_count == 3 && SDL_strcmp(path_control_get_title(path, 2), "Documents") == 0 && !path_control_get_title(path, 3));
	char *copied = path_control_copy_path(path, 1);
	assert(SDL_strcmp(copied, "/Users/me") == 0);
	SDL_free(copied);
	view_layout(&root);
	const View *first = path->base.first_child, *last = path->base.last_child;
	assert(path->base.height == 22 && first->x == path->base.x + 8 && first->next_sibling->x == first->x + first->width + 15);
	SDL_zero(small_calls);
	path->on_select = note_path;
	press_times(&root, first->next_sibling->x + 4, 10, 1);
	release_held(&root, first->next_sibling->x + 4, 10);
	assert(small_calls.count == 1 && small_calls.index == 1 && path->pressed == -1);
	// 变窄时先缩短前面的，最后一层保持完整。
	const float full = last->width;
	root.width = 130;
	view_set_needs_layout(&root);
	view_layout(&root);
	assert(last->width == full && first->width < 20 && last->x + last->width <= path->base.x + path->base.width - 7);
	path_control_set_path(path, "相对/位置");
	copied = path_control_copy_path(path, 1);
	assert(SDL_strcmp(copied, "相对/位置") == 0);
	SDL_free(copied);
	view_destroy(&root);
	printf("PASS: %s\n", __func__);
}

// item 为编号：0 表示最外层，n 的子项为 n × 10 + 1 到 n × 10 + 3，三位数没有子项。
static int SDLCALL count_numbers(BrowserView *browser, void *item) {
	(void)browser;
	return (intptr_t)item < 100 ? 3 : 0;
}

static void *SDLCALL get_number(BrowserView *browser, void *item, int index) {
	(void)browser;
	return (void *)((intptr_t)item * 10 + index + 1);
}

static const char *SDLCALL get_number_title(BrowserView *browser, void *item) {
	(void)browser;
	static char text[16];
	SDL_snprintf(text, sizeof text, "项 %d", (int)(intptr_t)item);
	return text;
}

static void SDLCALL note_number(BrowserView *browser, void *item) {
	(void)browser;
	small_calls.count++;
	small_calls.item = item;
}

static void test_browser_view(void) {
	Renderer *r = create_offscreen();
	if (!r) {
		printf("SKIP: %s，没有可用的显卡\n", __func__);
		return;
	}
	View root;
	init_box(&root, 430, 200);
	BrowserView *browser = browser_view_create();
	browser->child_count = count_numbers;
	browser->child_at = get_number;
	browser->title_for_item = get_number_title;
	browser->on_select = note_number;
	view_add_subview(&root, browser_view_as_view(browser));
	view_release(browser_view_as_view(browser));
	browser_view_reload(browser);
	assert(refresh_table(&root, r));
	assert(browser->column_count == 1 && !browser_view_get_selected_item(browser));
	// 点第二行，出现第二栏。每一栏一样宽。
	SDL_zero(small_calls);
	press_times(&root, 20, 24 + 12, 1);
	release_held(&root, 20, 24 + 12);
	assert(small_calls.count == 1 && (intptr_t)small_calls.item == 2 && browser->column_count == 2);
	assert(refresh_table(&root, r));
	// 右方向键进入下一栏并选中第一项，左方向键回来。
	send_key(&root, SDLK_RIGHT, 0, false);
	assert((intptr_t)small_calls.item == 21 && browser->column_count == 3 && (intptr_t)browser_view_get_item(browser, 0) == 2);
	assert(refresh_table(&root, r));
	send_key(&root, SDLK_RIGHT, 0, false);
	assert((intptr_t)small_calls.item == 211 && browser->column_count == 3); // 没有子项，不再增加
	send_key(&root, SDLK_DOWN, 0, false);
	assert((intptr_t)small_calls.item == 212);
	send_key(&root, SDLK_LEFT, 0, false);
	assert((intptr_t)small_calls.item == 21 && browser->column_count == 3 && !browser_view_get_item(browser, 2));
	// 由程序选择，不调用 on_select。
	small_calls.count = 0;
	void *const items[] = {(void *)3, (void *)32, (void *)323}, *const missing[] = {(void *)1, (void *)99};
	assert(browser_view_select_path(browser, items, 3) && browser->column_count == 3 && (intptr_t)browser_view_get_selected_item(browser) == 323 && !small_calls.count);
	assert(!browser_view_select_path(browser, missing, 2) && browser->column_count == 2);
	browser_view_reload_column(browser, 0);
	assert(browser->column_count == 1 && !browser_view_get_selected_item(browser));
	view_destroy(&root);
	destroy_offscreen(r);
	printf("PASS: %s\n", __func__);
}

static void SDLCALL note_tokens(TokenField *field) {
	(void)field;
	small_calls.count++;
}

static bool SDLCALL refuse_short(TokenField *field, const char *token) {
	(void)field;
	return SDL_strlen(token) > 1;
}

static bool tokens_are(TokenField *field, const char *expected) {
	char text[256] = "";
	for (int i = 0; i < token_field_get_count(field); i++) {
		SDL_strlcat(text, token_field_get_token(field, i), sizeof text);
		SDL_strlcat(text, "|", sizeof text);
	}
	const bool same = SDL_strcmp(text, expected) == 0;
	if (!same) fprintf(stderr, "  得到 %s\n", text);
	return same;
}

static void test_token_field(void) {
	View root;
	init_box(&root, 300, 200);
	root.axis = AXIS_VERTICAL;
	TokenField *field = token_field_create();
	View *base = token_field_as_view(field);
	view_add_subview(&root, base);
	view_release(base);
	assert(token_field_set_tokens(field, (const char *const[]){"工作", "重要"}, 2));
	view_layout(&root);
	assert(base->height == 24 && tokens_are(field, "工作|重要|") && text_view_get_length(&field->text) == 6);
	view_become_first_responder(base);
	text_view_select(&field->text, 6, 6);
	SDL_zero(small_calls);
	field->on_change = note_tokens;
	// 逗号和回车结束一个标签，全角的逗号也可以。
	type_text(&root, "new tag");
	assert(tokens_are(field, "工作|重要|new tag|") && text_view_get_length(&field->text) == 13);
	type_text(&root, ",");
	assert(tokens_are(field, "工作|重要|new tag|") && text_view_get_length(&field->text) == 9);
	type_text(&root, "四");
	type_text(&root, "，");
	assert(tokens_are(field, "工作|重要|new tag|四|") && text_view_get_length(&field->text) == 12);
	type_text(&root, " five ");
	send_key(&root, SDLK_RETURN, 0, false);
	assert(tokens_are(field, "工作|重要|new tag|四|five|") && text_view_get_length(&field->text) == 15 && small_calls.count > 4);
	// 一次输入几个，以及在中间输入。
	text_view_select(&field->text, 3, 3);
	type_text(&root, "a,b,");
	assert(tokens_are(field, "工作|a|b|重要|new tag|四|five|") && text_view_get_length(&field->text) == 21);
	// 删除键一次去掉一个，撤销可以恢复。
	send_key(&root, SDLK_BACKSPACE, 0, false);
	assert(tokens_are(field, "工作|a|重要|new tag|四|five|"));
	view_send_command(&root, COMMAND_UNDO);
	assert(tokens_are(field, "工作|a|b|重要|new tag|四|five|"));
	view_layout(&root);
	assert(base->height > 24); // 放不下时换行
	// 不再输入时，剩下的文字也变成标签。不允许的仍然是文字。
	text_view_select(&field->text, 21, 21);
	type_text(&root, "last");
	view_end_editing(&root);
	assert(text_view_get_length(&field->text) == 24 && tokens_are(field, "工作|a|b|重要|new tag|四|five|last|"));
	field->should_add = refuse_short;
	token_field_set_tokens(field, NULL, 0);
	view_become_first_responder(base);
	type_text(&root, "x");
	token_field_tokenize(field);
	assert(text_view_get_length(&field->text) == 1);
	view_destroy(&root);
	printf("PASS: %s\n", __func__);
}
