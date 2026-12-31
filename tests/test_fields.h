#pragma once
#include "Controls/ComboBox.h"
#include "Controls/SearchField.h"
#include "Controls/SecureTextField.h"
#include "Controls/Stepper.h"
#include "test_buttons.h"

// 时间从 1 秒开始，每次调用经过 milliseconds。
static Uint64 field_time;

static Uint64 advance_fields(View *root, int milliseconds) {
	Uint64 next;
	field_time += SDL_MS_TO_NS(milliseconds);
	view_update(root, field_time, &next);
	return next;
}

// MARK: ---步进器---
static struct { int count; double value; bool destroys; } stepped;

static void SDLCALL note_step(Stepper *stepper) {
	stepped.count++;
	stepped.value = stepper->value;
	if (stepped.destroys) view_destroy(&stepper->base);
}

// 占据 (50, 20) 到 (70, 44)。
static void init_stepper(View *root, Stepper *stepper) {
	init_box(root, 200, 200);
	root->padding = (EdgeInset){.top = 20, .left = 50};
	stepper_init(stepper);
	stepper->on_change = note_step;
	view_add_subview(root, &stepper->base);
	view_layout(root);
	SDL_zero(stepped);
	field_time = SDL_NS_PER_SECOND;
	advance_fields(root, 0);
}

// 期望的结果由 NSStepper 得到。
static void test_stepper(void) {
	View root;
	Stepper stepper;
	init_stepper(&root, &stepper);
	const Size sizes[] = {[CONTROL_SIZE_REGULAR] = {20, 24}, [CONTROL_SIZE_SMALL] = {17, 20}, [CONTROL_SIZE_MINI] = {13, 16}, [CONTROL_SIZE_LARGE] = {23, 28}, [CONTROL_SIZE_EXTRA_LARGE] = {30, 36}};
	for (int i = CONTROL_SIZE_COUNT - 1; i >= 0; i--) {
		stepper_set_control_size(&stepper, (ControlSize)i);
		view_layout(&root);
		assert(stepper.base.width == sizes[i].width && stepper.base.height == sizes[i].height);
	}
	const struct { double value, increment, min, max; bool wraps, down; double expected; } steps[] = {
		{58, 5, 0, 59, true, false, 0}, {2, 5, 0, 59, true, true, 59}, {59, 5, 0, 59, true, false, 0}, {58, 5, 0, 59, false, false, 59},
		{2, 5, 0, 59, false, true, 0}, {57.5, 1, 0, 59, true, false, 58.5}, {1, 5, 1, 3, true, false, 1}, {59, 1, 0, 59, false, false, 59}
	};
	for (size_t i = 0; i < SDL_arraysize(steps); i++) {
		stepper.min_value = steps[i].min;
		stepper.max_value = steps[i].max;
		stepper.increment = steps[i].increment;
		stepper.value_wraps = steps[i].wraps;
		stepper_set_value(&stepper, steps[i].value);
		stepped.count = 0;
		float y = steps[i].down ? 40 : 25;
		send_mouse(&root, SDL_EVENT_MOUSE_BUTTON_DOWN, 60, y);
		assert(stepper.value == steps[i].expected && stepped.count == 1 && stepper.pressed == steps[i].down);
		send_mouse(&root, SDL_EVENT_MOUSE_BUTTON_UP, 60, y);
		assert(stepped.count == 1 && stepper.pressed == -1);
	}

	// 按住 0.5 秒后每 0.1 秒一次，滑到另一半时反过来，滑到外面时暂停。
	stepper.min_value = 0, stepper.max_value = 59, stepper.increment = 1, stepper.value_wraps = true;
	stepper_set_value(&stepper, 10);
	send_mouse(&root, SDL_EVENT_MOUSE_BUTTON_DOWN, 60, 25);
	assert(advance_fields(&root, 10) == field_time + SDL_MS_TO_NS(500));
	advance_fields(&root, 490);
	assert(stepper.value == 11);
	advance_fields(&root, 10);
	assert(stepper.value == 12);
	advance_fields(&root, 100);
	advance_fields(&root, 50);
	assert(stepper.value == 13);
	send_mouse(&root, SDL_EVENT_MOUSE_MOTION, 60, 40);
	assert(stepper.value == 13 && stepper.pressed == 1);
	advance_fields(&root, 50);
	advance_fields(&root, 100);
	assert(stepper.value == 11);
	send_mouse(&root, SDL_EVENT_MOUSE_MOTION, 100, 40);
	advance_fields(&root, 300);
	assert(stepper.value == 11 && stepper.pressed == -1);
	send_mouse(&root, SDL_EVENT_MOUSE_BUTTON_UP, 100, 40);
	assert(stepper.value == 11 && advance_fields(&root, 500) == VIEW_UPDATE_NEVER);

	// 不连续时松开才改变，移到外面松开不改变。
	stepper.autorepeat = false;
	send_mouse(&root, SDL_EVENT_MOUSE_BUTTON_DOWN, 60, 25);
	advance_fields(&root, 800);
	assert(stepper.value == 11);
	send_mouse(&root, SDL_EVENT_MOUSE_BUTTON_UP, 60, 25);
	assert(stepper.value == 12);
	send_mouse(&root, SDL_EVENT_MOUSE_BUTTON_DOWN, 60, 25);
	send_mouse(&root, SDL_EVENT_MOUSE_BUTTON_UP, 100, 100);
	assert(stepper.value == 12);
	stepper.autorepeat = true;

	// 按键，以及关闭之后。
	stepper.base.focus_rule = FOCUS_ALWAYS;
	view_become_first_responder(&stepper.base);
	send_key(&root, SDLK_UP, 0, false);
	send_key(&root, SDLK_UP, 0, true);
	send_key(&root, SDLK_DOWN, 0, false);
	assert(stepper.value == 13);
	stepper.enabled = false;
	stepped.count = 0;
	send_key(&root, SDLK_UP, 0, false);
	send_mouse(&root, SDL_EVENT_MOUSE_BUTTON_DOWN, 60, 25);
	send_mouse(&root, SDL_EVENT_MOUSE_BUTTON_UP, 60, 25);
	assert(!stepped.count);
	view_destroy(&root);
	printf("PASS: %s\n", __func__);
}

