#pragma once
#include "Controls/Button.h"
#include "Controls/Menu.h"
#include "Controls/ScrollView.h"
#include "Controls/TableView.h"
#include "test_menu.h"
#include "test_table_view.h"
#include "test_view_draw.h"
#include <assert.h>
#include <stdio.h>

typedef struct ClickRecord {
	const View *view;
	float x, y;
	int count, clicks;
} ClickRecord;

static ClickRecord last_click;

static void SDLCALL record_tap(GestureRecognizer *tap) {
	assert(tap->state == GESTURE_ENDED);
	last_click = (ClickRecord){tap->view, tap->location.x, tap->location.y, last_click.count + 1, tap->tap_count};
}

static void SDLCALL destroy_on_tap(GestureRecognizer *tap) {
	record_tap(tap);
	view_destroy(tap->view);
}

// 返回这次点击的是哪个视图，没有时为 NULL。
static const View *click_view(View *root, float x, float y) {
	last_click.view = NULL;
	click_at(root, x, y);
	return last_click.view;
}

static void init_colored_box(View *view, float width, float height) {
	init_box(view, width, height);
	view->alignment_x = view->alignment_y = 0;
}

static void test_view_click(void) {
	View root, card, inner, plain;
	Button button;
	int clicks = 0;
	init_colored_box(&root, 300, 300);
	init_colored_box(&card, 200, 200);
	init_colored_box(&inner, 50, 50);
	init_colored_box(&plain, 50, 50);
	button_init(&button, "OK");
	button_set_action(&button, count_click, &clicks, NULL);
	view_add_tap_gesture(&card, record_tap);
	view_add_tap_gesture(&inner, record_tap);
	view_add_subview(&root, &card);
	view_add_subview(&card, &inner);
	view_add_subview(&card, &plain);
	view_add_subview(&card, &button.base);
	view_layout(&root);

	// 最里面设置了的视图响应，按钮优先，点在普通的子视图上也算。
	assert(click_view(&root, 10, 10) == &inner && last_click.count == 1 && last_click.clicks == 1);
	assert(click_view(&root, 10, 60) == &card && click_view(&root, 150, 150) == &card);
	assert(!click_view(&root, button.base.x + 5, button.base.y + 5) && clicks == 1);
	assert(!click_view(&root, 250, 250));
	button.enabled = false; // 仍然挡住后面的视图
	assert(!click_view(&root, button.base.x + 5, button.base.y + 5) && clicks == 1);

	// 移动不到 5 仍然算，拖回原处不算。
	last_click = (ClickRecord){0};
	send_mouse(&root, SDL_EVENT_MOUSE_BUTTON_DOWN, 150, 150);
	send_mouse(&root, SDL_EVENT_MOUSE_MOTION, 154, 150);
	assert(!last_click.count);
	assert(send_mouse(&root, SDL_EVENT_MOUSE_BUTTON_UP, 154, 150) && last_click.count == 1);
	send_mouse(&root, SDL_EVENT_MOUSE_BUTTON_DOWN, 150, 150);
	send_mouse(&root, SDL_EVENT_MOUSE_MOTION, 155, 150);
	send_mouse(&root, SDL_EVENT_MOUSE_MOTION, 150, 150);
	send_mouse(&root, SDL_EVENT_MOUSE_BUTTON_UP, 150, 150);
	assert(last_click.count == 1);
	send_mouse(&root, SDL_EVENT_MOUSE_BUTTON_UP, 150, 150); // 没有按下
	assert(last_click.count == 1);

	// 双击时第二次的 clicks 为 2。
	SDL_Event event = {.button = {.type = SDL_EVENT_MOUSE_BUTTON_DOWN, .button = SDL_BUTTON_LEFT, .x = 150, .y = 150, .clicks = 2}};
	view_handle_event(&root, &event);
	event.type = SDL_EVENT_MOUSE_BUTTON_UP;
	view_handle_event(&root, &event);
	assert(last_click.count == 2 && last_click.clicks == 2);

	// 位置换算到视图旋转之前的坐标。
	inner.transform.rotation = 90;
	assert(click_view(&root, 40, 10) == &inner && is_close(last_click.x, 10, 0.01f) && is_close(last_click.y, 10, 0.01f));
	inner.transform.rotation = 0;

	// 按下之后视图移除或销毁，都不再调用。里面可以销毁自己。
	send_mouse(&root, SDL_EVENT_MOUSE_BUTTON_DOWN, 10, 10);
	view_remove_from_superview(&inner);
	last_click = (ClickRecord){0};
	send_mouse(&root, SDL_EVENT_MOUSE_BUTTON_UP, 10, 10);
	assert(!last_click.count);
	view_destroy(&inner);
	View *temporary = view_create();
	temporary->sizing_rule_horizontal = temporary->sizing_rule_vertical = SIZING_RULE_FIXED;
	temporary->width = temporary->height = 20;
	view_add_tap_gesture(temporary, destroy_on_tap);
	view_add_subview(&root, temporary);
	view_release(temporary);
	view_layout(&root);
	assert(click_view(&root, temporary->x + 5, temporary->y + 5) == temporary && root.last_child == &card);
	view_destroy(&root);
	printf("PASS: %s\n", __func__);
}

