#pragma once
#include "Controls/ProgressIndicator.h"
#include "Controls/Slider.h"
#include "test_toggles.h"

static int slider_changes, slider_tracking_changes;

static void SDLCALL count_slider_change(Slider *slider) {
	slider_changes++;
	slider_tracking_changes += slider->tracking;
}

static void SDLCALL destroy_slider(Slider *slider) {
	slider_changes++;
	view_destroy(&slider->base);
}

// 长 200，占据 (50, 20) 到 (250, 36)。
static void init_slider(View *root, Slider *slider) {
	init_box(root, 300, 200);
	root->background.color.a = 0;
	root->padding = (EdgeInset){.top = 20, .left = 50, .right = 50};
	slider_init(slider);
	slider->on_change = count_slider_change;
	view_add_subview(root, &slider->base);
	view_layout(root);
	slider_changes = slider_tracking_changes = 0;
}

static bool close_to(double a, double b) {
	return SDL_fabs(a - b) < 1e-4;
}

// 期望的数值由 NSSlider 得到。
static void test_slider_drag(void) {
	View root;
	Slider slider;
	init_slider(&root, &slider);
	assert(slider.base.width == 200 && slider.base.height == 16);
	const struct { float down, path[3]; int count, ticks; bool only; double value; int changes; } drags[] = {
		{40, {40}, 1, 0, false, 0.1667, 2},       // 点轨道，滑钮的中心移到指针处。按下和松开时各调用一次
		{100, {110, 120}, 2, 0, false, 0.6111, 4}, // 按在滑钮上不跳动
		{106, {116}, 1, 0, false, 0.5556, 3},
		{100, {100}, 1, 0, false, 0.5, 2},
		{0, {0}, 1, 0, false, 0, 2},
		{40, {50, 60}, 2, 0, false, 0.2778, 4},
		{100, {-500}, 1, 0, false, 0, 3},
		{75, {75, 90, 105}, 3, 5, false, 0.5278, 4}, // 有刻度时仍然可以停在中间
		{75, {75, 90, 105}, 3, 5, true, 0.5, 3}
	};
	for (size_t i = 0; i < SDL_arraysize(drags); i++) {
		slider.tick_mark_count = drags[i].ticks;
		slider.allows_tick_mark_values_only = drags[i].only;
		for (int continuous = 0; continuous < 2; continuous++) {
			slider.continuous = continuous;
			slider_set_value(&slider, 0.5);
			slider_changes = slider_tracking_changes = 0;
			float path[3];
			for (int k = 0; k < drags[i].count; k++) path[k] = drags[i].path[k] - drags[i].down;
			drag_switch(&root, (SDL_FPoint){50 + drags[i].down, 28}, path, drags[i].count);
			assert(close_to(slider.value, drags[i].value) && !slider.tracking && slider.lift == 0);
			assert(slider_changes == (continuous ? drags[i].changes : 1) && slider_tracking_changes == slider_changes - 1);
		}
	}

	// 被滚动接管时恢复原来的数值。沿着滑块移动时不能接管。
	slider.tick_mark_count = 0;
	slider_set_value(&slider, 0.5);
	slider_changes = 0;
	send_mouse(&root, SDL_EVENT_MOUSE_BUTTON_DOWN, 90, 28);
	assert(close_to(slider.value, 0.1667) && slider.lift == 1 && slider.tracking && slider_changes == 1);
	view_cancel_touch();
	assert(slider.value == 0.5 && slider.lift == 0 && !slider.tracking && slider_changes == 2);
	assert(slider.base.responder->can_cancel_tracking(&slider.base, NULL, true) && !slider.base.responder->can_cancel_tracking(&slider.base, NULL, false));

	// 竖着时下面为最小值，方向相反。
	slider_set_vertical(&slider, true);
	slider.base.sizing_rule_vertical = SIZING_RULE_FIXED;
	slider.base.height = 100;
	view_layout(&root);
	assert(slider.base.width == 16 && slider.base.x == 50 && slider.base.y == 20);
	assert(!slider.base.responder->can_cancel_tracking(&slider.base, NULL, true) && slider.base.responder->can_cancel_tracking(&slider.base, NULL, false));
	send_mouse(&root, SDL_EVENT_MOUSE_BUTTON_DOWN, 58, 90); // 距离下端 30
	send_mouse(&root, SDL_EVENT_MOUSE_BUTTON_UP, 58, 90);
	assert(close_to(slider.value, 0.25));

	// 关闭后不响应。回调里可以释放滑块，包括刚按下的时候。
	slider.enabled = false;
	send_mouse(&root, SDL_EVENT_MOUSE_BUTTON_DOWN, 58, 40);
	send_mouse(&root, SDL_EVENT_MOUSE_BUTTON_UP, 58, 40);
	assert(close_to(slider.value, 0.25));
	view_remove_from_superview(&slider.base);
	Slider *temporary = slider_create();
	assert(temporary);
	temporary->on_change = destroy_slider;
	view_add_subview(&root, &temporary->base);
	view_release(&temporary->base);
	view_layout(&root);
	slider_changes = 0;
	send_mouse(&root, SDL_EVENT_MOUSE_BUTTON_DOWN, 90, 28);
	send_mouse(&root, SDL_EVENT_MOUSE_BUTTON_UP, 90, 28);
	assert(slider_changes == 1 && !root.first_child);
	view_destroy(&slider.base);
	view_destroy(&root);
	printf("PASS: %s\n", __func__);
}