// 按下时，以及连续改变的途中，都可以在回调中销毁。
static void test_stepper_destroy(void) {
	View root;
	Stepper unused;
	init_stepper(&root, &unused);
	view_remove_from_superview(&unused.base);
	for (int repeats = 0; repeats < 2; repeats++) {
		Stepper *stepper = stepper_create();
		View *sibling = view_create();
		stepper->on_change = note_step;
		view_add_subview(&root, &stepper->base);
		view_release(&stepper->base);
		view_add_subview(&root, sibling);
		view_release(sibling);
		view_layout(&root);
		stepped.count = 0;
		stepped.destroys = !repeats;
		send_mouse(&root, SDL_EVENT_MOUSE_BUTTON_DOWN, 60, 25);
		stepped.destroys = true;
		for (int i = 0; i < 4 && repeats; i++) advance_fields(&root, 300);
		assert(root.first_child == sibling && stepped.count == repeats + 1);
		send_mouse(&root, SDL_EVENT_MOUSE_BUTTON_UP, 60, 25);
		advance_fields(&root, 300);
		view_destroy(sibling);
	}
	view_destroy(&unused.base);
	view_destroy(&root);
	printf("PASS: %s\n", __func__);
}

static void test_stepper_draw(void) {
	Renderer *r = create_offscreen();
	if (!r) {
		printf("SKIP: %s，没有可用的显卡\n", __func__);
		return;
	}
	View root;
	Stepper stepper;
	init_stepper(&root, &stepper);
	root.background = background_color((SDL_Color){0});
	root.appearance = APPEARANCE_LIGHT;
	// 上下两半和中间的线，箭头是图片，不在 views 中。
	bool ok = view_prepare_draw(&root, r);
	assert(ok && r->view_count == 3 && r->views[0].rect[1] == 20 && r->views[0].rect[3] == 12 && r->views[1].rect[1] == 32);
	assert(r->views[2].rect[0] == 53 && r->views[2].rect[1] == 31.5f && r->views[2].rect[2] == 14 && r->views[2].rect[3] == 1);
	// 按住时多一层，没有线。
	send_mouse(&root, SDL_EVENT_MOUSE_BUTTON_DOWN, 60, 40);
	ok = view_prepare_draw(&root, r);
	assert(ok && r->view_count == 3 && r->views[2].rect[1] == 32 && is_close(r->views[2].color[3], 0.098f, 0.001f));
	send_mouse(&root, SDL_EVENT_MOUSE_BUTTON_UP, 60, 40);
	// 到头的一半更浅。
	stepper.value_wraps = false;
	stepper_set_value(&stepper, 59);
	ok = view_prepare_draw(&root, r);
	assert(ok && r->views[0].opacity == 0.5f && r->views[1].opacity == 1);
	// 最小的比布局的范围高。
	stepper_set_control_size(&stepper, CONTROL_SIZE_MINI);
	view_layout(&root);
	ok = view_prepare_draw(&root, r);
	assert(ok && r->views[0].rect[1] == 18 && r->views[0].rect[3] == 10 && r->views[1].rect[1] == 28);
	AccessibilityElement element = {0};
	stepper_set_value(&stepper, 7);
	stepper.base.view_class->get_accessibility(&stepper.base, &element);
	assert(element.role == ACCESSIBILITY_ROLE_STEPPER && element.value == 7 && element.max_value == 59 && element.enabled);
	view_destroy(&root);
	destroy_offscreen(r);
	printf("PASS: %s\n", __func__);
}

