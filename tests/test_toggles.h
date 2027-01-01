#pragma once
#include "Controls/Button.h"
#include "Controls/Slider.h"
#include "Controls/Switch.h"
#include "test_capture.h"
#include "test_view_draw.h"

static bool same_color(SDL_Color a, SDL_Color b, int tolerance) {
	return SDL_abs(a.r - b.r) <= tolerance && SDL_abs(a.g - b.g) <= tolerance && SDL_abs(a.b - b.b) <= tolerance && SDL_abs(a.a - b.a) <= tolerance;
}

// 期望的数值为 AppKit 的几层颜色依次叠加的结果。
static void test_control_colors(void) {
	for (int dark = 0; dark < 2; dark++) {
		Uint8 level = dark ? 255 : 0;
		SDL_Color accent = color_resolve(COLOR_ACCENT, dark);
		ControlFill fill = {.accented = true, .enabled = true};
		assert(same_color(control_get_fill_color(fill, dark), (SDL_Color){level, level, level, 25}, 0));
		fill.pressed = 1; // 两层 9.8%
		assert(same_color(control_get_fill_color(fill, dark), (SDL_Color){level, level, level, 48}, 1));
		fill.pressed = 0;
		fill.on = 1; // 中间一层透出来 1/4
		SDL_Color on = control_get_fill_color(fill, dark);
		assert(on.a == 255 && is_close(on.r, accent.r + (level - accent.r) * 0.098f * 0.25f, 1.1f) && is_close(on.b, accent.b + (level - accent.b) * 0.098f * 0.25f, 1.1f));
		fill.on = 1.2f; // 回弹时超出
		assert(same_color(control_get_fill_color(fill, dark), on, 0));
		fill.on = 1;
		fill.accented = false;
		assert(same_color(control_get_fill_color(fill, dark), (SDL_Color){level, level, level, 36}, 1));
		assert(same_color(control_get_mark_color(fill, dark), color_resolve(COLOR_LABEL, dark), 0));
		fill.enabled = false;
		assert(same_color(control_get_fill_color(fill, dark), (SDL_Color){level, level, level, 18}, 1));
		assert(same_color(control_get_mark_color(fill, dark), color_resolve(COLOR_TERTIARY_LABEL, dark), 0));
	}
	// 只有黄色的强调色上面用黑色的对勾，其他为 AppKit 的强调色。
	const SDL_Color accents[] = {{0, 122, 255, 255}, {149, 61, 150, 255}, {247, 79, 158, 255}, {224, 56, 62, 255}, {247, 130, 27, 255}, {98, 186, 70, 255}, {140, 140, 140, 255}};
	for (size_t i = 0; i < SDL_arraysize(accents); i++) assert(color_get_luminance(accents[i]) < 0.5f);
	assert(color_get_luminance((SDL_Color){255, 199, 38, 255}) > 0.5f);
	printf("PASS: %s\n", __func__);
}

static void click_toggle(View *root, float x, float y) {
	send_mouse(root, SDL_EVENT_MOUSE_MOTION, x, y);
	send_mouse(root, SDL_EVENT_MOUSE_BUTTON_DOWN, x, y);
	send_mouse(root, SDL_EVENT_MOUSE_BUTTON_UP, x, y);
}

static ControlState state_in_click;

static void SDLCALL note_state(Button *button, void *context) {
	state_in_click = button->state;
	++*(int *)context;
}

typedef struct ButtonActionTest {
	int calls, releases;
	ControlState state;
} ButtonActionTest;

static void SDLCALL note_button_action(Button *button, void *context) {
	ButtonActionTest *test = context;
	test->calls++;
	test->state = button->state;
}

static void SDLCALL release_button_context(void *context) {
	((ButtonActionTest *)context)->releases++;
}