static void test_slider_values(void) {
	View root;
	Slider slider;
	init_slider(&root, &slider);
	slider_set_value(&slider, 7);
	assert(slider.value == 1 && !slider_changes);
	slider_set_value(&slider, -1);
	assert(slider.value == 0);
	slider.tick_mark_count = 5;
	slider.allows_tick_mark_values_only = true;
	slider_set_value(&slider, 0.3);
	assert(slider.value == 0.25);
	slider.tick_mark_count = 1; // 只有一个时在正中
	slider_set_value(&slider, 0.9);
	assert(slider.value == 0.5);
	slider.max_value = 0;
	slider_set_value(&slider, 3);
	assert(slider.value == 0);

	slider.base.focus_rule = FOCUS_ALWAYS;
	view_become_first_responder(&slider.base);
	const SDL_Keycode keys[] = {SDLK_RIGHT, SDLK_RIGHT, SDLK_LEFT, SDLK_UP, SDLK_DOWN, SDLK_PAGEUP, SDLK_PAGEDOWN, SDLK_END, SDLK_HOME};
	const struct { double max; int ticks; double values[9]; } cases[] = {
		{1, 0, {0.55, 0.6, 0.55, 0.6, 0.55, 1, 0, 1, 0}}, {10, 0, {5.5, 6, 5.5, 6, 5.5, 10, 0, 10, 0}}, {1, 5, {0.75, 1, 0.75, 1, 0.75, 1, 0, 1, 0}}
	};
	for (size_t i = 0; i < SDL_arraysize(cases); i++) {
		slider.max_value = cases[i].max;
		slider.tick_mark_count = cases[i].ticks;
		slider_set_value(&slider, cases[i].max / 2);
		slider_changes = 0;
		for (size_t k = 0; k < SDL_arraysize(keys); k++) {
			send_key(&root, keys[k], 0, false);
			assert(close_to(slider.value, cases[i].values[k]));
		}
		assert(slider_changes == 9 && !slider_tracking_changes);
	}
	send_key(&root, SDLK_HOME, 0, false); // 已经到头
	assert(slider_changes == 9 && !send_key(&root, SDLK_RIGHT, SDL_KMOD_LALT, false));
	slider.enabled = false;
	assert(!send_key(&root, SDLK_RIGHT, 0, false) && slider.value == 0);
	view_destroy(&root);
	printf("PASS: %s\n", __func__);
}

static bool placed_at(const float *rect, float x, float y, float w, float h) {
	bool same = is_close(rect[0], x, 0.02f) && is_close(rect[1], y, 0.02f) && is_close(rect[2], w, 0.02f) && is_close(rect[3], h, 0.02f);
	if (!same) printf("位置为 %.2f %.2f %.2f %.2f，应为 %.2f %.2f %.2f %.2f\n", rect[0], rect[1], rect[2], rect[3], x, y, w, h);
	return same;
}