// 图标画在从 NSSearchField 和 NSComboBox 读取的位置，每个逻辑单位 2 个像素。
static void test_owned_control_strings(void) {
	char buffer[] = "临时标题";
	ComboBox *combo = combo_box_create();
	Menu *menu = menu_create();
	MenuItem *item = menu_add_item(menu, buffer, NULL, 0);
	bool added = combo_box_add_item(combo, buffer);
	bool set = text_field_set_placeholder(&combo->field, buffer);
	buffer[0] = 0;
	assert(set && added && SDL_strcmp(text_field_get_placeholder(&combo->field), "临时标题") == 0);
	assert(SDL_strcmp(menu_item_get_title(item), "临时标题") == 0);
	combo_box_select_index(combo, 0);
	combo_box_remove_all_items(combo);
	assert(SDL_strcmp(combo->field.text, "临时标题") == 0);
	menu_item_set_title(item, menu_item_get_title(item) + SDL_strlen("临时"));
	assert(SDL_strcmp(menu_item_get_title(item), "标题") == 0);
	text_field_set_placeholder(&combo->field, NULL);
	assert(!text_field_get_placeholder(&combo->field));
	menu_destroy(menu);
	view_release(combo_box_as_view(combo));
	printf("PASS: %s\n", __func__);
}

static void test_field_symbols(void) {
	Renderer *r = create_offscreen();
	if (!r) {
		printf("SKIP: %s，没有可用的显卡\n", __func__);
		return;
	}
	View root;
	init_box(&root, 100, 60);
	root.appearance = APPEARANCE_LIGHT;
	root.spacing = 12;
	SearchField *search = search_field_create();
	ComboBox *combo = combo_box_create();
	text_field_set_text(&search->field, "a");
	view_add_subview(&root, &search->base);
	view_release(&search->base);
	view_add_subview(&root, &combo->base);
	view_release(&combo->base);
	view_layout(&root);
	assert(search->base.y == 0 && combo->base.y == 36);
	SDL_Surface *surface = view_cache_display(&root, r, 2);
	// 清除按钮：圆盘半透明，正中的叉是空的。它的左边没有内容。
	const float disk = 255 * (1 - 127 / 255.0f);
	assert(surface && pixel_is(surface, 176, 14, disk, disk, disk, 255) && get_pixel(surface, 176, 24).r > 0.99f && get_pixel(surface, 150, 24).r > 0.99f);
	// 放大镜的圆圈里面是空的，左边缘有线条。
	assert(get_pixel(surface, 26, 22).r > 0.99f && get_pixel(surface, 12 + 4, 9 + 13).r < 0.7f);
	// 箭头的底色和箭头。
	assert(is_close(get_pixel(surface, 150, 72 + 10).r, 1 - 20 / 255.0f, 0.01f) && get_pixel(surface, 200 - 8 - 23, 72 + 26).r < 0.6f);
	SDL_DestroySurface(surface);
	text_field_set_text(&search->field, "");
	surface = view_cache_display(&root, r, 2);
	assert(surface && get_pixel(surface, 176, 14).r > 0.99f); // 没有内容时没有清除按钮
	SDL_DestroySurface(surface);
	view_destroy(&root);
	destroy_offscreen(r);
	printf("PASS: %s\n", __func__);
}