// 行中的视图响应点击时，列表不改变选择。
static View *SDLCALL create_clickable_cell(TableView *table, int row) {
	(void)table;
	View *cell = view_create();
	if (row == 1) view_add_tap_gesture(cell, record_tap);
	return cell;
}

static void test_view_click_in_table(void) {
	TableView table;
	table_view_init(&table);
	table.row_count = count_five;
	table.cell_for_row = create_clickable_cell;
	table.row_height = 30;
	table.base.sizing_rule_horizontal = table.base.sizing_rule_vertical = SIZING_RULE_FIXED;
	table.base.width = table.base.height = 200;
	view_layout(&table.base);
	Renderer renderer = {0};
	view_prepare_draw(&table.base, &renderer);
	assert(!click_view(&table.base, 50, 10) && table.selected_row == 0);
	assert(click_view(&table.base, 50, 40) == table_view_get_cell(&table, 1) && table.selected_row == 0);
	view_destroy(&table.base);
	renderer_deinit(&renderer);
	printf("PASS: %s\n", __func__);
}

static char hover_log[64];

// 依次记录进入和离开，名称取背景色。
static void SDLCALL log_hover(GestureRecognizer *hover) {
	const View *view = hover->view;
	assert(view->hovered == (hover->state != GESTURE_ENDED));
	if (hover->state == GESTURE_CHANGED) return;
	const char text[] = {view->hovered ? '+' : '-', (char)view->background.color.r, '\0'};
	SDL_strlcat(hover_log, text, sizeof hover_log);
}

static View *hover_victim;
static void SDLCALL destroy_on_hover(GestureRecognizer *hover) {
	log_hover(hover);
	if (hover->state == GESTURE_BEGAN) view_destroy(hover_victim);
}

// 移动时立即更新，内容变化后在 view_update 中更新。
static bool hovers(View *root, const char *expected) {
	Uint64 next;
	view_update(root, SDL_GetTicksNS(), &next);
	bool same = SDL_strcmp(hover_log, expected) == 0;
	if (!same) printf("hover %s, expected %s\n", hover_log, expected);
	hover_log[0] = '\0';
	return same;
}

static void init_hover_box(View *view, char name, float width, float height) {
	init_colored_box(view, width, height);
	view->background = background_color((SDL_Color){(Uint8)name, 0, 0, 255});
	view_add_hover_gesture(view, log_hover);
}