// 期望的位置由 NSSlider 的图层得到，相对于滑块的左上角。
static void test_slider_draw(void) {
	Renderer r = {0};
	View root;
	Slider slider;
	init_slider(&root, &slider);
	slider_set_value(&slider, 0.5);
	Uint64 now = SDL_NS_PER_SECOND, next;
	view_update(&root, now, &next);
	#define DRAW_SLIDER() (view_layout(&root), view_prepare_draw(&root, &r))
	bool ok = DRAW_SLIDER();
	assert(ok && r.view_count == 3 && r.shadow_count == 2 && placed_at(r.views[0].rect, 50, 25, 200, 6) && placed_at(r.views[1].rect, 50, 25, 100, 6) && placed_at(r.views[2].rect, 140, 20, 20, 16));
	assert(r.views[0].corner_radius[0] == 3 && r.views[2].corner_radius[0] == 8 && r.views[1].color[3] == 1);
	// 到头时填满，为 0 时没有填充。从中间开始时只填充两者之间。
	slider_set_value(&slider, 1);
	ok = DRAW_SLIDER();
	assert(ok && r.view_count == 3 && placed_at(r.views[1].rect, 50, 25, 200, 6) && placed_at(r.views[2].rect, 230, 20, 20, 16));
	slider_set_value(&slider, 0);
	ok = DRAW_SLIDER();
	assert(ok && r.view_count == 2 && placed_at(r.views[1].rect, 50, 20, 20, 16));
	slider.neutral_value = 0.5;
	slider_set_value(&slider, 0.25);
	ok = DRAW_SLIDER();
	assert(ok && r.view_count == 3 && placed_at(r.views[1].rect, 105, 25, 45, 6));
	// 自己的颜色，关闭后只有很淡的灰色。
	slider.neutral_value = 0;
	slider.track_fill_color = (SDL_Color){0, 255, 0, 255};
	ok = DRAW_SLIDER();
	assert(ok && r.views[1].color[1] > 0.97f && r.views[1].color[0] == 0);
	slider.enabled = false;
	ok = DRAW_SLIDER();
	assert(ok && is_close(r.views[1].color[3], 0.049f, 0.003f) && is_close(r.views[0].color[3], 0.098f, 0.001f));
	slider.enabled = true;

	// 有刻度时，小号的滑钮更窄。
	const struct { ControlSize size; float height, first, y; SDL_FRect knob; } ticks[] = {
		{CONTROL_SIZE_REGULAR, 16, 9, 14, {90, 0, 20, 16}}, {CONTROL_SIZE_SMALL, 18, 4, 14, {95, 0, 10, 18}},
		{CONTROL_SIZE_MINI, 16, 3, 12, {96, 0, 8, 16}}, {CONTROL_SIZE_LARGE, 20, 11, 16, {88, 0, 24, 20}}
	};
	slider_set_value(&slider, 0.5);
	slider.tick_mark_count = 5;
	for (size_t i = 0; i < SDL_arraysize(ticks); i++) {
		slider_set_control_size(&slider, ticks[i].size);
		ok = DRAW_SLIDER();
		const SDL_FRect *knob = &ticks[i].knob;
		assert(ok && slider.base.height == ticks[i].height && r.view_count == 8 && placed_at(r.views[2].rect, 50 + ticks[i].first, 20 + ticks[i].y, 2, 2));
		assert(placed_at(r.views[6].rect, 250 - ticks[i].first - 2, 20 + ticks[i].y, 2, 2) && placed_at(r.views[7].rect, 50 + knob->x, 20 + knob->y, knob->w, knob->h));
	}

	// 点轨道后 0.25 秒滑到新的位置，同时变成玻璃。
	slider.tick_mark_count = 0;
	slider_set_control_size(&slider, CONTROL_SIZE_REGULAR);
	ok = DRAW_SLIDER();
	send_mouse(&root, SDL_EVENT_MOUSE_BUTTON_DOWN, 90, 28);
	ok = ok && view_prepare_draw(&root, &r);
	view_update(&root, now += SDL_MS_TO_NS(16), &next);
	view_update(&root, now += SDL_MS_TO_NS(125), &next);
	ok = ok && view_prepare_draw(&root, &r);
	assert(ok && placed_at(r.views[1].rect, 50, 25, 70, 6) && r.list.glass_count == 1 && close_to(slider.value, 0.1667));
	view_update(&root, now += SDL_NS_PER_SECOND, &next);
	ok = view_prepare_draw(&root, &r);
	assert(ok && r.view_count == 2 && r.list.glass_count == 1 && placed_at(r.list.glasses[0].liquid.rects[0], 77.5f, 18, 25, 20) && next == VIEW_UPDATE_NEVER);
	send_mouse(&root, SDL_EVENT_MOUSE_BUTTON_UP, 90, 28);
	view_prepare_draw(&root, &r);
	view_update(&root, now += SDL_MS_TO_NS(16), &next);
	view_update(&root, now += SDL_NS_PER_SECOND * 2, &next);

	// 竖着，焦点框围绕滑钮。
	slider_set_vertical(&slider, true);
	slider.base.sizing_rule_vertical = SIZING_RULE_FIXED;
	slider.base.height = 150;
	slider.tick_mark_count = 5;
	slider_set_value(&slider, 0.25);
	slider.base.focus_rule = FOCUS_ALWAYS;
	view_become_first_responder(&slider.base);
	ok = DRAW_SLIDER();
	assert(ok && r.view_count == 9 && placed_at(r.views[0].rect, 55, 20, 6, 150) && placed_at(r.views[1].rect, 55, 127.5f, 6, 42.5f));
	assert(placed_at(r.views[2].rect, 64, 159, 2, 2) && placed_at(r.views[7].rect, 50, 117.5f, 16, 20) && placed_at(r.views[8].rect, 47, 114.5f, 22, 26));
	#undef DRAW_SLIDER
	renderer_deinit(&r);
	view_destroy(&root);
	printf("PASS: %s\n", __func__);
}

