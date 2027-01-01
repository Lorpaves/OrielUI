#pragma once
#include "Controls/PopUpButton.h"
#include "Controls/SegmentedControl.h"
#include "Controls/Shape.h"
#include "test_slider.h"
#include "test_touch_screen.h"

// 填满的方块，用来检查图标的颜色和位置。
static View *create_block(void) {
	static Path *path;
	if (!path) {
		path = path_create();
		path_add_rect(path, (SDL_FRect){0, 0, 16, 16}, 0);
	}
	Shape *shape = shape_create(path);
	shape->view_box = (SDL_FRect){0, 0, 16, 16};
	return &shape->base;
}

static void test_control_text(void) {
	// 构造和后续赋值都复制字符串，传入的缓冲区可立即复用。
	char text[] = "A标题";
	Button local;
	bool initialized = button_init(&local, text);
	text[0] = 'Z';
	assert(initialized && SDL_strcmp(button_get_title(&local), "A标题") == 0);
	button_deinit(&local);
	text[0] = 'A';

	// 从空文字开始，复制后可以修改原来的缓冲区，也可以用现有文字的一部分替换。
	Label *label = label_create(NULL);
	View *view = label_as_view(label);
	assert(view == &label->base && !label_get_text(label));
	view_layout(view);
	bool ok = label_set_text(label, text);
	text[0] = 'B';
	assert(ok && SDL_strcmp(label_get_text(label), "A标题") == 0 && view_layout_if_needed(view) && view->width > 0);
	ok = label_set_text(label, label_get_text(label) + 1);
	assert(ok && SDL_strcmp(label_get_text(label), "标题") == 0);
	ok = label_set_text(label, NULL);
	assert(ok && !label_get_text(label) && view_layout_if_needed(view) && !view->width);
	view_destroy(view);

	Button *button = button_create(NULL);
	view = button_as_view(button);
	assert(view == &button->base && !button_get_title(button));
	button_set_type(button, BUTTON_TYPE_SWITCH);
	view_layout(view);
	assert(view->width == 16);
	ok = button_set_title(button, text);
	text[0] = 'C';
	assert(ok && SDL_strcmp(button_get_title(button), "B标题") == 0 && view_layout_if_needed(view));
	assert(button->label.base.x == 22 && view->width > 22); // 加上标题的间距
	ok = button_set_title(button, NULL);
	assert(ok && !button_get_title(button) && view_layout_if_needed(view) && view->width == 16);
	ok = button_set_title(button, text);
	assert(ok && button_get_title(button) != text);
	view_destroy(view);
	printf("PASS: %s\n", __func__);
}

static void test_button_sizes(void) {
	const struct { ControlSize size; float height, radius, padding, icon; } sizes[] = {
		{CONTROL_SIZE_REGULAR, 24, 6, 12, 16}, {CONTROL_SIZE_SMALL, 20, 5, 10, 14}, {CONTROL_SIZE_MINI, 16, 4, 8, 11}, {CONTROL_SIZE_LARGE, 28, 14, 14, 16},
		{CONTROL_SIZE_EXTRA_LARGE, 36, 18, 18, 16}
	};
	for (size_t i = 0; i < SDL_arraysize(sizes); i++) {
		Button *button = button_create("OK");
		button_set_control_size(button, sizes[i].size);
		view_layout(&button->base);
		View *label = &button->label.base;
		assert(button->base.height == sizes[i].height && button->base.corner_radius.top_left == sizes[i].radius && label->x == sizes[i].padding);
		float text = label->width;
		// 图标在标题的左边、右边，或者只有图标。
		View *icon = create_block();
		button_set_image(button, icon, IMAGE_POSITION_LEADING);
		view_release(icon);
		view_layout(&button->base);
		assert(icon->x == sizes[i].padding && icon->width == sizes[i].icon && label->x == sizes[i].padding + sizes[i].icon + 2);
		assert(is_close(button->base.width, sizes[i].padding * 2 + sizes[i].icon + 2 + text, 0.01f) && button->base.height == sizes[i].height);
		button_set_image(button, icon, IMAGE_POSITION_TRAILING);
		view_layout(&button->base);
		assert(label->x == sizes[i].padding && is_close(icon->x, label->x + text + 2, 0.01f));
		button_set_image(button, icon, IMAGE_POSITION_ONLY);
		view_layout(&button->base);
		assert(button->base.width == sizes[i].padding * 2 + sizes[i].icon && icon->y == (sizes[i].height - sizes[i].icon) / 2);
		button_set_bordered(button, false);
		view_layout(&button->base);
		assert(button->base.width == sizes[i].icon && button->base.height == sizes[i].icon && !button->base.background.color.a);
		button_set_image(button, NULL, IMAGE_POSITION_LEADING); // 去掉图标，恢复标题
		button_set_bordered(button, true);
		view_layout(&button->base);
		assert(!label->hidden && is_close(button->base.width, sizes[i].padding * 2 + text, 0.01f));
		view_destroy(&button->base);
	}
	printf("PASS: %s\n", __func__);
}

