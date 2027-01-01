#pragma once
#include "../Sources/OrielUI.h"

static void run_scroll(View *root, double seconds) {
	static Uint64 now = 1000 * SDL_NS_PER_SECOND;
	for (double t = 0; t < seconds; t += 1 / 60.0) {
		Uint64 next = VIEW_UPDATE_NEVER;
		view_update(root, now += SDL_NS_PER_SECOND / 60, &next);
	}
}

static void tap_key(View *root, SDL_Keycode key, SDL_Keymod mod) {
	send_key_event(root, key, mod, true, false);
	send_key_event(root, key, mod, false, false);
	run_scroll(root, 2);
}

// 距离、速度和弹簧由 UIKit 的 _UIScrollViewScrollingAnimator 得到。
static void test_scroll_keys(void) {
	View root;
	init_box(&root, 300, 200);
	ScrollView *scroll = scroll_view_create(), *inner = scroll_view_create();
	View *content = view_create();
	content->sizing_rule_horizontal = content->sizing_rule_vertical = SIZING_RULE_FIXED;
	content->width = 900;
	content->height = 2000;
	scroll_view_set_axes(scroll, true, true);
	view_add_subview(&root, &scroll->base);
	view_add_subview(&scroll->base, content);
	view_release(content);
	scroll->base.focus_rule = FOCUS_ALWAYS;
	view_layout(&root);
	tap_key(&root, SDLK_DOWN, 0);
	assert(scroll_view_get_offset(scroll).y == 0); // 还没有焦点
	view_become_first_responder(&scroll->base);
	const float width = scroll->x.viewport, height = scroll->y.viewport, bottom = 2000 - height;
	tap_key(&root, SDLK_DOWN, 0);
	tap_key(&root, SDLK_DOWN, 0);
	tap_key(&root, SDLK_RIGHT, 0);
	assert(is_close(scroll_view_get_offset(scroll).y, 80, 0.01f) && is_close(scroll_view_get_offset(scroll).x, 40, 0.01f));
	tap_key(&root, SDLK_UP, 0);
	tap_key(&root, SDLK_PAGEDOWN, 0);
	assert(is_close(scroll_view_get_offset(scroll).y, 40 + height * 0.8f, 0.01f));
	tap_key(&root, SDLK_UP, SDL_KMOD_LALT);
	tap_key(&root, SDLK_LEFT, 0);
	tap_key(&root, SDLK_LEFT, 0);
	assert(is_close(scroll_view_get_offset(scroll).y, 40, 0.01f) && scroll_view_get_offset(scroll).x == 0);
	tap_key(&root, SDLK_END, 0);
	assert(is_close(scroll_view_get_offset(scroll).y, bottom, 0.01f));
	tap_key(&root, SDLK_UP, SDL_KMOD_LGUI);
	assert(scroll_view_get_offset(scroll).y == 0);
	tap_key(&root, SDLK_DOWN, SDL_KMOD_LSHIFT); // 不是滚动的键
	tap_key(&root, SDLK_RIGHT, SDL_KMOD_LALT);
	assert(scroll_view_get_offset(scroll).y == 0 && scroll_view_get_offset(scroll).x == 0);

	// 按住时加快到每秒 25 次，松开后继续一小段，中途可以用滚轮打断。
	send_key_event(&root, SDLK_DOWN, 0, true, false);
	run_scroll(&root, 1);
	send_key_event(&root, SDLK_DOWN, 0, true, true);
	assert(scroll->keyboard.velocity >= 980 && scroll->keyboard.velocity <= 1020);
	const float held = scroll_view_get_offset(scroll).y;
	assert(held > 450 && held < 550);
	send_key_event(&root, SDLK_DOWN, 0, false, false);
	run_scroll(&root, 0.1);
	assert(scroll->keyboard.active && scroll_view_get_offset(scroll).y > held);
	scroll_view_scroll_to(scroll, 0, 100);
	run_scroll(&root, 0.5);
	assert(!scroll->keyboard.active && scroll_view_get_offset(scroll).y == 100);
	// 到头之后继续按住时稍微超出，松开后弹回。
	scroll_view_scroll_to(scroll, 0, bottom);
	send_key_event(&root, SDLK_DOWN, 0, true, false);
	run_scroll(&root, 1);
	assert(scroll->y.stretch > 5 && scroll->y.stretch < 120);
	// 焦点移走之后不会再收到松开。
	view_resign_first_responder(&scroll->base);
	run_scroll(&root, 2);
	assert(!scroll->keyboard.active && scroll->y.stretch == 0 && is_close(scroll_view_get_offset(scroll).y, bottom, 0.01f));
	view_become_first_responder(&scroll->base);
	scroll->allows_keyboard_scrolling = false;
	tap_key(&root, SDLK_UP, 0);
	assert(is_close(scroll_view_get_offset(scroll).y, bottom, 0.01f));
	scroll->allows_keyboard_scrolling = true;

	// 里面的 ScrollView 到头之后，由外层滚动。
	View *tall = view_create();
	tall->sizing_rule_horizontal = tall->sizing_rule_vertical = SIZING_RULE_FIXED;
	tall->width = 100;
	tall->height = 300;
	inner->base.sizing_rule_horizontal = inner->base.sizing_rule_vertical = SIZING_RULE_FIXED;
	inner->base.width = 150;
	inner->base.height = 100;
	inner->base.focus_rule = FOCUS_ALWAYS;
	view_add_subview(&inner->base, tall);
	view_release(tall);
	view_add_subview(content, &inner->base);
	view_layout(&root);
	scroll_view_scroll_to(scroll, 0, 0);
	view_become_first_responder(&inner->base);
	tap_key(&root, SDLK_END, 0);
	assert(is_close(scroll_view_get_offset(inner).y, 300 - inner->y.viewport, 0.01f) && scroll_view_get_offset(scroll).y == 0);
	tap_key(&root, SDLK_DOWN, 0);
	assert(is_close(scroll_view_get_offset(scroll).y, 40, 0.01f));
	(void)width;
	view_release(&inner->base);
	view_release(&scroll->base);
	view_destroy(&root);
	printf("PASS: %s\n", __func__);
}