// 期望的数值由 NSProgressIndicator 的图层和动画得到。
static void test_progress_bar(void) {
	Renderer r = {0};
	View root;
	ProgressIndicator bar;
	init_box(&root, 300, 200);
	root.background.color.a = 0;
	root.padding = (EdgeInset){.top = 20, .left = 50, .right = 50};
	progress_indicator_init(&bar, PROGRESS_INDICATOR_STYLE_BAR);
	assert(bar.indeterminate && bar.max_value == 100 && bar.displayed_when_stopped);
	progress_indicator_set_indeterminate(&bar, false);
	progress_indicator_set_value(&bar, 40);
	view_add_subview(&root, &bar.base);
	view_layout(&root);
	assert(bar.base.width == 200 && bar.base.height == 20);
	Uint64 now = SDL_NS_PER_SECOND, next;
	view_update(&root, now, &next);
	bool ok = view_prepare_draw(&root, &r);
	assert(ok && r.view_count == 2 && placed_at(r.views[0].rect, 50, 26, 200, 8) && placed_at(r.views[1].rect, 49.2f, 26, 80, 8) && r.views[0].border_width == 0.5f);
	assert(r.list.commands[r.list.command_count - 1].mask && next == VIEW_UPDATE_NEVER); // 填充裁剪到圆角以内
	// 用 0.5 秒变到新的长度，超出时为最近的一端。
	progress_indicator_set_value(&bar, 170);
	assert(bar.value == 100);
	view_prepare_draw(&root, &r);
	view_update(&root, now += SDL_MS_TO_NS(16), &next);
	view_update(&root, now += SDL_MS_TO_NS(250), &next);
	ok = view_prepare_draw(&root, &r);
	assert(ok && placed_at(r.views[1].rect, 49.2f, 26, 140, 8));
	view_update(&root, now += SDL_MS_TO_NS(300), &next);
	progress_indicator_set_value(&bar, 0);
	view_prepare_draw(&root, &r);
	view_update(&root, now += SDL_MS_TO_NS(16), &next);
	view_update(&root, now += SDL_NS_PER_SECOND, &next);
	ok = view_prepare_draw(&root, &r);
	assert(ok && placed_at(r.views[1].rect, 49.2f, 26, 4.8f, 8)); // 露出一点

	// 不知道进度，还没有开始时停在起点，不需要更新。
	progress_indicator_set_indeterminate(&bar, true);
	view_layout(&root);
	ok = view_prepare_draw(&root, &r);
	assert(ok && placed_at(r.views[1].rect, 6, 26, 48, 8) && !view_update(&root, now, &next) && next == VIEW_UPDATE_NEVER);
	progress_indicator_start_animation(&bar);
	ok = view_prepare_draw(&root, &r);
	assert(ok && r.animating);
	const Uint64 start = now += SDL_NS_PER_SECOND;
	view_update(&root, now, &next);
	assert(next <= now);
	const struct { int time; SDL_FRect rect; } moments[] = { // 相对于轨道的左端
		{415, {76, 0.18f, 200, 7.64f}}, {900, {196, 0, 48, 8}}, {950 + 415, {-76, 0.18f, 200, 7.64f}}, {1900 + 415, {76, 0.18f, 200, 7.64f}}
	};
	for (size_t i = 0; i < SDL_arraysize(moments); i++) {
		now = start + SDL_MS_TO_NS(moments[i].time);
		bool changed = view_update(&root, now, &next);
		ok = view_prepare_draw(&root, &r);
		const SDL_FRect *rect = &moments[i].rect;
		assert(changed && ok && placed_at(r.views[1].rect, 50 + rect->x, 26 + rect->y, rect->w, rect->h) && r.views[1].gradient);
	}
	// 滚动到看不见的地方之后，再更新一次就停下。回来时接着动。
	bar.base.transform.translation.y = 1000;
	int updates = 0;
	for (int i = 0; i < 5; i++) {
		if (view_update(&root, now += SDL_MS_TO_NS(16), &next)) updates++;
		root.clip_to_bounds = true;
		view_prepare_draw(&root, &r);
	}
	assert(updates == 1 && next == VIEW_UPDATE_NEVER);
	bar.base.transform.translation.y = 0;
	ok = view_prepare_draw(&root, &r);
	assert(ok && r.animating && view_update(&root, now += SDL_MS_TO_NS(16), &next) && next != VIEW_UPDATE_NEVER);
	progress_indicator_stop_animation(&bar);
	bar.displayed_when_stopped = false;
	drain_display(&root);
	ok = view_prepare_draw(&root, &r);
	assert(ok && r.view_count == 0 && !view_update(&root, now, &next));
	renderer_deinit(&r);
	view_destroy(&root);
	printf("PASS: %s\n", __func__);
}