static void test_view_hover(void) {
	View root, a, b, c, cover;
	Renderer renderer = {0};
	init_colored_box(&root, 200, 200);
	init_hover_box(&a, 'a', 100, 100);
	init_hover_box(&b, 'b', 40, 40);
	init_hover_box(&c, 'c', 100, 50);
	view_add_subview(&root, &a);
	view_add_subview(&a, &b);
	view_add_subview(&root, &c);
	view_layout(&root);
	assert(hovers(&root, "")); // 还不知道指针在哪里
	send_mouse(&root, SDL_EVENT_MOUSE_MOTION, 10, 10);
	assert(hovers(&root, "+a+b") && hovers(&root, "") && root.hovered);
	send_mouse(&root, SDL_EVENT_MOUSE_MOTION, 60, 60);
	assert(hovers(&root, "-b"));
	send_mouse(&root, SDL_EVENT_MOUSE_MOTION, 60, 120);
	assert(hovers(&root, "-a+c"));
	send_mouse(&root, SDL_EVENT_MOUSE_MOTION, 150, 120);
	assert(hovers(&root, "-c"));

	// 按住拖动时不变，松开后更新。
	send_mouse(&root, SDL_EVENT_MOUSE_MOTION, 60, 60);
	assert(hovers(&root, "+a"));
	send_mouse(&root, SDL_EVENT_MOUSE_BUTTON_DOWN, 60, 60);
	send_mouse(&root, SDL_EVENT_MOUSE_MOTION, 60, 120);
	assert(hovers(&root, ""));
	send_mouse(&root, SDL_EVENT_MOUSE_BUTTON_UP, 60, 120);
	assert(hovers(&root, "-a+c"));

	// 指针不动，内容移动、隐藏或被挡住。绘制之后会要求再更新一次。
	view_prepare_draw(&root, &renderer);
	assert(!renderer.animating);
	a.height = 150;
	view_layout(&root);
	view_prepare_draw(&root, &renderer);
	assert(renderer.animating && hovers(&root, "-c+a"));
	view_prepare_draw(&root, &renderer);
	assert(!renderer.animating);
	init_colored_box(&cover, 200, 200);
	cover.floating = true;
	view_add_subview(&root, &cover);
	view_layout(&root);
	assert(hovers(&root, "-a"));
	cover.hidden = true;
	assert(hovers(&root, "+a"));

	// 右键菜单打开时保持不变。
	Menu *menu = menu_create();
	menu_add_item(menu, "Open", NULL, 0);
	root.menu = menu;
	menu_right_click(&root, 60, 120);
	assert(menu->is_open && hovers(&root, ""));
	send_mouse(&root, SDL_EVENT_MOUSE_MOTION, 190, 190);
	assert(hovers(&root, "") && a.hovered);
	menu_cancel_tracking();
	assert(hovers(&root, "-a"));

	// 离开窗口。
	send_mouse(&root, SDL_EVENT_MOUSE_MOTION, 10, 10);
	assert(hovers(&root, "+a+b"));
	SDL_Event leave = {.type = SDL_EVENT_WINDOW_MOUSE_LEAVE};
	view_handle_event(&root, &leave);
	assert(hovers(&root, "-a-b") && !root.hovered);

	// 重新创建的视图地址相同，也会进入。回调里可以销毁其他视图。
	send_mouse(&root, SDL_EVENT_MOUSE_MOTION, 10, 10);
	assert(hovers(&root, "+a+b"));
	view_destroy(&b);
	init_hover_box(&b, 'b', 40, 40);
	view_add_subview(&a, &b);
	view_layout(&root);
	assert(hovers(&root, "+b"));
	send_mouse(&root, SDL_EVENT_MOUSE_MOTION, 60, 170);
	assert(hovers(&root, "-a-b+c"));
	a.gestures->action = destroy_on_hover;
	hover_victim = &b;
	send_mouse(&root, SDL_EVENT_MOUSE_MOTION, 10, 10);
	assert(hovers(&root, "-c+a") && !a.first_child);
	view_destroy(&root);
	menu_destroy(menu);
	renderer_deinit(&renderer);
	printf("PASS: %s\n", __func__);
}

// 滚动时，移到指针下面的视图立即进入。
static void test_view_hover_scroll(void) {
	ScrollView scroll;
	View boxes[4];
	Renderer renderer = {0};
	scroll_view_init(&scroll);
	scroll.base.sizing_rule_horizontal = scroll.base.sizing_rule_vertical = SIZING_RULE_FIXED;
	scroll.base.width = scroll.base.height = 100;
	for (int i = 0; i < 4; i++) {
		init_hover_box(&boxes[i], (char)('0' + i), 100, 60);
		view_add_subview(&scroll.base, &boxes[i]);
	}
	view_layout(&scroll.base);
	send_mouse(&scroll.base, SDL_EVENT_MOUSE_MOTION, 20, 30);
	assert(hovers(&scroll.base, "+0"));
	scroll_view_scroll_to(&scroll, 0, 60);
	view_prepare_draw(&scroll.base, &renderer);
	assert(renderer.animating && hovers(&scroll.base, "-0+1"));
	view_destroy(&scroll.base);
	renderer_deinit(&renderer);
	printf("PASS: %s\n", __func__);
}

// MARK: ---响应者---
static char touch_log[128];

static void log_touch(const View *view, char event) {
	const char text[] = {(char)view->background.color.r, event, ' ', '\0'};
	SDL_strlcat(touch_log, text, sizeof touch_log);
}