static void SDLCALL clear_nested_action(Button *button, void *context) {
	ButtonActionTest *test = context;
	if (++test->calls == 1) button_perform_click(button);
	else button_set_action(button, NULL, NULL, NULL);
	assert(!test->releases); // 里面清除动作，外面仍然可以使用 context
}

static void SDLCALL destroy_action_button(Button *button, void *context) {
	ButtonActionTest *test = context;
	test->calls++;
	view_destroy(button_as_view(button));
	assert(!test->releases);
}

static void test_button_action(void) {
	ButtonActionTest first = {0}, nested = {0}, last = {0};
	Button *button = button_create_checkbox(NULL);
	button_set_action(button, note_button_action, &first, release_button_context);
	View *view = button_as_view(button);
	view_layout(view);
	assert(button_is_enabled(button));
	click_toggle(view, 5, 5);
	assert(first.calls == 1 && first.state == CONTROL_STATE_ON && !first.releases);
	send_mouse(view, SDL_EVENT_MOUSE_BUTTON_DOWN, 5, 5);
	assert(button->pressed);
	button_set_enabled(button, false);
	button_perform_click(button);
	assert(!button_is_enabled(button) && !button->pressed && first.calls == 1 && button->state == CONTROL_STATE_ON);
	button_set_enabled(button, true);
	send_mouse(view, SDL_EVENT_MOUSE_BUTTON_UP, 5, 5); // 按住时关闭，重新开启后松开不算点击
	assert(first.calls == 1);
	button_perform_click(button);
	assert(first.calls == 2 && first.state == CONTROL_STATE_OFF);

	// 替换后立即释放旧的动作，递归调用中清除的动作在最外层返回时释放。
	button_set_action(button, clear_nested_action, &nested, release_button_context);
	assert(first.releases == 1 && !nested.releases);
	button_perform_click(button);
	assert(nested.calls == 2 && nested.releases == 1 && button->state == CONTROL_STATE_OFF);
	button_perform_click(button); // 清除动作后点击只切换状态
	assert(first.calls == 2 && nested.calls == 2 && button->state == CONTROL_STATE_ON);
	button_set_action(button, destroy_action_button, &last, release_button_context);
	button_perform_click(button);
	assert(last.calls == 1 && last.releases == 1 && first.releases == 1 && nested.releases == 1);

	ButtonActionTest unused = {0};
	button = button_create(NULL);
	button_set_action(button, note_button_action, &unused, release_button_context);
	view_destroy(button_as_view(button));
	assert(!unused.calls && unused.releases == 1);
	printf("PASS: %s\n", __func__);
}