static void test_button_colors(void) {
	Renderer r = {0};
	Button *button = button_create(NULL);
	button->base.focus_rule = FOCUS_NONE;
	view_layout(&button->base);
	const SDL_Color accent = color_resolve(COLOR_ACCENT, false);
	button->base.appearance = APPEARANCE_LIGHT;
	#define DRAW_BUTTON() (view_prepare_draw(&button->base, &r))
	bool ok = DRAW_BUTTON();
	assert(ok && r.view_count == 1);
	// 默认按钮盖上强调色，自己设置过背景的不变。
	button->shortcut = SDLK_RETURN;
	ok = DRAW_BUTTON();
	assert(ok && r.view_count == 2 && is_close(r.views[1].color[0] * 255, accent.r, 1) && is_close(r.views[1].color[1] * 255, accent.g, 1) && r.views[1].color[3] == 1);
	button->pressed = true;
	ok = DRAW_BUTTON();
	assert(ok && r.view_count == 3 && is_close(r.views[2].color[3], 0.098f, 0.001f));
	button->pressed = false;
	button->base.background = background_color((SDL_Color){255, 255, 255, 255});
	ok = DRAW_BUTTON();
	assert(ok && r.view_count == 1);
	button->shortcut = 0;

	// 保持按下，点击时切换。
	button_set_type(button, BUTTON_TYPE_PUSH_ON_PUSH_OFF);
	view_layout(&button->base);
	int clicks = 0;
	button_set_action(button, count_click, &clicks, NULL);
	ok = DRAW_BUTTON();
	assert(ok && r.view_count == 1);
	click_toggle(&button->base, 5, 5);
	assert(clicks == 1 && button->state == CONTROL_STATE_ON);
	ok = DRAW_BUTTON();
	assert(ok && r.view_count == 2 && r.views[1].color[3] == 1);
	click_toggle(&button->base, 5, 5);
	ok = DRAW_BUTTON();
	assert(ok && clicks == 2 && button->state == CONTROL_STATE_OFF && r.view_count == 1);
	#undef DRAW_BUTTON
	view_destroy(&button->base);
	renderer_deinit(&r);
	printf("PASS: %s\n", __func__);
}