static bool SDLCALL accept_touch(View *view, Touch *touch) {
	assert(touch->view == view);
	log_touch(view, 'b');
	return true;
}

static bool SDLCALL ignore_touch(View *view, Touch *touch) {
	(void)touch;
	log_touch(view, 'i');
	return false;
}

static void SDLCALL log_moved(View *view, Touch *touch) {
	(void)touch;
	log_touch(view, 'm');
}

static void SDLCALL log_ended(View *view, Touch *touch) {
	(void)touch;
	log_touch(view, 'e');
}

static void SDLCALL log_cancelled(View *view, Touch *touch) {
	(void)touch;
	log_touch(view, 'c');
}

static bool logged(const char *expected) {
	bool same = SDL_strcmp(touch_log, expected) == 0;
	if (!same) printf("touches %s, expected %s\n", touch_log, expected);
	touch_log[0] = '\0';
	return same;
}

static GestureState pan_state;
static SDL_FPoint pan_translation;

static void SDLCALL record_pan(GestureRecognizer *pan) {
	pan_state = pan->state;
	pan_translation = pan->translation;
	log_touch(pan->view, "BCEX"[pan->state]);
}

static void SDLCALL count_tap(GestureRecognizer *tap) {
	(*(int *)tap->userdata)++;
}

// 只发送给指针下面的视图，不处理时交给外层，之后的移动和松开都发送给响应的视图。
static void test_responder_touches(void) {
	static const ViewResponder accepts = {.touch_began = accept_touch, .touch_moved = log_moved, .touch_ended = log_ended, .touch_cancelled = log_cancelled};
	static const ViewResponder ignores = {.touch_began = ignore_touch, .touch_moved = log_moved, .touch_ended = log_ended, .touch_cancelled = log_cancelled};
	View root, a, b, c;
	init_colored_box(&root, 300, 300);
	init_hover_box(&a, 'a', 200, 200);
	init_hover_box(&b, 'b', 100, 100);
	init_hover_box(&c, 'c', 100, 50);
	view_add_subview(&root, &a);
	view_add_subview(&a, &b);
	view_add_subview(&root, &c);
	a.responder = c.responder = &accepts;
	b.responder = &ignores;
	view_layout(&root);
	touch_log[0] = '\0';
	send_mouse(&root, SDL_EVENT_MOUSE_BUTTON_DOWN, 10, 10);
	send_mouse(&root, SDL_EVENT_MOUSE_MOTION, 10, 220); // 移到 c 上，仍然由 a 响应
	send_mouse(&root, SDL_EVENT_MOUSE_BUTTON_UP, 10, 220);
	assert(logged("bi ab am ae "));

	// 没有收到松开、从窗口中移除时取消，销毁后不再发送。
	send_mouse(&root, SDL_EVENT_MOUSE_BUTTON_DOWN, 10, 10);
	SDL_Event moved = {.motion = {.type = SDL_EVENT_MOUSE_MOTION, .x = 12, .y = 10}};
	view_handle_event(&root, &moved);
	assert(logged("bi ab ac "));
	send_mouse(&root, SDL_EVENT_MOUSE_BUTTON_DOWN, 10, 10);
	view_remove_from_superview(&a);
	send_mouse(&root, SDL_EVENT_MOUSE_MOTION, 20, 10);
	send_mouse(&root, SDL_EVENT_MOUSE_BUTTON_UP, 20, 10);
	assert(logged("bi ab ac "));
	view_layout(&root);
	send_mouse(&root, SDL_EVENT_MOUSE_BUTTON_DOWN, 10, 10);
	view_destroy(&c);
	send_mouse(&root, SDL_EVENT_MOUSE_BUTTON_UP, 10, 10);
	assert(logged("cb "));

	// 拖动手势。识别后，视图自己的响应被取消，除非关闭 cancels_touches_in_view。
	view_add_subview(&root, &a);
	view_layout(&root);
	GestureRecognizer *pan = view_add_pan_gesture(&a, record_pan);
	send_mouse(&root, SDL_EVENT_MOUSE_BUTTON_DOWN, 150, 150);
	send_mouse(&root, SDL_EVENT_MOUSE_MOTION, 152, 150);
	assert(logged("ab am "));
	send_mouse(&root, SDL_EVENT_MOUSE_MOTION, 170, 160);
	assert(logged("am ac aB ") && pan_translation.x == 20 && pan_translation.y == 10);
	send_mouse(&root, SDL_EVENT_MOUSE_MOTION, 140, 160);
	send_mouse(&root, SDL_EVENT_MOUSE_BUTTON_UP, 140, 160);
	assert(logged("aC aE ") && pan_state == GESTURE_ENDED && pan_translation.x == -10);
	pan->cancels_touches_in_view = false;
	send_mouse(&root, SDL_EVENT_MOUSE_BUTTON_DOWN, 150, 150);
	send_mouse(&root, SDL_EVENT_MOUSE_MOTION, 170, 150);
	send_mouse(&root, SDL_EVENT_MOUSE_BUTTON_UP, 170, 150);
	assert(logged("ab am aB aE ae "));

	// 按钮上的点击手势代替按钮自己的点击，需要双击时第二次才响应。
	Button button;
	int clicks = 0, taps = 0;
	button_init(&button, "OK");
	button_set_action(&button, count_click, &clicks, NULL);
	view_add_subview(&root, &button.base);
	view_layout(&root);
	float x = button.base.x + 5, y = button.base.y + 5;
	click_at(&root, x, y);
	GestureRecognizer *tap = view_add_tap_gesture(&button.base, count_tap);
	tap->userdata = &taps;
	click_at(&root, x, y);
	assert(clicks == 1 && taps == 1 && !button.pressed && !button.tracking);
	tap->taps_required = 2;
	click_at(&root, x, y);
	assert(clicks == 2 && taps == 1);
	SDL_Event second = {.button = {.type = SDL_EVENT_MOUSE_BUTTON_DOWN, .button = SDL_BUTTON_LEFT, .x = x, .y = y, .clicks = 2}};
	view_handle_event(&root, &second);
	second.type = SDL_EVENT_MOUSE_BUTTON_UP;
	view_handle_event(&root, &second);
	assert(clicks == 2 && taps == 2);
	view_remove_gesture(&button.base, tap);
	click_at(&root, x, y);
	assert(clicks == 3 && taps == 2 && !button.base.gestures);
	view_destroy(&root);
	printf("PASS: %s\n", __func__);
}