// MARK: ---密码框---
static void test_secure_text_field(void) {
	View root;
	SecureTextField *secure = secure_text_field_create();
	assert(secure);
	TextField *field = &secure->field;
	init_box(&root, 300, 100);
	view_add_subview(&root, &secure->base);
	view_release(&secure->base);
	view_layout(&root);
	assert(secure->base.height == 24 && secure->base.x == 0 && secure->base.width == 300);
	view_become_first_responder(&secure->base);
	type_text(&root, "ab 中😀");
	assert(SDL_strcmp(field->text, "ab 中😀") == 0 && field->caret == field->length);

	// 每个字一样宽，看不出是什么。拖动选择到第 2 个字之后。
	const float advance = 8.11f, left = 6;
	send_mouse(&root, SDL_EVENT_MOUSE_BUTTON_DOWN, left + advance * 1.1f, 12);
	send_mouse(&root, SDL_EVENT_MOUSE_MOTION, left + advance * 3.9f, 12);
	send_mouse(&root, SDL_EVENT_MOUSE_BUTTON_UP, left + advance * 3.9f, 12);
	assert(field->anchor == 1 && field->caret == 6);
	SDL_FRect rect;
	bool found = secure->base.responder->selection_anchor_rect(&secure->base, &rect);
	assert(found && is_close(rect.x, left + advance, 0.01f) && is_close(rect.w, advance * 3, 0.01f));

	// 不能拷贝和剪切，可以粘贴和删除。
	const Command commands[] = {COMMAND_COPY, COMMAND_CUT, COMMAND_DELETE, COMMAND_SELECT_ALL};
	for (int i = 0; i < 4; i++) assert(secure->base.responder->validate_command(&secure->base, commands[i], NULL) == (i < 2 ? COMMAND_DISABLED : COMMAND_ENABLED));

	// 按词移动时每次一个字。双击全选。
	text_field_select(field, field->length, field->length);
	send_key(&root, SDLK_LEFT, TEST_WORD, false);
	assert(field->caret == 6);
	send_key(&root, SDLK_LEFT, TEST_WORD, false);
	assert(field->caret == 3);
	SDL_Event click = {.button = {.type = SDL_EVENT_MOUSE_BUTTON_DOWN, .button = SDL_BUTTON_LEFT, .clicks = 2, .x = left + advance, .y = 12}};
	view_handle_event(&root, &click);
	assert(field->anchor == 0 && field->caret == field->length);
	click.button.type = SDL_EVENT_MOUSE_BUTTON_UP;
	view_handle_event(&root, &click);

	// 画成圆点：输入框的底色和边框、选中的背景，以及 5 个圆点。
	Renderer r = {0};
	root.background = background_color((SDL_Color){0});
	bool ok = view_prepare_draw(&root, &r);
	int dots = 0;
	for (Uint32 i = 0; i < r.view_count; i++) dots += is_close(r.views[i].rect[2], 5.54f, 0.01f) && is_close(r.views[i].rect[3], 5.54f, 0.01f);
	assert(ok && dots == 5 && r.text_input.wanted && r.text_input.hidden);
	AccessibilityElement element = {0};
	secure->base.view_class->get_accessibility(&secure->base, &element);
	assert(element.role == ACCESSIBILITY_ROLE_SECURE_TEXT_FIELD && !element.text);
	renderer_deinit(&r);
	view_destroy(&root);
	printf("PASS: %s\n", __func__);
}

static void test_text_field_sizes(void) {
	View root;
	TextField field;
	init_box(&root, 300, 100);
	text_field_init(&field, "abc");
	view_add_subview(&root, &field.base);
	const float heights[] = {[CONTROL_SIZE_REGULAR] = 24, [CONTROL_SIZE_SMALL] = 22, [CONTROL_SIZE_MINI] = 19, [CONTROL_SIZE_LARGE] = 24, [CONTROL_SIZE_EXTRA_LARGE] = 24};
	const float radii[] = {[CONTROL_SIZE_REGULAR] = 6, [CONTROL_SIZE_SMALL] = 5, [CONTROL_SIZE_MINI] = 4, [CONTROL_SIZE_LARGE] = 7, [CONTROL_SIZE_EXTRA_LARGE] = 9};
	for (int i = 0; i < CONTROL_SIZE_COUNT; i++) {
		text_field_set_control_size(&field, (ControlSize)i);
		view_layout(&root);
		assert(field.base.height == heights[i] && field.base.corner_radius.top_left == radii[i]); // 与字体无关
	}
	label_set_font(&field.label, 30, FONT_WEIGHT_REGULAR); // 自己改大字号时跟着变高
	view_layout(&root);
	assert(field.base.height > 30);
	view_destroy(&root);
	printf("PASS: %s\n", __func__);
}

// MARK: ---搜索框---
static struct { int count, changes; char text[32]; bool destroys; } searched;

static void SDLCALL note_search(SearchField *search) {
	searched.count++;
	SDL_strlcpy(searched.text, search->field.text, sizeof searched.text);
	if (searched.destroys) view_destroy(&search->base);
}

static void SDLCALL note_search_change(TextField *field) {
	(void)field;
	searched.changes++;
}

static bool searched_for(const char *text, int count) {
	bool same = searched.count == count && SDL_strcmp(searched.text, text) == 0;
	if (!same) printf("搜索了 %d 次，最后为“%s”\n", searched.count, searched.text);
	searched.count = 0;
	return same;
}

static SearchField *add_search_field(View *root) {
	SearchField *search = search_field_create();
	assert(search);
	search->on_search = note_search;
	search->field.on_change = note_search_change;
	view_add_subview(root, &search->base);
	view_release(&search->base);
	view_layout(root);
	view_become_first_responder(&search->base);
	SDL_zero(searched);
	return search;
}