// 图标和文字的颜色随按钮的状态变化。
static void test_label_color(void) {
	Renderer *r = create_offscreen();
	if (!r) {
		printf("SKIP: %s，没有可用的显卡\n", __func__);
		return;
	}
	View root;
	init_box(&root, 60, 60);
	root.background = background_color((SDL_Color){255, 255, 255, 255});
	root.appearance = APPEARANCE_LIGHT;
	Button *button = button_create(NULL);
	View *icon = create_block();
	button_set_image(button, icon, IMAGE_POSITION_ONLY);
	view_release(icon);
	view_add_subview(&root, &button->base);
	view_release(&button->base);
	view_layout(&root);
	const float mark = control_get_mark_color((ControlFill){.accented = true, .enabled = true}, false).r;
	const float label = (1 - 216 / 255.0f) * 235, second = (1 - 127 / 255.0f) * 255, tertiary = (1 - 66 / 255.0f) * 255; // 235 为按钮的底色
	enum { PLAIN, DEFAULT, TOGGLED, BORDERLESS, BORDERLESS_PRESSED, BORDERLESS_DISABLED, CASE_COUNT };
	const float expected[CASE_COUNT] = {label, mark, mark, second, (1 - 216 / 255.0f) * 255, tertiary};
	for (int i = 0; i < CASE_COUNT; i++) {
		button_set_type(button, i == TOGGLED ? BUTTON_TYPE_PUSH_ON_PUSH_OFF : BUTTON_TYPE_PUSH);
		button_set_state(button, i == TOGGLED ? CONTROL_STATE_ON : CONTROL_STATE_OFF);
		button->shortcut = i == DEFAULT ? SDLK_RETURN : 0;
		if (i == BORDERLESS) button_set_bordered(button, false);
		button->pressed = i == BORDERLESS_PRESSED;
		button->enabled = i != BORDERLESS_DISABLED;
		view_layout(&root);
		SDL_Surface *surface = view_cache_display(&root, r, 2);
		assert(surface);
		float shown = get_pixel(surface, (int)((icon->x + 8) * 2), (int)((icon->y + 8) * 2)).r * 255;
		if (!is_close(shown, expected[i], 3)) printf("第 %d 种颜色为 %.0f，应为 %.0f\n", i, shown, expected[i]);
		assert(is_close(shown, expected[i], 3));
		SDL_DestroySurface(surface);
	}
	view_destroy(&root);
	destroy_offscreen(r);
	printf("PASS: %s\n", __func__);
}

// MARK: ---下拉选择---
static int pop_up_changes, pop_up_index;

static void SDLCALL note_choice(PopUpButton *button) {
	pop_up_changes++;
	pop_up_index = pop_up_button_get_selected_index(button);
}

static void SDLCALL destroy_pop_up(PopUpButton *button) {
	pop_up_changes++;
	view_destroy(&button->base);
}