static float get_darkness(const SDL_Surface *surface, float x, float y) {
	return 1 - get_pixel(surface, (int)x, (int)y).r;
}

static void test_progress_circle(void) {
	const float diameters[2][CONTROL_SIZE_COUNT] = {
		{[CONTROL_SIZE_REGULAR] = 32, [CONTROL_SIZE_SMALL] = 16, [CONTROL_SIZE_MINI] = 16, [CONTROL_SIZE_LARGE] = 32, [CONTROL_SIZE_EXTRA_LARGE] = 32},
		{[CONTROL_SIZE_REGULAR] = 32, [CONTROL_SIZE_SMALL] = 16, [CONTROL_SIZE_MINI] = 10, [CONTROL_SIZE_LARGE] = 32, [CONTROL_SIZE_EXTRA_LARGE] = 32}
	};
	ProgressIndicator spinner;
	progress_indicator_init(&spinner, PROGRESS_INDICATOR_STYLE_SPINNING);
	for (int i = 0; i < 2; i++) {
		for (int size = 0; size < CONTROL_SIZE_COUNT; size++) {
			progress_indicator_set_indeterminate(&spinner, i);
			progress_indicator_set_control_size(&spinner, (ControlSize)size);
			view_layout(&spinner.base);
			assert(spinner.base.width == diameters[i][size] && spinner.base.height == diameters[i][size]);
		}
	}
	Renderer *r = create_offscreen();
	if (!r) {
		progress_indicator_deinit(&spinner);
		printf("SKIP: %s，没有可用的显卡\n", __func__);
		return;
	}
	View root;
	init_box(&root, 32, 32);
	root.background = background_color((SDL_Color){255, 255, 255, 255});
	root.appearance = APPEARANCE_LIGHT;
	progress_indicator_set_control_size(&spinner, CONTROL_SIZE_REGULAR);
	view_add_subview(&root, &spinner.base);
	view_layout(&root);
	// 八条的深浅，依次为正上方开始顺时针，与系统的图片相同。
	const float opacities[3][8] = {
		{0.549f, 0.059f, 0.129f, 0.200f, 0.271f, 0.341f, 0.412f, 0.478f}, {0.529f, 0.212f, 0.106f, 0.176f, 0.247f, 0.318f, 0.388f, 0.459f},
		{0.506f, 0.365f, 0.086f, 0.157f, 0.227f, 0.298f, 0.365f, 0.435f}
	};
	progress_indicator_start_animation(&spinner);
	Uint64 now = SDL_NS_PER_SECOND, next;
	bool ok = view_prepare_draw(&root, r);
	drain_display(&root);
	assert(ok && !view_update(&root, now, &next) && is_close((float)(next - now) / SDL_NS_PER_MS, 800.0f / 24, 0.1f)); // 等到下一步
	for (int step = 0; step < 3; step++) {
		if (step) assert(!view_update(&root, now + 1000, &next) && view_update(&root, now = next, &next) && view_prepare_draw(&root, r));
		SDL_Surface *surface = view_cache_display(&root, r, 2);
		assert(surface);
		for (int i = 0; i < 8; i++) {
			float angle = (float)i * SDL_PI_F / 4, x = 32 + 22 * SDL_sinf(angle), y = 32 - 22 * SDL_cosf(angle);
			assert(is_close(get_darkness(surface, x, y), opacities[step][i], 0.02f));
		}
		assert(get_darkness(surface, 32, 32) < 0.01f && get_darkness(surface, 32 + 22 * 0.38f, 32 - 22 * 0.92f) < 0.01f); // 正中和两条之间
		SDL_DestroySurface(surface);
	}

	// 圆环：从正上方开始顺时针。
	progress_indicator_set_indeterminate(&spinner, false);
	const SDL_Color accent = color_resolve(COLOR_ACCENT, false);
	const struct { double value; bool right, bottom, left; } rings[] = {{0, false, false, false}, {40, true, false, false}, {60, true, true, false}, {100, true, true, true}};
	for (size_t i = 0; i < SDL_arraysize(rings); i++) {
		spinner.value = rings[i].value; // 不带动画
		view_layout(&root);
		SDL_Surface *surface = view_cache_display(&root, r, 2);
		assert(surface);
		const struct { int x, y; bool filled; } points[] = {{59, 32, rings[i].right}, {32, 59, rings[i].bottom}, {5, 32, rings[i].left}};
		for (int k = 0; k < 3; k++) {
			bool filled = points[k].filled;
			assert(pixel_is(surface, points[k].x, points[k].y, filled ? accent.r : 242, filled ? accent.g : 242, filled ? accent.b : 242, 255));
		}
		assert(get_darkness(surface, 32, 32) < 0.01f);
		SDL_DestroySurface(surface);
	}
	view_destroy(&root);
	destroy_offscreen(r);
	printf("PASS: %s\n", __func__);
}