// 期望的时间由 NSSearchField 得到。
static void test_search_field(void) {
	View root;
	init_box(&root, 200, 100);
	field_time = SDL_NS_PER_SECOND;
	SearchField *search = add_search_field(&root);
	assert(search->base.height == 24 && search->base.corner_radius.top_left == 12 && search->base.padding.left == 24 && search->base.padding.right == 24);
	const struct { const char *text; int delay; } delays[] = {{"a", 500}, {"中文", 400}, {"abc", 300}, {"abcd", 200}, {"abcdef", 200}};
	for (size_t i = 0; i < SDL_arraysize(delays); i++) {
		text_field_set_text(&search->field, "");
		type_text(&root, delays[i].text);
		assert(advance_fields(&root, 10) <= field_time + SDL_MS_TO_NS(delays[i].delay));
		advance_fields(&root, delays[i].delay - 1);
		assert(!searched.count);
		advance_fields(&root, 1);
		assert(searched_for(delays[i].text, 1));
	}
	// 接着输入时重新计时。删到空时立即搜索。
	text_field_set_text(&search->field, "");
	type_text(&root, "a");
	advance_fields(&root, 0);
	advance_fields(&root, 400);
	type_text(&root, "b");
	advance_fields(&root, 200);
	assert(!searched.count);
	send_key(&root, SDLK_BACKSPACE, 0, false);
	send_key(&root, SDLK_BACKSPACE, 0, false);
	assert(searched_for("", 1));
	advance_fields(&root, 1000);
	assert(!searched.count);

	// 回车和不再输入时立即搜索，之后不再重复。
	type_text(&root, "xy");
	send_key(&root, SDLK_RETURN, 0, false);
	advance_fields(&root, 1000);
	assert(searched_for("xy", 1));
	type_text(&root, "z");
	view_resign_first_responder(&search->base);
	advance_fields(&root, 1);
	assert(searched_for("z", 1));
	view_become_first_responder(&search->base);

	// Esc 和清除按钮，内容为空时 Esc 交给外层。
	searched.changes = 0;
	assert(send_key(&root, SDLK_ESCAPE, 0, false) && searched_for("", 1) && searched.changes == 1 && !search->field.length);
	send_key(&root, SDLK_ESCAPE, 0, false);
	assert(!searched.count);
	type_text(&root, "clear");
	send_mouse(&root, SDL_EVENT_MOUSE_BUTTON_DOWN, 188, 12);
	send_mouse(&root, SDL_EVENT_MOUSE_BUTTON_UP, 150, 50); // 移到外面松开
	assert(search->field.length == 5);
	send_mouse(&root, SDL_EVENT_MOUSE_BUTTON_DOWN, 188, 12);
	send_mouse(&root, SDL_EVENT_MOUSE_BUTTON_UP, 188, 12);
	assert(!search->field.length && searched_for("", 1) && search->base.is_first_responder);

	// 每次立即搜索，以及只在回车时搜索。
	search->sends_search_string_immediately = true;
	type_text(&root, "a");
	assert(searched_for("a", 1));
	search->sends_search_string_immediately = false;
	search->sends_whole_search_string = true;
	type_text(&root, "b");
	advance_fields(&root, 1000);
	assert(!searched.count);
	send_key(&root, SDLK_RETURN, 0, false);
	assert(searched_for("ab", 1));
	view_destroy(&search->base);

	// 每一种搜索的回调里都可以销毁自己。
	for (int i = 0; i < 4; i++) {
		search = add_search_field(&root);
		type_text(&root, "ab");
		searched.destroys = true;
		if (i == 0) send_key(&root, SDLK_RETURN, 0, false);
		if (i == 1) send_key(&root, SDLK_ESCAPE, 0, false);
		if (i == 2) advance_fields(&root, 0), advance_fields(&root, 1000);
		if (i == 3) {
			search->sends_search_string_immediately = true;
			type_text(&root, "c");
		}
		assert(!root.first_child && searched.count == 1);
	}
	view_destroy(&root);
	printf("PASS: %s\n", __func__);
}

static bool recents_are(const SearchField *search, const char *expected) {
	char text[256] = "";
	for (int i = 0; i < search->recent_count; i++) {
		SDL_strlcat(text, search->recents[i], sizeof text);
		SDL_strlcat(text, " ", sizeof text);
	}
	if (SDL_strcmp(text, expected) != 0) printf("最近的搜索为 %s\n", text);
	return SDL_strcmp(text, expected) == 0;
}