static void test_check_box(void) {
	int clicks = 0;
	View root;
	Button box;
	init_box(&root, 200, 100);
	// 没有标题时只有方框，大小与 NSButton 相同。
	const float lengths[] = {[CONTROL_SIZE_REGULAR] = 16, [CONTROL_SIZE_SMALL] = 14, [CONTROL_SIZE_MINI] = 12, [CONTROL_SIZE_LARGE] = 18, [CONTROL_SIZE_EXTRA_LARGE] = 18};
	for (int i = 0; i < CONTROL_SIZE_COUNT; i++) {
		button_init(&box, NULL);
		button_set_type(&box, BUTTON_TYPE_SWITCH);
		button_set_control_size(&box, (ControlSize)i);
		view_layout(&box.base);
		assert(box.base.width == lengths[i] && box.base.height == lengths[i]);
		button_deinit(&box);
	}

	button_init(&box, "Title");
	button_set_type(&box, BUTTON_TYPE_SWITCH);
	button_set_action(&box, note_state, &clicks, NULL);
	view_add_subview(&root, &box.base);
	view_layout(&root);
	assert(box.label.base.x == box.base.x + 22 && box.base.height == SDL_max(16, box.label.base.height) && box.state == CONTROL_STATE_OFF);

	// 点击方框和标题都可以，调用动作 时已经改变。移到外面松开不改变。
	click_toggle(&root, 5, 5);
	assert(clicks == 1 && box.state == CONTROL_STATE_ON && state_in_click == CONTROL_STATE_ON);
	click_toggle(&root, 30, 5);
	assert(clicks == 2 && box.state == CONTROL_STATE_OFF && state_in_click == CONTROL_STATE_OFF);
	assert(press_and_release(&root, &clicks, (SDL_FPoint){5, 5}, (SDL_FPoint[]){{5, 60}}, 1) == 0 && box.state == CONTROL_STATE_OFF);
	// 半选只由程序设置，点击之后为选中。程序设置时不调用动作。
	button_set_state(&box, CONTROL_STATE_MIXED);
	assert(clicks == 2 && box.state == CONTROL_STATE_MIXED);
	click_toggle(&root, 5, 5);
	assert(clicks == 3 && box.state == CONTROL_STATE_ON);
	click_toggle(&root, 5, 5);
	assert(clicks == 4 && box.state == CONTROL_STATE_OFF);

	// 空格切换，关闭后都不响应。
	box.base.focus_rule = FOCUS_ALWAYS;
	view_become_first_responder(&box.base);
	assert(send_key(&root, SDLK_SPACE, 0, false) && clicks == 5 && box.state == CONTROL_STATE_ON);
	box.enabled = false;
	click_toggle(&root, 5, 5);
	assert(!send_key(&root, SDLK_SPACE, 0, false) && clicks == 5 && box.state == CONTROL_STATE_ON);

	// 普通按钮的状态不变，可以换回来。
	button_set_type(&box, BUTTON_TYPE_PUSH);
	box.enabled = true;
	view_layout(&root);
	assert(box.base.height == 24 && box.label.base.x == box.base.x + 12 && box.base.corner_radius.top_left == 6);
	click_toggle(&root, 5, 5);
	assert(clicks == 6 && box.state == CONTROL_STATE_ON);
	button_deinit(&box);
	printf("PASS: %s\n", __func__);
}

static void test_check_box_draw(void) {
	Renderer r = {0};
	Button box;
	button_init(&box, NULL);
	button_set_type(&box, BUTTON_TYPE_SWITCH);
	view_layout(&box.base);
	bool ok = view_prepare_draw(&box.base, &r);
	assert(ok && r.view_count == 1 && r.views[0].rect[2] == 16 && r.views[0].corner_radius[0] == 5.5f && is_close(r.views[0].color[3], 0.098f, 0.001f));
	// 半选为正中的横线。
	button_set_state(&box, CONTROL_STATE_MIXED);
	ok = view_prepare_draw(&box.base, &r);
	const float *dash = r.views[1].rect;
	assert(ok && r.view_count == 2 && dash[0] == 4.75f && dash[1] == 7 && dash[2] == 6.5f && dash[3] == 2 && r.views[1].corner_radius[0] == 1);
	// 单选按钮为正圆和圆点。
	button_set_type(&box, BUTTON_TYPE_RADIO);
	button_set_state(&box, CONTROL_STATE_ON);
	view_layout(&box.base);
	ok = view_prepare_draw(&box.base, &r);
	const float *dot = r.views[1].rect;
	assert(ok && r.view_count == 2 && r.views[0].corner_radius[0] == 8 && dot[0] == 5.5f && dot[1] == 5.5f && dot[2] == 5);

	// 焦点框只围绕方框，不包括标题。
	button_set_type(&box, BUTTON_TYPE_SWITCH);
	box.base.focus_rule = FOCUS_ALWAYS;
	box.base.width = 100;
	box.base.height = 30;
	view_become_first_responder(&box.base);
	button_set_state(&box, CONTROL_STATE_OFF);
	ok = view_prepare_draw(&box.base, &r);
	const float *ring = r.views[1].rect;
	assert(ok && r.view_count == 2 && ring[0] == -3 && ring[1] == 4 && ring[2] == 22 && ring[3] == 22 && r.views[1].corner_radius[0] == 8.5f);
	button_deinit(&box);
	renderer_deinit(&r);
	printf("PASS: %s\n", __func__);
}