static void test_pop_up_button(void) {
	if (!menu_can_position_item()) { // 使用系统的菜单，不画在窗口里
		printf("SKIP: %s，菜单由系统显示\n", __func__);
		return;
	}
	View root;
	init_box(&root, 400, 300);
	root.padding = (EdgeInset){.top = 100, .left = 100};
	PopUpButton *button = pop_up_button_create(false);
	view_add_subview(&root, &button->base);
	view_release(&button->base);
	view_layout(&root);
	assert(!label_get_text(&button->label) && pop_up_button_get_selected_index(button) == -1);
	pop_up_button_open(button); // 没有内容时不弹出
	assert(!button->menu->is_open);
	char *const titles[] = {"One", "Two", "A much longer title", "Four"};
	for (int i = 0; i < 4; i++) pop_up_button_add_item(button, titles[i]);
	button->on_change = note_choice;
	view_layout(&root);
	View *view = &button->base;
	const float width = view->width;
	assert(view->height == 24 && SDL_strcmp(label_get_text(&button->label), titles[0]) == 0 && button->selected_item->state == MENU_ITEM_ON);
	Label longest;
	label_init(&longest, titles[2]);
	label_set_font(&longest, 13, FONT_WEIGHT_REGULAR);
	view_fit_width(&longest.base);
	assert(width == SDL_ceilf(longest.base.width) + 47.5f && button->label.base.x == view->x + 12);
	label_deinit(&longest);

	// 按下就弹出，选中的一项盖在按钮上，标题对齐。很快松开时仍然打开。
	pop_up_changes = 0;
	pop_up_button_select_index(button, 1);
	view_layout(&root);
	assert(view->width == width && SDL_strcmp(label_get_text(&button->label), titles[1]) == 0 && !button->menu->first_item->state && !pop_up_changes); // 宽度不随选项改变
	const SDL_FPoint at = {view->x + 20, view->y + 12};
	send_mouse(&root, SDL_EVENT_MOUSE_MOTION, at.x, at.y);
	send_mouse(&root, SDL_EVENT_MOUSE_BUTTON_DOWN, at.x, at.y);
	const View *panel = get_menu_panel(&root, 0);
	assert(button->menu->is_open && panel && panel->x == view->x + 12 - 30 && panel->y == view->y - 5 - 24 && panel->width >= width);
	send_mouse(&root, SDL_EVENT_MOUSE_BUTTON_UP, at.x, at.y);
	assert(button->menu->is_open && !pop_up_changes);
	click_toggle(&root, panel->x + 40, view->y + 24 + 12); // 下面一项
	assert(!button->menu->is_open && pop_up_changes == 1 && pop_up_index == 2 && SDL_strcmp(label_get_text(&button->label), titles[2]) == 0 && button->selected_item->state == MENU_ITEM_ON);

	// 不松开直接滑到一项上，移到外面松开时不改变。
	const struct { float dy; int changes, index; } drags[] = {{24, 2, 3}, {-24, 3, 2}, {150, 3, 2}, {0, 3, 2}};
	for (size_t i = 0; i < SDL_arraysize(drags); i++) {
		view_layout(&root);
		send_mouse(&root, SDL_EVENT_MOUSE_MOTION, at.x, at.y);
		send_mouse(&root, SDL_EVENT_MOUSE_BUTTON_DOWN, at.x, at.y);
		if (drags[i].dy) send_mouse(&root, SDL_EVENT_MOUSE_MOTION, at.x + 1, at.y + drags[i].dy);
		send_mouse(&root, SDL_EVENT_MOUSE_BUTTON_UP, at.x + (drags[i].dy ? 1 : 0), at.y + drags[i].dy);
		assert(pop_up_changes == drags[i].changes && pop_up_button_get_selected_index(button) == drags[i].index);
		menu_cancel_tracking();
	}

	// 靠近窗口边缘时移进来。
	root.padding.top = 4;
	pop_up_button_select_index(button, 3);
	view_layout(&root);
	pop_up_button_open(button);
	panel = get_menu_panel(&root, 0);
	assert(panel && panel->y == 5);
	menu_cancel_tracking();

	// 按键弹出，再用方向键和回车选择。
	view->focus_rule = FOCUS_ALWAYS;
	view_become_first_responder(view);
	assert(send_key(&root, SDLK_DOWN, 0, false) && button->menu->is_open);
	send_key(&root, SDLK_UP, 0, false);
	send_key(&root, SDLK_RETURN, 0, false);
	assert(!button->menu->is_open && pop_up_changes == 4 && pop_up_button_get_selected_index(button) == 2);
	button->enabled = false;
	assert(!send_key(&root, SDLK_SPACE, 0, false));
	click_toggle(&root, view->x + 20, view->y + 12);
	assert(!button->menu->is_open);
	view_destroy(view);

	// 回调里可以释放按钮，菜单打开时也可以。
	for (int i = 0; i < 2; i++) {
		button = pop_up_button_create(false);
		pop_up_button_add_item(button, "One");
		button->on_change = destroy_pop_up;
		view_add_subview(&root, &button->base);
		view_release(&button->base);
		view_layout(&root);
		pop_up_button_open(button);
		if (i) view_destroy(&button->base);
		else send_key(&root, SDLK_RETURN, 0, false);
		assert(pop_up_changes == 5 && !root.first_child);
	}
	view_destroy(&root);
	printf("PASS: %s\n", __func__);
}

static int own_actions;

static void SDLCALL run_own_action(MenuItem *item) {
	(void)item;
	own_actions++;
}