static void test_search_recents(void) {
	View root;
	init_box(&root, 200, 300);
	field_time = SDL_NS_PER_SECOND;
	SearchField *search = add_search_field(&root);
	type_text(&root, "none");
	send_key(&root, SDLK_RETURN, 0, false);
	assert(!search->recent_count); // 没有打开时不记
	search_field_set_shows_recents(search, true);
	assert(search->base.padding.left == 31);
	// 按回车才记，重复的移到最前面，区分大小写。
	const char *const typed[] = {"one", "two", "one", "ONE"};
	for (int i = 0; i < 4; i++) {
		text_field_set_text(&search->field, "");
		type_text(&root, typed[i]);
		advance_fields(&root, 0);
		advance_fields(&root, 1000);
		if (i == 0) assert(!search->recent_count);
		send_key(&root, SDLK_RETURN, 0, false);
	}
	assert(recents_are(search, "ONE one two "));

	// 菜单由自己画：标题、三项、分隔线和清除。点放大镜打开。
	searched.count = 0;
	send_mouse(&root, SDL_EVENT_MOUSE_BUTTON_DOWN, 12, 12);
	send_mouse(&root, SDL_EVENT_MOUSE_BUTTON_UP, 12, 12);
	Menu *menu = search->recents_menu;
	int count = 0;
	for (const MenuItem *item = menu->first_item; item; item = item->next) count++;
	assert(menu->is_open && count == 6 && !menu->first_item->enabled);
	send_key(&root, SDLK_UP, 0, false); // 从最后一项开始
	send_key(&root, SDLK_UP, 0, false);
	send_key(&root, SDLK_RETURN, 0, false);
	assert(!menu->is_open && searched_for("two", 1) && SDL_strcmp(search->field.text, "two") == 0 && recents_are(search, "two ONE one "));
	menu_perform_action(menu->last_item, &search->base);
	assert(!search->recent_count && !searched.count && search->field.length == 3); // 清除时不改变文字，也不搜索
	send_mouse(&root, SDL_EVENT_MOUSE_BUTTON_DOWN, 12, 12);
	send_mouse(&root, SDL_EVENT_MOUSE_BUTTON_UP, 12, 12);
	assert(menu->first_item && !menu->first_item->next && !menu->first_item->enabled); // 只有“没有最近的搜索”
	send_key(&root, SDLK_ESCAPE, 0, false);

	// 恢复时保持顺序，超过的不要。
	search->maximum_recents = 2;
	search_field_set_recents(search, typed, 2);
	assert(recents_are(search, "one two "));
	send_key(&root, SDLK_RETURN, 0, false);
	assert(search->recent_count == 2);
	view_destroy(&root);
	printf("PASS: %s\n", __func__);
}

// MARK: ---组合框---
static struct { int count, index; bool destroys; } combo_selected;

static void SDLCALL note_combo(ComboBox *combo) {
	combo_selected.count++;
	combo_selected.index = combo->selected_index;
	if (combo_selected.destroys) view_destroy(&combo->base);
}

// 占据 (20, 40) 到 (220, 64)，列表为 (10, 63) 到 (218, 163)，每项高 18。
static ComboBox *add_combo_box(View *root) {
	static char *const names[] = {"Avenir", "Helvetica", "Menlo", "Palatino", "Times", "Zapfino", "avocado"};
	root->padding = (EdgeInset){.top = 40, .left = 20, .right = 20};
	ComboBox *combo = combo_box_create();
	assert(combo);
	for (size_t i = 0; i < SDL_arraysize(names); i++) combo_box_add_item(combo, names[i]);
	combo_box_select_index(combo, 1);
	combo->on_select = note_combo;
	view_add_subview(root, &combo->base);
	view_release(&combo->base);
	view_layout(root);
	SDL_zero(combo_selected);
	return combo;
}

static bool combo_is(const ComboBox *combo, const char *text, int index, bool open) {
	return SDL_strcmp(combo->field.text, text) == 0 && combo->selected_index == index && (combo->list != NULL) == open;
}

// 选中的一项滚动到最上面。滚动条始终显示时留出一列，不会盖住选中的一项。期望的结果由 NSComboBox 得到。
static void test_combo_box_list(void) {
	Renderer *r = create_offscreen();
	if (!r) {
		printf("SKIP: %s，没有可用的显卡\n", __func__);
		return;
	}
	const float bar_width = scroll_get_preferences().bars_always_visible ? 17 : 0;
	const struct { int visible, selected; float offset, width; } expected[] = {
		{5, 0, 0, 198 - bar_width}, {5, 1, 5 + 18, 198 - bar_width}, {5, 6, 31, 198 - bar_width}, {7, 1, 0, 198}
	};
	View root;
	init_box(&root, 240, 300);
	ComboBox *combo = add_combo_box(&root);
	for (size_t i = 0; i < SDL_arraysize(expected); i++) {
		combo->visible_item_count = expected[i].visible;
		combo_box_select_index(combo, expected[i].selected);
		combo_box_open(combo);
		bool ok = view_prepare_draw(&root, r); // 绘制时才有行
		const TableView *table = (const TableView *)root.last_child->first_child->first_child;
		const View *row = table_view_get_cell(table, expected[i].selected);
		assert(ok && row && row->x == 15 && row->width == expected[i].width && scroll_view_get_offset(&table->scroll).y == expected[i].offset);
		combo_box_close(combo);
	}
	view_destroy(&root);
	destroy_offscreen(r);
	printf("PASS: %s\n", __func__);
}