// 真正画出来的对勾，以及按住开关时看到的轨道。数值为浅色外观、标准大小，每个逻辑单位 2 个像素。
static void test_toggle_pixels(void) {
	Renderer *r = create_offscreen();
	if (!r) {
		printf("SKIP: %s，没有可用的显卡\n", __func__);
		return;
	}
	View root;
	Button box;
	Switch control;
	init_box(&root, 100, 100);
	root.background = background_color((SDL_Color){255, 255, 255, 255});
	root.appearance = APPEARANCE_LIGHT;
	root.padding = (EdgeInset){.top = 10, .left = 10};
	root.spacing = 14;
	button_init(&box, NULL);
	button_set_type(&box, BUTTON_TYPE_SWITCH);
	button_set_state(&box, CONTROL_STATE_ON);
	switch_init(&control);
	view_add_subview(&root, &box.base);
	view_add_subview(&root, &control.base);
	view_layout(&root);
	assert(control.base.y == 40);
	const ControlFill fill = {.on = 1, .accented = true, .enabled = true};
	SDL_Color on = control_get_fill_color(fill, false), mark = control_get_mark_color(fill, false);
	SDL_Surface *surface = view_cache_display(&root, r, 2);
	assert(surface && box.check_cache && pixel_is(surface, 20 + 4, 20 + 16, on.r, on.g, on.b, 255)); // 对勾左边
	assert(pixel_is(surface, 20 + 13, 20 + 24, mark.r, mark.g, mark.b, 255) && pixel_is(surface, 21, 21, 255, 255, 255, 255)); // 最低处和圆角外面
	assert(pixel_is(surface, 20 + 32, 80 + 24, 255, 255, 255, 255)); // 白色的滑块
	SDL_DestroySurface(surface);

	// 关闭时按住：玻璃里面的轨道变小，边缘以外仍然是底色，不是白色的滑块。
	control.lift = 1;
	const ControlFill held = {.pressed = 1, .accented = true, .enabled = true};
	SDL_Color track = control_get_fill_color(held, false);
	float gray = 255 - track.a;
	surface = view_cache_display(&root, r, 2);
	SDL_FColor center = get_pixel(surface, 20 + 36, 80 + 24), above = get_pixel(surface, 20 + 36, 80 + 2);
	assert(is_close(center.r * 255, gray, 3) && above.r > 0.97f); // 轨道的上边缘在玻璃中移到了下面
	if (renderer_supports_liquid(r)) assert(get_pixel(surface, 20 + 100, 80 + 24).r * 255 < gray + 2);
	assert(get_pixel(surface, 8, 80 + 24).r > 0.97f); // 靠近窗口的边缘，折射取到窗口以外时为边缘的颜色，不是黑色
	SDL_DestroySurface(surface);
	button_deinit(&box);
	view_destroy(&root);
	destroy_offscreen(r);
	printf("PASS: %s\n", __func__);
}