static void test_pull_down_button(void) {
	if (!menu_can_position_item()) { // 与上面相同
		printf("SKIP: %s，菜单由系统显示\n", __func__);
		return;
	}
	View root;
	init_box(&root, 400, 300);
	root.padding = (EdgeInset){.top = 50, .left = 100};
	PopUpButton *button = pop_up_button_create(true);
	pop_up_button_set_title(button, "Action");
	pop_up_button_add_item(button, "A much longer title");
	menu_add_item(button->menu, "Own", run_own_action, 0);
	button->on_change = note_choice;
	view_add_subview(&root, &button->base);
	view_release(&button->base);
	view_layout(&root);
	View *view = &button->base;
	assert(view->width < 110 && !button->selected_item); // 按标题计算宽度，不选中第一项
	pop_up_changes = own_actions = 0;
	click_toggle(&root, view->x + 10, view->y + 10);
	const View *panel = get_menu_panel(&root, 0);
	assert(button->menu->is_open && panel->x == view->x - 5 && panel->y == view->y + 24 + 3);
	click_toggle(&root, panel->x + 20, panel->y + 5 + 12);
	assert(pop_up_changes == 1 && pop_up_index == 0 && SDL_strcmp(label_get_text(&button->label), "Action") == 0 && !button->selected_item->state); // 标题不变，没有对勾
	pop_up_button_open(button);
	click_toggle(&root, view->x + 15, view->y + 27 + 5 + 24 + 12);
	assert(own_actions == 1 && pop_up_changes == 1);

	// 靠近窗口右边时向左移进来，仍然在按钮下面，不会翻到另一边。
	root.padding.left = 400 - view->width - 10;
	view_layout(&root);
	pop_up_button_open(button);
	panel = get_menu_panel(&root, 0);
	assert(panel->x + panel->width == 395 && panel->x < view->x && panel->y == view->y + 27);
	menu_cancel_tracking();

	// 手指松开时才弹出，移到外面不弹出。
	send_finger(&root, SDL_EVENT_FINGER_DOWN, 1, view->x + 10, view->y + 10);
	assert(!button->menu->is_open && button->pressed);
	send_finger(&root, SDL_EVENT_FINGER_UP, 1, view->x + 10, view->y + 10);
	assert(button->menu->is_open && !button->pressed);
	menu_cancel_tracking();
	view_destroy(&root);
	printf("PASS: %s\n", __func__);
}

// MARK: ---分段选择---
static int segment_changes, changed_segment;

static void SDLCALL note_segment(SegmentedControl *control, int segment) {
	(void)control;
	segment_changes++;
	changed_segment = segment;
}

static void SDLCALL destroy_segments(SegmentedControl *control, int segment) {
	(void)segment;
	segment_changes++;
	view_destroy(&control->base);
}

static int get_selection(const SegmentedControl *control) { // 每一段占一位
	int bits = 0;
	for (int i = 0; i < control->segment_count; i++) bits |= segmented_control_is_selected(control, i) << i;
	return bits;
}