// 没有窗口时，列表画在最外层的视图里面。期望的结果由 NSComboBox 得到。
static void test_combo_box(void) {
	View root;
	init_box(&root, 240, 300);
	field_time = SDL_NS_PER_SECOND;
	ComboBox *combo = add_combo_box(&root);
	assert(combo_is(combo, "Helvetica", 1, false) && combo->base.height == 24 && combo->base.width == 200 && combo->base.y == 40);
	view_become_first_responder(&combo->base);
	const View *arranged = &combo->base;

	// 下方向键打开，移动时文字不变，到头后停住，Esc 保留原来的文字。
	send_key(&root, SDLK_DOWN, 0, false);
	assert(combo_is(combo, "Helvetica", 1, true) && root.last_child != arranged);
	const View *panel = root.last_child->first_child;
	assert(panel->x == 10 && panel->y == 63 && panel->width == 208 && panel->height == 100);
	send_key(&root, SDLK_DOWN, 0, false);
	assert(combo_is(combo, "Helvetica", 1, true));
	send_key(&root, SDLK_ESCAPE, 0, false);
	assert(combo_is(combo, "Helvetica", 1, false) && root.last_child == arranged && !combo_selected.count);
	send_key(&root, SDLK_DOWN, 0, false);
	for (int i = 0; i < 9; i++) send_key(&root, SDLK_DOWN, 0, false);
	send_key(&root, SDLK_RETURN, 0, false);
	assert(combo_is(combo, "avocado", 6, false) && combo_selected.count == 1 && combo_selected.index == 6 && combo->field.anchor == 0 && combo->field.caret == 7);
	send_key(&root, SDLK_DOWN, 0, false);
	for (int i = 0; i < 9; i++) send_key(&root, SDLK_UP, 0, false);
	send_key(&root, SDLK_RETURN, 0, false);
	assert(combo_is(combo, "Avenir", 0, false));

	// 点箭头打开，再点收起。指针经过时选中，点一下填入。
	send_mouse(&root, SDL_EVENT_MOUSE_BUTTON_DOWN, 205, 52);
	send_mouse(&root, SDL_EVENT_MOUSE_BUTTON_UP, 205, 52);
	assert(combo_is(combo, "Avenir", 0, true));
	send_mouse(&root, SDL_EVENT_MOUSE_BUTTON_DOWN, 205, 52);
	send_mouse(&root, SDL_EVENT_MOUSE_BUTTON_UP, 205, 52);
	assert(combo_is(combo, "Avenir", 0, false));
	send_mouse(&root, SDL_EVENT_MOUSE_BUTTON_DOWN, 205, 52);
	send_mouse(&root, SDL_EVENT_MOUSE_BUTTON_UP, 205, 52);
	send_mouse(&root, SDL_EVENT_MOUSE_MOTION, 60, 68 + 18 * 2 + 5);
	send_key(&root, SDLK_RETURN, 0, false);
	assert(combo_is(combo, "Menlo", 2, false));
	send_key(&root, SDLK_DOWN, 0, false);
	send_mouse(&root, SDL_EVENT_MOUSE_BUTTON_DOWN, 60, 68 + 5);
	assert(combo_is(combo, "Menlo", 2, true));
	send_mouse(&root, SDL_EVENT_MOUSE_BUTTON_UP, 60, 68 + 5);
	assert(!combo->list && combo->selected_index >= 0);

	// 按住箭头滑到一项上松开。
	combo_box_select_index(combo, 0);
	combo_selected.count = 0;
	send_mouse(&root, SDL_EVENT_MOUSE_BUTTON_DOWN, 205, 52);
	send_mouse(&root, SDL_EVENT_MOUSE_MOTION, 100, 68 + 18 * 3 + 5);
	send_mouse(&root, SDL_EVENT_MOUSE_BUTTON_UP, 100, 68 + 18 * 3 + 5);
	assert(combo_is(combo, "Palatino", 3, false) && combo_selected.count == 1);

	// 在外面点、不再输入、移动和隐藏时关闭。
	for (int i = 0; i < 4; i++) {
		view_become_first_responder(&combo->base);
		advance_fields(&root, 10);
		combo_box_open(combo);
		assert(combo->list);
		if (i == 0) send_mouse(&root, SDL_EVENT_MOUSE_BUTTON_DOWN, 230, 280), send_mouse(&root, SDL_EVENT_MOUSE_BUTTON_UP, 230, 280);
		if (i == 1) view_resign_first_responder(&combo->base);
		if (i == 2) root.padding.top = 60, view_layout(&root), advance_fields(&root, 10);
		if (i == 3) combo->base.hidden = true, advance_fields(&root, 10);
		assert(!combo->list && root.last_child == arranged);
	}
	combo->base.hidden = false;

	// 下面放不下时在上面打开。项目少时列表变矮。
	root.padding.top = 250;
	combo_box_remove_all_items(combo);
	combo_box_open(combo);
	assert(!combo->list);
	for (int i = 0; i < 3; i++) combo_box_add_item(combo, "item");
	view_layout(&root);
	combo_box_open(combo);
	panel = root.last_child->first_child;
	assert(panel->height == 64 && panel->y == 250 + 1 - 64);
	view_destroy(&root); // 打开时销毁
	printf("PASS: %s\n", __func__);
}