// 只比较组的地址，不比较内容。相同的动作和上下文不隐含分组。
static void test_radio_groups(void) {
	int clicks = 0, groups[2] = {0};
	View root, group;
	Button buttons[7];
	init_box(&root, 200, 300);
	view_init(&group);
	for (int i = 0; i < 7; i++) {
		button_init(&buttons[i], NULL);
		button_set_type(&buttons[i], BUTTON_TYPE_RADIO);
		if (i != 2) button_set_action(&buttons[i], note_state, &clicks, NULL);
		if (i < 3 || i == 6) button_set_radio_group(&buttons[i], &groups[0]);
		else if (i == 3) button_set_radio_group(&buttons[i], &groups[1]);
		view_add_subview(i == 6 ? &group : &root, &buttons[i].base);
	}
	view_add_subview(&root, &group);
	view_layout(&root);
	#define CLICK_RADIO(i) click_toggle(&root, buttons[i].base.x + 5, buttons[i].base.y + 5)
	for (int i = 3; i < 7; i++) CLICK_RADIO(i); // 不同组、未分组和不同父视图的都不影响
	for (int i = 3; i < 7; i++) assert(buttons[i].state == CONTROL_STATE_ON);
	clicks = 0;
	CLICK_RADIO(0);
	CLICK_RADIO(1);
	assert(clicks == 2 && !buttons[0].state && buttons[1].state && !buttons[2].state);
	CLICK_RADIO(1); // 再点不会取消，仍然调用
	assert(clicks == 3 && buttons[1].state == CONTROL_STATE_ON);
	button_set_state(&buttons[2], CONTROL_STATE_ON); // 程序设置时也取消其他的，但不调用
	assert(clicks == 3 && !buttons[1].state && buttons[2].state);
	button_set_state(&buttons[2], CONTROL_STATE_OFF); // 可以都不选
	assert(!buttons[0].state && !buttons[1].state && !buttons[2].state);
	for (int i = 3; i < 7; i++) assert(buttons[i].state == CONTROL_STATE_ON);
	#undef CLICK_RADIO

	// 替换或清除动作不会改变分组，没有动作的按钮也可以互斥。
	ButtonActionTest action = {0};
	button_set_action(&buttons[0], note_button_action, &action, NULL);
	button_set_action(&buttons[1], NULL, NULL, NULL);
	button_perform_click(&buttons[0]);
	button_perform_click(&buttons[1]);
	assert(action.calls == 1 && clicks == 3 && !buttons[0].state && buttons[1].state);

	// 退出分组后互不影响，换组后只取消新组的选中状态。
	button_set_radio_group(&buttons[1], NULL);
	button_perform_click(&buttons[0]);
	assert(buttons[0].state && buttons[1].state && buttons[3].state && buttons[6].state);
	button_set_radio_group(&buttons[0], &groups[1]);
	button_perform_click(&buttons[0]);
	assert(buttons[0].state && buttons[1].state && !buttons[3].state && buttons[4].state && buttons[5].state && buttons[6].state);
	for (int i = 0; i < 7; i++) button_deinit(&buttons[i]);
	printf("PASS: %s\n", __func__);
}

static int switch_changes;

static void SDLCALL count_switch_change(Switch *control) {
	(void)control;
	switch_changes++;
}

static void SDLCALL destroy_switch(Switch *control) {
	switch_changes++;
	view_destroy(&control->base);
}

// 按下，依次移动到 path，再松开。
static void drag_switch(View *root, SDL_FPoint from, const float *path, int count) {
	send_mouse(root, SDL_EVENT_MOUSE_MOTION, from.x, from.y);
	send_mouse(root, SDL_EVENT_MOUSE_BUTTON_DOWN, from.x, from.y);
	float x = from.x;
	for (int i = 0; i < count; i++) send_mouse(root, SDL_EVENT_MOUSE_MOTION, x = from.x + path[i], from.y);
	send_mouse(root, SDL_EVENT_MOUSE_BUTTON_UP, x, from.y);
}