// 期望的结果由 NSSegmentedControl 得到。
static void test_segmented_control(void) {
	View root;
	init_box(&root, 400, 200);
	root.padding = (EdgeInset){.top = 50, .left = 50};
	const struct { SegmentSwitchTracking mode; float from, path[3]; int count, selection, selected, changes; } cases[] = {
		{SEGMENT_SWITCH_TRACKING_SELECT_ONE, 2, {0}, 0, 1 << 2, 2, 1}, {SEGMENT_SWITCH_TRACKING_SELECT_ONE, 1, {2, 3}, 2, 1 << 3, 3, 1},
		{SEGMENT_SWITCH_TRACKING_SELECT_ONE, 1, {0}, 0, 1 << 1, 1, 1}, {SEGMENT_SWITCH_TRACKING_SELECT_ONE, 3, {9}, 1, 1 << 1, 1, 0}, // 9 为移到外面
		{SEGMENT_SWITCH_TRACKING_SELECT_ONE, 3, {9, 0}, 2, 1 << 0, 0, 1}, {SEGMENT_SWITCH_TRACKING_SELECT_ANY, 2, {0}, 0, 1 << 1 | 1 << 2, 2, 1},
		{SEGMENT_SWITCH_TRACKING_SELECT_ANY, 1, {0}, 0, 0, -1, 1}, {SEGMENT_SWITCH_TRACKING_MOMENTARY, 1, {0}, 0, 0, -1, 1}
	};
	for (size_t i = 0; i < SDL_arraysize(cases); i++) {
		SegmentedControl *control = segmented_control_create(cases[i].mode);
		char *const titles[] = {"List", "Grid", "Timeline", "Gallery"};
		for (int k = 0; k < 4; k++) assert(segmented_control_add_segment(control, titles[k], NULL) == k);
		segmented_control_set_selected(control, 1, true);
		control->on_change = note_segment;
		view_add_subview(&root, &control->base);
		view_release(&control->base);
		view_layout(&root);
		segment_changes = 0;
		const float y = control->base.y + 12;
		float x = control->base.x, centers[4];
		int index = 0;
		for (const View *view = control->base.first_child; view; view = view->next_sibling) {
			assert(view->x == x && view->height == 24);
			centers[index++] = x + view->width / 2;
			x += view->width;
		}
		assert(is_close(x, control->base.x + control->base.width, 0.01f));
		const int before = get_selection(control);
		SDL_FPoint at = {centers[(int)cases[i].from], y};
		send_mouse(&root, SDL_EVENT_MOUSE_BUTTON_DOWN, at.x, at.y);
		assert(control->pressed_segment == (int)cases[i].from && get_selection(control) == before); // 松开才选中
		for (int k = 0; k < cases[i].count; k++) {
			int to = (int)cases[i].path[k];
			at = to == 9 ? (SDL_FPoint){at.x, y + 60} : (SDL_FPoint){centers[to], y};
			send_mouse(&root, SDL_EVENT_MOUSE_MOTION, at.x, at.y);
			assert(control->pressed_segment == (to == 9 ? -1 : to));
		}
		send_mouse(&root, SDL_EVENT_MOUSE_BUTTON_UP, at.x, at.y);
		assert(get_selection(control) == cases[i].selection && control->selected_segment == cases[i].selected && segment_changes == cases[i].changes && control->pressed_segment == -1);
		assert(control->base.responder->can_cancel_tracking(&control->base, NULL, true) && !control->base.responder->can_cancel_tracking(&control->base, NULL, false));
		view_destroy(&control->base);
	}

	// 关闭的一段不响应，方向键跳过它。
	SegmentedControl *control = segmented_control_create(SEGMENT_SWITCH_TRACKING_SELECT_ONE);
	for (int i = 0; i < 4; i++) segmented_control_add_segment(control, "Item", NULL);
	segmented_control_set_selected(control, 0, true);
	segmented_control_set_segment_enabled(control, 1, false);
	control->on_change = note_segment;
	control->base.focus_rule = FOCUS_ALWAYS;
	view_add_subview(&root, &control->base);
	view_release(&control->base);
	view_layout(&root);
	segment_changes = 0;
	const View *second = control->base.first_child->next_sibling;
	click_toggle(&root, second->x + 5, second->y + 5);
	assert(!segment_changes && control->selected_segment == 0);
	view_become_first_responder(&control->base);
	const struct { SDL_Keycode key; int selected, changes; } keys[] = {{SDLK_RIGHT, 2, 1}, {SDLK_RIGHT, 3, 2}, {SDLK_RIGHT, 3, 2}, {SDLK_LEFT, 2, 3}, {SDLK_LEFT, 0, 4}, {SDLK_LEFT, 0, 4}, {SDLK_SPACE, 0, 5}};
	for (size_t i = 0; i < SDL_arraysize(keys); i++) {
		send_key(&root, keys[i].key, 0, false);
		assert(control->selected_segment == keys[i].selected && segment_changes == keys[i].changes);
	}
	control->tracking_mode = SEGMENT_SWITCH_TRACKING_SELECT_ANY; // 方向键只移动，空格切换
	send_key(&root, SDLK_RIGHT, 0, false);
	assert(segment_changes == 5 && get_selection(control) == 1 && control->focused_segment == 2);
	send_key(&root, SDLK_SPACE, 0, false);
	assert(segment_changes == 6 && changed_segment == 2 && get_selection(control) == 5);
	control->on_change = destroy_segments;
	click_toggle(&root, control->base.x + 5, control->base.y + 5);
	assert(segment_changes == 7 && !root.first_child);
	view_destroy(&root);
	printf("PASS: %s\n", __func__);
}