static void test_combo_box_typing(void) {
	View root;
	init_box(&root, 240, 300);
	ComboBox *combo = add_combo_box(&root);
	TextField *field = &combo->field;
	combo_box_select_index(combo, -1);
	view_become_first_responder(&combo->base);
	type_text(&root, "Menl");
	assert(combo_is(combo, "Menl", -1, false));
	type_text(&root, "o");
	assert(combo_is(combo, "Menlo", 2, false)); // 与列表中的一项相同
	// 补全的部分选中，继续输入时替换，删除时不再补全。
	combo->completes = true;
	combo_box_select_index(combo, -1);
	type_text(&root, "a");
	assert(combo_is(combo, "avocado", 6, false) && field->anchor == 1 && field->caret == 7); // 区分大小写
	type_text(&root, "v");
	assert(field->anchor == 2 && field->caret == 7);
	send_key(&root, SDLK_BACKSPACE, 0, false);
	assert(combo_is(combo, "av", -1, false));
	send_key(&root, SDLK_BACKSPACE, 0, false);
	assert(combo_is(combo, "a", -1, false));
	type_text(&root, "x");
	assert(combo_is(combo, "ax", -1, false));

	// 回调中可以销毁自己。
	combo_selected.destroys = true;
	send_key(&root, SDLK_DOWN, 0, false);
	send_mouse(&root, SDL_EVENT_MOUSE_BUTTON_DOWN, 60, 68 + 5);
	send_mouse(&root, SDL_EVENT_MOUSE_BUTTON_UP, 60, 68 + 5);
	assert(!root.first_child && combo_selected.count == 1 && combo_selected.index == 0);
	view_destroy(&root);
	printf("PASS: %s\n", __func__);
}

// 列表在单独的小窗口中，可以超出组合框的窗口。只创建，不显示组合框的窗口。
static void test_combo_box_window(void) {
	SDL_SetHint(SDL_HINT_MAC_BACKGROUND_APP, "1");
	bool ready = SDL_InitSubSystem(SDL_INIT_VIDEO);
	Window *window = ready ? window_create("combo", 240, 80, WINDOW_STYLE_TITLED) : NULL;
	if (!window) {
		printf("SKIP: %s，没有可用的窗口或显卡\n", __func__);
		if (ready) SDL_QuitSubSystem(SDL_INIT_VIDEO);
		return;
	}
	Uint64 next;
	for (int round = 0; round < 2; round++) {
		ComboBox *combo = add_combo_box(window->content_view);
		combo_box_open(combo);
		const View *root = window->content_view;
		if (root->last_child != &combo->base) {
			printf("SKIP: %s，不支持小窗口\n", __func__);
			break;
		}
		assert(combo->list && count_windows() == 1 && window_get_first() == window && !window_get_next(window));
		int count = 0;
		SDL_Window **handles = SDL_GetWindows(&count), *popup = NULL;
		for (int i = 0; i < count; i++) {
			if (SDL_GetWindowParent(handles[i]) == window->handle) popup = handles[i];
		}
		SDL_free(handles);
		assert(popup && window_find(popup) && window_find(popup)->parent == window && view_get_root(popup)->first_child->height == 100);
		if (round) break; // 打开时关闭组合框的窗口
		SDL_WindowID id = SDL_GetWindowID(popup);
		float unit = view_get_window_unit(popup);
		const SDL_FPoint point = {60 * unit, (18 * 1 + 5) * unit}; // 选中的第 2 项在最上面，点它下面的一项，由小窗口收到
		application_send_event(&(SDL_Event){.motion = {.type = SDL_EVENT_MOUSE_MOTION, .windowID = id, .x = point.x, .y = point.y}});
		for (int down = 1; down >= 0; down--) {
			application_send_event(&(SDL_Event){.button = {
				.type = down ? SDL_EVENT_MOUSE_BUTTON_DOWN : SDL_EVENT_MOUSE_BUTTON_UP, .windowID = id, .button = SDL_BUTTON_LEFT, .clicks = 1, .x = point.x, .y = point.y
			}});
		}
		assert(combo_is(combo, "Menlo", 2, false) && combo_selected.count == 1 && !window_take_closed());
		application_update_windows(1000, &next);
		assert(!SDL_GetWindowFromID(id));
		view_destroy(&combo->base);
	}
	window_close(window);
	window_release_closed();
	window_take_closed();
	assert(!window_get_first());
	SDL_QuitSubSystem(SDL_INIT_VIDEO);
	printf("PASS: %s\n", __func__);
}