// 期望的结果由 NSSwitch 得到。
static void test_switch(void) {
	View root;
	Switch control;
	init_box(&root, 200, 100);
	root.padding = (EdgeInset){.top = 20, .left = 50};
	const Size sizes[] = {[CONTROL_SIZE_REGULAR] = {54, 24}, [CONTROL_SIZE_SMALL] = {44, 20}, [CONTROL_SIZE_MINI] = {36, 16}, [CONTROL_SIZE_LARGE] = {64, 28}, [CONTROL_SIZE_EXTRA_LARGE] = {64, 28}};
	for (int i = 0; i < CONTROL_SIZE_COUNT; i++) {
		switch_init(&control);
		switch_set_control_size(&control, (ControlSize)i);
		view_layout(&control.base);
		assert(control.base.width == sizes[i].width && control.base.height == sizes[i].height);
	}
	switch_init(&control);
	control.on_change = count_switch_change;
	view_add_subview(&root, &control.base);
	view_layout(&root);
	switch_changes = 0;
	const SDL_FPoint off = {68, 32}, on = {86, 32}; // 滑块的中心

	// 从关开始，朝另一边移动的距离，以及松开后的状态。
	const struct { float path[5]; int count; bool toggles; } drags[] = {
		{{0}, 0, true}, {{3}, 1, true}, {{8}, 1, true}, {{12}, 1, true}, {{40}, 1, true}, {{-17}, 1, true}, {{-19}, 1, false}, {{-40}, 1, false},
		{{8, 0}, 2, true}, {{9, 0}, 2, false}, {{18, 9.5f}, 2, true}, {{18, 8}, 2, false}, {{6, 12, 8, 2, -3}, 5, false}, {{-6, -12, 0, 6}, 4, true}
	};
	for (size_t i = 0; i < SDL_arraysize(drags); i++) {
		for (int side = 0; side < 2; side++) {
			switch_set_state(&control, side ? CONTROL_STATE_ON : CONTROL_STATE_OFF);
			switch_changes = 0;
			float path[5];
			for (int k = 0; k < drags[i].count; k++) path[k] = side ? -drags[i].path[k] : drags[i].path[k];
			drag_switch(&root, side ? on : off, path, drags[i].count);
			bool toggled = (control.state == CONTROL_STATE_ON) != side;
			assert(toggled == drags[i].toggles && switch_changes == toggled && !control.tracking && control.position == control.state && control.lift == 0);
		}
	}
	// 拖动途中 state 不变，被接管时恢复。
	switch_set_state(&control, CONTROL_STATE_OFF);
	switch_changes = 0;
	send_mouse(&root, SDL_EVENT_MOUSE_BUTTON_DOWN, off.x, off.y);
	send_mouse(&root, SDL_EVENT_MOUSE_MOTION, off.x + 12, off.y);
	assert(control.shows_on && control.position == 1 && control.lift == 1 && control.state == CONTROL_STATE_OFF);
	assert(control.base.responder->can_cancel_tracking(&control.base, NULL, true) && !control.base.responder->can_cancel_tracking(&control.base, NULL, false));
	view_cancel_touch();
	assert(!control.tracking && control.position == 0 && control.lift == 0 && control.state == CONTROL_STATE_OFF && !switch_changes);

	// 按键：空格切换，方向键关闭和打开。
	control.base.focus_rule = FOCUS_ALWAYS;
	assert(!send_key(&root, SDLK_SPACE, 0, false));
	view_become_first_responder(&control.base);
	const struct { SDL_Keycode key; bool repeats; ControlState state; int changes; } keys[] = {
		{SDLK_SPACE, false, CONTROL_STATE_ON, 1}, {SDLK_SPACE, true, CONTROL_STATE_ON, 1}, {SDLK_RIGHT, false, CONTROL_STATE_ON, 1},
		{SDLK_LEFT, false, CONTROL_STATE_OFF, 2}, {SDLK_LEFT, false, CONTROL_STATE_OFF, 2}, {SDLK_RIGHT, false, CONTROL_STATE_ON, 3}
	};
	for (size_t i = 0; i < SDL_arraysize(keys); i++) {
		send_key(&root, keys[i].key, 0, keys[i].repeats);
		assert(control.state == keys[i].state && switch_changes == keys[i].changes);
	}
	control.enabled = false;
	click_toggle(&root, on.x, on.y);
	assert(!send_key(&root, SDLK_SPACE, 0, false) && control.state == CONTROL_STATE_ON && switch_changes == 3);

	// 回调里可以销毁开关自己。
	Switch *temporary = switch_create();
	assert(temporary);
	temporary->on_change = destroy_switch;
	view_add_subview(&root, &temporary->base);
	view_release(&temporary->base);
	view_layout(&root);
	click_toggle(&root, temporary->base.x + 10, temporary->base.y + 10);
	assert(switch_changes == 4 && root.last_child == &control.base);
	view_destroy(&root);
	printf("PASS: %s\n", __func__);
}