static void test_range_accessibility(void) {
	Slider slider;
	slider_init(&slider);
	slider.max_value = 10;
	slider_set_value(&slider, 4);
	AccessibilityElement element = {0};
	slider.base.view_class->get_accessibility(&slider.base, &element);
	assert(element.role == ACCESSIBILITY_ROLE_SLIDER && element.value == 4 && element.max_value == 10 && element.enabled);
	const struct { ProgressIndicatorStyle style; bool indeterminate; AccessibilityRole role; double value; } cases[] = {
		{PROGRESS_INDICATOR_STYLE_BAR, false, ACCESSIBILITY_ROLE_PROGRESS_INDICATOR, 30}, {PROGRESS_INDICATOR_STYLE_BAR, true, ACCESSIBILITY_ROLE_PROGRESS_INDICATOR, 0},
		{PROGRESS_INDICATOR_STYLE_SPINNING, false, ACCESSIBILITY_ROLE_PROGRESS_INDICATOR, 30}, {PROGRESS_INDICATOR_STYLE_SPINNING, true, ACCESSIBILITY_ROLE_BUSY_INDICATOR, 0}
	};
	for (size_t i = 0; i < SDL_arraysize(cases); i++) {
		ProgressIndicator indicator;
		progress_indicator_init(&indicator, cases[i].style);
		progress_indicator_set_indeterminate(&indicator, cases[i].indeterminate);
		progress_indicator_set_value(&indicator, 30);
		element = (AccessibilityElement){0};
		indicator.base.view_class->get_accessibility(&indicator.base, &element);
		assert(element.role == cases[i].role && element.value == cases[i].value && element.max_value == 100);
		view_destroy(progress_indicator_as_view(&indicator));
	}
	printf("PASS: %s\n", __func__);
}