// 期望的位置由 NSSegmentedControl 的图层得到。用没有文字的段，每一段宽 24。
static void test_segmented_draw(void) {
	Renderer r = {0};
	View root;
	init_box(&root, 400, 200);
	root.background.color.a = 0;
	SegmentedControl *control = segmented_control_create(SEGMENT_SWITCH_TRACKING_SELECT_ANY);
	for (int i = 0; i < 4; i++) segmented_control_add_segment(control, NULL, NULL);
	control->base.sizing_rule_horizontal = SIZING_RULE_FIXED;
	control->base.width = 200;
	view_add_subview(&root, &control->base);
	view_release(&control->base);
	view_layout(&root);
	#define DRAW_SEGMENTS() (view_prepare_draw(&root, &r))
	bool ok = DRAW_SEGMENTS();
	assert(ok && r.view_count == 4 && placed_at(r.views[0].rect, 0, 0, 200, 24) && placed_at(r.views[1].rect, 50, 5, 1, 14) && placed_at(r.views[3].rect, 150, 5, 1, 14));
	segmented_control_set_selected(control, 1, true); // 两边的竖线消失
	ok = DRAW_SEGMENTS();
	assert(ok && r.view_count == 3 && placed_at(r.views[1].rect, 50, 0, 50, 24) && r.views[1].color[3] == 1 && r.views[1].corner_radius[0] == 6 && placed_at(r.views[2].rect, 150, 5, 1, 14));
	segmented_control_set_selected(control, 2, true); // 连成一块
	ok = DRAW_SEGMENTS();
	assert(ok && r.view_count == 4 && r.views[1].corner_radius[0] == 6 && r.views[1].corner_radius[1] == 0 && r.views[2].corner_radius[0] == 0 && r.views[2].corner_radius[1] == 6);
	assert(placed_at(r.views[3].rect, 100, 0, 1, 24));
	send_mouse(&root, SDL_EVENT_MOUSE_BUTTON_DOWN, 10, 10); // 按住第一段
	ok = DRAW_SEGMENTS();
	assert(ok && r.view_count == 6 && placed_at(r.views[1].rect, 0, 0, 50, 24) && is_close(r.views[1].color[3], 0.078f, 0.001f) && is_close(r.views[2].color[3], 0.098f, 0.001f));
	send_mouse(&root, SDL_EVENT_MOUSE_BUTTON_UP, 10, 100);
	control->enabled = false; // 只有选中的段变淡
	ok = DRAW_SEGMENTS();
	assert(ok && r.views[0].opacity == 1 && r.views[1].opacity == 0.5f);
	control->enabled = true;
	control->base.focus_rule = FOCUS_ALWAYS;
	view_become_first_responder(&control->base);
	ok = DRAW_SEGMENTS();
	assert(ok && placed_at(r.views[r.view_count - 1].rect, 97, -3, 56, 30)); // 焦点框围绕最近的一段
	#undef DRAW_SEGMENTS

	// 只有图标时左右的距离更小。
	const struct { ControlSize size; float height, width; } sizes[] = {
		{CONTROL_SIZE_REGULAR, 24, 26}, {CONTROL_SIZE_SMALL, 20, 24}, {CONTROL_SIZE_MINI, 16, 19}, {CONTROL_SIZE_LARGE, 28, 28}, {CONTROL_SIZE_EXTRA_LARGE, 36, 40}
	};
	segmented_control_remove_all_segments(control);
	assert(!control->segment_count && control->selected_segment == -1);
	control->base.sizing_rule_horizontal = SIZING_RULE_FIT;
	for (int i = 0; i < 2; i++) {
		View *icon = create_block();
		segmented_control_add_segment(control, NULL, icon);
		view_release(icon);
	}
	for (size_t i = 0; i < SDL_arraysize(sizes); i++) {
		segmented_control_set_control_size(control, sizes[i].size);
		view_layout(&root);
		assert(control->base.height == sizes[i].height && control->base.width == sizes[i].width * 2);
	}
	renderer_deinit(&r);
	view_destroy(&root);
	printf("PASS: %s\n", __func__);
}

static void test_button_accessibility(void) {
	PopUpButton *button = pop_up_button_create(false);
	pop_up_button_add_item(button, "One");
	AccessibilityElement element = {0};
	button->base.view_class->get_accessibility(&button->base, &element);
	assert(element.role == ACCESSIBILITY_ROLE_POP_UP_BUTTON && SDL_strcmp(element.label, "One") == 0 && element.enabled);
	view_destroy(&button->base);
	SegmentedControl *control = segmented_control_create(SEGMENT_SWITCH_TRACKING_SELECT_ONE);
	segmented_control_add_segment(control, "A", NULL);
	segmented_control_add_segment(control, "B", NULL);
	segmented_control_set_selected(control, 1, true);
	element = (AccessibilityElement){0};
	control->base.view_class->get_accessibility(&control->base, &element);
	assert(element.role == ACCESSIBILITY_ROLE_RADIO_GROUP && element.value == 1 && SDL_strcmp(element.label, "B") == 0);
	view_destroy(&control->base);
	printf("PASS: %s\n", __func__);
}