static void test_switch_draw(void) {
	Renderer r = {0};
	View root;
	Switch control;
	init_box(&root, 200, 100);
	root.background.color.a = 0;
	root.padding = (EdgeInset){.top = 20, .left = 50};
	switch_init(&control);
	view_add_subview(&root, &control.base);
	view_layout(&root);
	Uint64 now = SDL_NS_PER_SECOND, next;
	view_update(&root, now, &next);
	bool ok = view_prepare_draw(&root, &r);
	// 轨道、白色的滑块和两层阴影。
	assert(ok && r.view_count == 2 && r.shadow_count == 2 && !r.list.glass_count && r.views[0].corner_radius[0] == 12);
	assert(r.views[1].rect[0] == 52 && r.views[1].rect[1] == 22 && r.views[1].rect[2] == 32 && r.views[1].rect[3] == 20 && r.views[1].corner_radius[0] == 10);

	// 按住 0.2 秒后全部变成玻璃，中心不变。一半时两者都在，没有离屏纹理，否则玻璃看不到轨道。
	send_mouse(&root, SDL_EVENT_MOUSE_BUTTON_DOWN, 68, 32);
	ok = view_prepare_draw(&root, &r);
	view_update(&root, now += SDL_MS_TO_NS(16), &next); // 绘制后才开始计时
	ok = ok && view_prepare_draw(&root, &r);
	view_update(&root, now += SDL_MS_TO_NS(100), &next);
	ok = ok && view_prepare_draw(&root, &r);
	assert(ok && r.view_count == 2 && r.list.glass_count == 1 && !r.list.group_count);
	assert(is_close(r.views[1].rect[2], 41, 0.1f) && is_close(r.views[1].opacity, 0.5f, 0.02f) && is_close(r.list.glasses[0].liquid.opacity, 0.5f, 0.02f));
	view_update(&root, now += SDL_MS_TO_NS(150), &next);
	ok = view_prepare_draw(&root, &r);
	const LiquidUniform *liquid = &r.list.glasses[0].liquid;
	assert(ok && r.view_count == 1 && r.list.glass_count == 1 && is_close(liquid->rects[0][0], 43, 0.01f) && is_close(liquid->rects[0][1], 16.5f, 0.01f));
	assert(liquid->rects[0][2] == 50 && liquid->rects[0][3] == 31 && liquid->refraction == -7.75f && liquid->height == 31 && liquid->black == 0 && liquid->white == 1);

	// 松开后同时移动和变回白色，略微超出再回来。
	send_mouse(&root, SDL_EVENT_MOUSE_BUTTON_UP, 68, 32);
	assert(control.state == CONTROL_STATE_ON);
	float farthest = 0;
	for (int i = 0; i < 120; i++) {
		ok = ok && view_prepare_draw(&root, &r);
		farthest = SDL_max(farthest, r.view_count > 1 ? r.views[1].rect[0] + r.views[1].rect[2] / 2 : 0);
		view_update(&root, now += SDL_NS_PER_SECOND / 60, &next);
	}
	assert(ok && r.view_count == 2 && !r.list.glass_count && r.views[1].rect[0] == 70 && r.views[1].rect[2] == 32 && farthest > 86.4f && farthest < 87.2f);
	assert(next == VIEW_UPDATE_NEVER && control.position == 1);

	// 不在动画中设置时立即到位。
	switch_set_state(&control, CONTROL_STATE_OFF);
	ok = view_prepare_draw(&root, &r);
	assert(ok && r.views[1].rect[0] == 52 && is_close(r.views[0].color[3], 0.098f, 0.001f));

	// 视图比开关大时在正中，焦点框围绕轨道。
	control.base.sizing_rule_horizontal = control.base.sizing_rule_vertical = SIZING_RULE_FIXED;
	control.base.width = 64;
	control.base.height = 34;
	control.base.focus_rule = FOCUS_ALWAYS;
	view_layout(&root);
	view_become_first_responder(&control.base);
	ok = view_prepare_draw(&root, &r);
	const float *ring = r.views[2].rect;
	assert(ok && r.view_count == 3 && r.views[0].rect[0] == 55 && r.views[0].rect[1] == 25 && ring[0] == 52 && ring[1] == 22 && ring[2] == 60 && ring[3] == 30);
	renderer_deinit(&r);
	view_destroy(&root);
	printf("PASS: %s\n", __func__);
}