// 第一响应者不处理的按键交给外层：行中的按钮有焦点时，方向键仍然移动列表的选择。
static View *SDLCALL create_button_cell(TableView *table, int row) {
	(void)table;
	(void)row;
	View *cell = view_create();
	Button *button = button_create("OK");
	button->base.focus_rule = FOCUS_ALWAYS;
	view_add_subview(cell, &button->base);
	view_release(&button->base);
	return cell;
}

static void test_responder_keys(void) {
	TableView table;
	table_view_init(&table);
	table.row_count = count_five;
	table.cell_for_row = create_button_cell;
	table.row_height = 30;
	table.base.sizing_rule_horizontal = table.base.sizing_rule_vertical = SIZING_RULE_FIXED;
	table.base.width = table.base.height = 200;
	View *root = &table.base;
	view_layout(root);
	Renderer renderer = {0};
	view_prepare_draw(root, &renderer);
	table_view_select(&table, 1);
	View *button = table_view_get_cell(&table, 1)->first_child;
	assert(view_become_first_responder(button) && button->is_first_responder && view_get_first_responder(root) == button);
	send_key(root, SDLK_DOWN, 0, false);
	assert(table.selected_row == 2 && button->is_first_responder);
	assert(!view_resign_first_responder(root) && view_resign_first_responder(button) && !view_get_first_responder(root));
	send_key(root, SDLK_DOWN, 0, false);
	assert(table.selected_row == 2);
	assert(view_become_first_responder(root) && send_key(root, SDLK_UP, 0, false) && table.selected_row == 1);

	// 列表是最外层的视图，菜单打开时重新读取，菜单仍在最上面。
	Menu *menu = menu_create();
	menu_add_item(menu, "Open", NULL, 0);
	table.base.menu = menu;
	menu_right_click(root, 150, 40);
	const View *window = root->last_child;
	assert(menu->is_open && window->floating && table.clicked_row == 1);
	table_view_reload(&table);
	view_layout(root);
	view_prepare_draw(root, &renderer);
	assert(root->last_child == window && window->prev_sibling && menu->is_open);
	menu_cancel_tracking();
	menu_destroy(menu);
	view_destroy(root);
	renderer_deinit(&renderer);
	printf("PASS: %s\n", __func__);
}