static void test_control_accessibility(void) {
	Button button;
	Switch control;
	button_init(&button, "Title");
	switch_init(&control);
	const AccessibilityRole roles[] = {ACCESSIBILITY_ROLE_BUTTON, ACCESSIBILITY_ROLE_CHECK_BOX, ACCESSIBILITY_ROLE_RADIO_BUTTON};
	const ControlState states[] = {CONTROL_STATE_OFF, CONTROL_STATE_MIXED, CONTROL_STATE_ON};
	const float values[] = {0, 2, 1}; // 与 NSButton 的 accessibilityValue 相同
	for (int i = 0; i < 3; i++) {
		AccessibilityElement element = {0};
		button_set_type(&button, (ButtonType)i);
		button_set_state(&button, states[i]);
		button.enabled = i != 2;
		button.base.view_class->get_accessibility(&button.base, &element);
		assert(element.role == roles[i] && element.value == values[i] && element.enabled == (i != 2) && SDL_strcmp(element.label, "Title") == 0);
	}
	AccessibilityElement element = {0};
	switch_set_state(&control, CONTROL_STATE_ON);
	control.base.view_class->get_accessibility(&control.base, &element);
	assert(element.role == ACCESSIBILITY_ROLE_SWITCH && element.value == 1 && element.enabled && !element.label);
	button_deinit(&button);
	printf("PASS: %s\n", __func__);
}

// 窗口激活或者不再激活时，画面用到激活状态的才需要重新绘制，包括自己写的视图。
static bool SDLCALL draw_active_state(const View *view, ViewDrawContext *ctx) {
	(void)view;
	view_window_is_active(ctx);
	return true;
}

static void test_window_state_redraw(void) {
	static const ViewClass own_class = {.draw_content = draw_active_state};
	Renderer r = {0};
	View root, own;
	Button button;
	Switch control;
	Slider slider;
	init_box(&root, 200, 200);
	init_box(&own, 20, 20);
	own.view_class = &own_class;
	button_init(&button, NULL);
	switch_init(&control);
	slider_init(&slider);
	View *views[] = {&button.base, &button.base, &control.base, &slider.base, &own};
	const SDL_Event events[] = {{.type = SDL_EVENT_WINDOW_FOCUS_GAINED}, {.type = SDL_EVENT_WINDOW_FOCUS_LOST}};
	slider_set_value(&slider, 0.5);
	for (size_t i = 0; i < SDL_arraysize(views); i++) {
		if (i == 1) button_set_type(&button, BUTTON_TYPE_SWITCH);
		view_add_subview(&root, views[i]);
		view_layout(&root);
		bool ok = view_prepare_draw(&root, &r);
		assert(ok);
		drain_display(&root);
		for (int k = 0; k < 2; k++) {
			bool redraws = view_handle_event(&root, &events[k]);
			assert(redraws == (i > 0)); // 普通按钮不变
		}
		view_remove_from_superview(views[i]);
	}
	button_deinit(&button);
	renderer_deinit(&r);
	view_destroy(&root);
	printf("PASS: %s\n", __func__);
}
