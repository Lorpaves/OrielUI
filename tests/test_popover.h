#pragma once
#include "Controls/Popover.h"
#include "Controls/TextField.h"
#include "test_containers.h"
#include "test_fields.h"
#include "test_windows.h"

static struct { int closes, asks; bool refuses, reopens; } popover_calls;

static bool SDLCALL ask_popover(Popover *popover) {
	assert(popover->shown);
	popover_calls.asks++;
	return !popover_calls.refuses;
}

static void SDLCALL note_popover(Popover *popover) {
	assert(!popover->shown);
	popover_calls.closes++;
	if (popover_calls.reopens) popover_release(popover); // 里面可以释放自己
}

// 占满窗口的一层，包括整个弹出框。
static View *get_popover_base(const View *content) {
	return content->parent->parent->parent;
}

// 内容为 100 × 60。
static Popover *make_popover(View **content) {
	Popover *popover = popover_create();
	View *view = view_create();
	view->sizing_rule_horizontal = view->sizing_rule_vertical = SIZING_RULE_FIXED;
	view->width = 100;
	view->height = 60;
	popover_set_content_view(popover, view);
	view_release(view);
	popover->behavior = POPOVER_BEHAVIOR_TRANSIENT;
	popover->animates = false;
	popover->should_close = ask_popover;
	popover->did_close = note_popover;
	SDL_zero(popover_calls);
	if (content) *content = view;
	return popover;
}

static View *add_anchor(View *root, float x, float y) {
	View *anchor = add_fixed(root, 40, 20);
	root->padding = (EdgeInset){.top = y, .left = x};
	view_layout(root);
	return anchor;
}

static bool at_rect(const View *view, float x, float y, float width, float height) {
	const SDL_FRect a = {view->x, view->y, view->width, view->height}, b = {x, y, width, height};
	return SDL_RectsEqualEpsilon(&a, &b, 0.01f);
}

// 没有窗口时画在最外层的视图里面。内容到锚点的距离为 13，与 NSPopover 相同。
static void test_popover_position(void) {
	const struct { float x, y; PopoverEdge edge, result; float left, top; } cases[] = {
		{180, 140, POPOVER_EDGE_BOTTOM, POPOVER_EDGE_BOTTOM, 150, 173}, {180, 140, POPOVER_EDGE_TOP, POPOVER_EDGE_TOP, 150, 67},
		{180, 140, POPOVER_EDGE_LEFT, POPOVER_EDGE_LEFT, 67, 120}, {180, 140, POPOVER_EDGE_RIGHT, POPOVER_EDGE_RIGHT, 233, 120},
		{180, 250, POPOVER_EDGE_BOTTOM, POPOVER_EDGE_TOP, 150, 177}, {180, 10, POPOVER_EDGE_TOP, POPOVER_EDGE_BOTTOM, 150, 43}, // 放不下时换到对面
		{10, 140, POPOVER_EDGE_LEFT, POPOVER_EDGE_RIGHT, 63, 120}, {355, 140, POPOVER_EDGE_BOTTOM, POPOVER_EDGE_BOTTOM, 300, 173} // 靠近边缘时移进来
	};
	for (size_t i = 0; i < SDL_arraysize(cases); i++) {
		View root, *content;
		init_box(&root, 400, 300);
		View *anchor = add_anchor(&root, cases[i].x, cases[i].y);
		Popover *popover = make_popover(&content);
		assert(popover_show(popover, anchor, NULL, cases[i].edge) && popover_is_shown(popover));
		view_layout(&root);
		assert(at_rect(content, cases[i].left, cases[i].top, 100, 60));
		const PopoverEdge edge = content->y >= anchor->y + 33 ? POPOVER_EDGE_BOTTOM : content->y + 60 <= anchor->y - 13 ? POPOVER_EDGE_TOP : content->x < anchor->x ? POPOVER_EDGE_LEFT : POPOVER_EDGE_RIGHT;
		assert(edge == cases[i].result);
		popover_close(popover);
		assert(!popover_is_shown(popover) && !content->parent && popover_calls.closes == 1 && popover_calls.asks == 0 && root.last_child == anchor);
		popover_release(popover);
		view_destroy(&root);
	}
	printf("PASS: %s\n", __func__);
}

static void test_popover_closing(void) {
	View root, *content;
	init_box(&root, 400, 300);
	View *anchor = add_anchor(&root, 180, 100);
	Popover *popover = make_popover(&content);
	#define SHOW() (assert(popover_show(popover, anchor, NULL, POPOVER_EDGE_BOTTOM)), view_layout(&root))
	SHOW();
	click_toggle(&root, content->x + 50, content->y + 30);
	click_toggle(&root, anchor->x + 5, anchor->y + 5); // 由锚点的动作决定
	assert(popover->shown && popover_calls.asks == 0);
	popover_calls.refuses = true;
	click_toggle(&root, 10, 10);
	assert(popover->shown && popover_calls.asks == 1);
	popover_calls.refuses = false;
	click_toggle(&root, 10, 10);
	assert(!popover->shown && popover_calls.asks == 2 && popover_calls.closes == 1);
	SHOW();
	send_key(&root, SDLK_ESCAPE, 0, false);
	assert(!popover->shown && popover_calls.closes == 2);
	popover->behavior = POPOVER_BEHAVIOR_APPLICATION_DEFINED;
	SHOW();
	click_toggle(&root, 10, 10);
	send_key(&root, SDLK_ESCAPE, 0, false);
	assert(popover->shown);
	popover_toggle(popover, anchor, NULL, POPOVER_EDGE_BOTTOM);
	assert(!popover->shown && popover_calls.closes == 3);

	// 锚点移动、内容改变大小时跟着变，锚点隐藏或销毁时关闭。
	Uint64 now = SDL_NS_PER_SECOND * 10, next = 0;
	SHOW();
	root.padding.left = 100;
	view_layout(&root);
	view_update(&root, now, &next);
	view_layout(&root);
	assert(content->x == 70 && popover->shown);
	view_set_size(content, 120, 80);
	view_layout(&root);
	view_update(&root, now, &next);
	view_layout(&root);
	assert(at_rect(content, 60, 133, 120, 80));
	view_set_hidden(anchor, true);
	view_update(&root, now, &next);
	assert(!popover->shown && popover_calls.closes == 4);
	view_set_hidden(anchor, false);
	view_layout(&root);
	SHOW();
	view_destroy(anchor);
	assert(!popover->shown && popover_calls.closes == 5 && !root.first_child);

	// 显示之后可以立即释放，关闭时销毁内容。
	int value = 1;
	SDL_zero(owned);
	view_set_associated_object(content, &value, &value, destroy_owned);
	anchor = add_anchor(&root, 100, 100);
	SHOW();
	popover_release(popover);
	assert(value == 1);
	view_destroy(&root); // 连同窗口一起销毁
	assert(value == -1 && popover_calls.closes == 6);
	#undef SHOW
	printf("PASS: %s\n", __func__);
}

// 打开到一半时，点旁边还空着的地方也能关闭，不用等到动画结束。
static void test_popover_interruption(void) {
	View root, *content;
	Uint64 now = SDL_NS_PER_SECOND * 10, next = 0;
	init_box(&root, 400, 300);
	View *anchor = add_anchor(&root, 180, 100);
	Popover *popover = make_popover(&content);
	popover->animates = true;
	popover_show(popover, anchor, NULL, POPOVER_EDGE_BOTTOM);
	view_layout(&root);
	view_update(&root, now, &next);
	view_update(&root, now += SDL_MS_TO_NS(60), &next);
	const float x = content->x + 5, y = content->y + 50;
	click_toggle(&root, x, y);
	assert(!popover->shown && popover_calls.closes == 1 && popover->leaving);
	// 正在缩回去时不挡住下面，也可以立即释放。
	assert(view_hit_test(&root, (SDL_FPoint){content->x + 50, content->y + 2}) == &root);
	popover_show(popover, anchor, NULL, POPOVER_EDGE_BOTTOM);
	view_layout(&root);
	for (int i = 0; i < 60; i++) view_update(&root, now += SDL_MS_TO_NS(16), &next);
	click_toggle(&root, x, y);
	assert(popover->shown); // 完全打开之后，同一个地方在里面
	popover_close(popover);
	popover_release(popover);
	for (int i = 0; i < 60; i++) view_update(&root, now += SDL_MS_TO_NS(16), &next);
	assert(root.last_child == anchor);
	view_destroy(&root);
	printf("PASS: %s\n", __func__);
}

// 里面的输入框开始接收键盘，关闭后回到原来的视图。
// 系统要求减少动画时只淡入淡出，不缩放，用 0.25 秒。途中也可以关闭。
static void test_popover_reduced_motion(void) {
	SDL_SetHint("ORIELUI_REDUCE_MOTION", "1");
	assert(animation_prefers_reduced_motion());
	View root, *content;
	init_box(&root, 400, 300);
	View *anchor = add_anchor(&root, 180, 140);
	Popover *popover = make_popover(&content);
	popover->animates = true;
	popover_show(popover, anchor, NULL, POPOVER_EDGE_BOTTOM);
	view_layout(&root);
	View *base = get_popover_base(content), *frame = content->parent->parent;
	Uint64 next, now = SDL_GetTicksNS();
	view_update(&root, now, &next);
	view_update(&root, now + SDL_MS_TO_NS(125), &next);
	assert(is_close(base->opacity, 0.5f, 0.01f) && frame->transform.scale_x == 1);
	popover_close(popover);
	now += SDL_MS_TO_NS(130);
	view_update(&root, now, &next);
	view_update(&root, now + SDL_MS_TO_NS(125), &next);
	assert(base->opacity < 0.3f && base->opacity > 0 && frame->transform.scale_x == 1);
	view_update(&root, now + SDL_MS_TO_NS(260), &next);
	assert(root.last_child == anchor);
	popover_release(popover);
	view_destroy(&root);
	SDL_SetHint("ORIELUI_REDUCE_MOTION", "0");
	assert(!animation_prefers_reduced_motion());
	SDL_ResetHint("ORIELUI_REDUCE_MOTION");
	printf("PASS: %s\n", __func__);
}

static void test_popover_focus(void) {
	View root;
	Uint64 now = SDL_NS_PER_SECOND * 10, next = 0;
	init_box(&root, 400, 300);
	View *anchor = add_anchor(&root, 180, 100);
	anchor->focus_rule = FOCUS_ALWAYS;
	view_become_first_responder(anchor);
	Popover *popover = popover_create();
	TextField *field = text_field_create("a");
	field->base.sizing_rule_horizontal = SIZING_RULE_FIXED;
	field->base.width = 120;
	popover_set_content_view(popover, &field->base);
	view_release(&field->base);
	popover_show(popover, anchor, NULL, POPOVER_EDGE_BOTTOM);
	view_layout(&root);
	const View *base = get_popover_base(&field->base), *frame = base->first_child;
	assert(base->opacity == 0 && frame->transform.scale_x == 0.001f && field->base.is_first_responder && !anchor->is_first_responder);
	// 与系统一样从箭头的尖端放大，和透明度使用同一条曲线，中间比原来大一些。以下为从系统读取的时间（秒）和比例。
	static const float scales[][2] = {{0, 0}, {0.1f, 0.6645f}, {0.16f, 0.9247f}, {0.25f, 1.0133f}, {0.27f, 1.0151f}, {0.4f, 1.0035f}};
	assert(is_close(frame->x + frame->width * frame->anchor_point.x, anchor->x + anchor->width / 2, 0.01f) && frame->anchor_point.y == 0);
	float largest = 0;
	for (size_t i = 0; i < SDL_arraysize(scales); i++) {
		view_update(&root, now + (Uint64)(scales[i][0] * SDL_NS_PER_SECOND), &next);
		assert(is_close(frame->transform.scale_x, scales[i][1], 0.006f) && is_close(base->opacity, SDL_min(frame->transform.scale_x, 1), 0.002f));
		largest = SDL_max(largest, frame->transform.scale_x);
	}
	assert(largest > 1.01f);
	for (int i = 0; i < 60; i++) view_update(&root, now += SDL_MS_TO_NS(16), &next);
	assert(base->opacity == 1 && frame->transform.scale_x == 1);
	popover_close(popover);
	assert(!popover->shown && root.last_child != anchor && anchor->is_first_responder); // 正在缩回去
	view_update(&root, now, &next);
	view_update(&root, now + SDL_MS_TO_NS(100), &next);
	float scale = frame->transform.scale_x;
	assert(scale > 0.2f && scale < 0.6f);
	// 随时可以打断：再次显示时从现在的大小放大，不会跳动，也不会留下两个。
	popover_show(popover, anchor, NULL, POPOVER_EDGE_BOTTOM);
	view_layout(&root);
	base = get_popover_base(&field->base);
	frame = base->first_child;
	assert(popover->shown && !popover->leaving && frame->transform.scale_x == scale && root.last_child == base && base->prev_sibling == anchor);
	now += SDL_MS_TO_NS(100);
	view_update(&root, now, &next);
	view_update(&root, now + SDL_MS_TO_NS(4), &next);
	assert(frame->transform.scale_x > scale && frame->transform.scale_x < scale + 0.02f);
	view_update(&root, now += SDL_MS_TO_NS(80), &next);
	scale = frame->transform.scale_x;
	assert(scale > 0.4f && scale < 0.9f);
	popover_close(popover); // 立即开始缩小，不会再长大
	for (int i = 0; i < 5; i++) {
		view_update(&root, now += SDL_MS_TO_NS(8), &next);
		assert(!popover->shown && popover->leaving && (i ? frame->transform.scale_x < scale : frame->transform.scale_x == scale));
		scale = frame->transform.scale_x;
	}
	for (int i = 0; i < 60; i++) view_update(&root, now += SDL_MS_TO_NS(16), &next);
	assert(root.last_child == anchor && !field->base.parent);
	popover_release(popover);
	view_destroy(&root);
	printf("PASS: %s\n", __func__);
}

// macOS 上为单独的小窗口，键盘发送给它，关闭后回到原来的窗口。
static void test_popover_window(void) {
	SDL_SetHint(SDL_HINT_MAC_BACKGROUND_APP, "1");
	bool ready = SDL_InitSubSystem(SDL_INIT_VIDEO);
	Window *window = ready ? window_create("popover", 240, 80, WINDOW_STYLE_BORDERLESS) : NULL;
	if (!window) {
		printf("SKIP: %s，没有可用的窗口或显卡\n", __func__);
		if (ready) SDL_QuitSubSystem(SDL_INIT_VIDEO);
		return;
	}
	SDL_SetWindowPosition(window->handle, -4000, 200); // 主窗口需要显示，放在屏幕外面，不激活
	window_order_front(window);
	View *content;
	View *anchor = add_anchor(window->content_view, 100, 40);
	Popover *popover = make_popover(&content);
	assert(!view_accepts_first_mouse(window->content_view, (SDL_FPoint){5, 70}));
	assert(popover_show(popover, anchor, NULL, POPOVER_EDGE_BOTTOM));
	const Window *popup = window_find(view_get_window(content));
	if (popup == window) {
		printf("SKIP: %s，不支持小窗口\n", __func__);
		popover_close(popover);
	} else {
		assert(popup->parent == window && content->width == 100 && content->height == 60 && view_get_window(content) == popup->handle);
		assert(!(SDL_GetWindowFlags(popup->handle) & SDL_WINDOW_NOT_FOCUSABLE) && SDL_GetKeyboardFocus() == popup->handle);
		assert(application_get_key_window() == popup);
		assert(view_accepts_first_mouse(window->content_view, (SDL_FPoint){5, 70})); // 键盘在弹出框中时，第一次点空白处就能关闭
		const SDL_WindowID id = SDL_GetWindowID(popup->handle);
		application_send_event(&(SDL_Event){.key = {.type = SDL_EVENT_KEY_DOWN, .windowID = id, .key = SDLK_ESCAPE, .down = true}});
		assert(!popover->shown && popover_calls.closes == 1 && SDL_GetKeyboardFocus() != SDL_GetWindowFromID(id));
		window_release_closed();
		assert(!SDL_GetWindowFromID(id));
		popover_show(popover, anchor, NULL, POPOVER_EDGE_BOTTOM);
	}
	window_close(window); // 打开时关闭窗口
	window_release_closed();
	window_take_closed();
	assert(!popover->shown && !window_get_first());
	popover_release(popover);
	SDL_QuitSubSystem(SDL_INIT_VIDEO);
	SDL_ResetHint(SDL_HINT_MAC_BACKGROUND_APP);
	printf("PASS: %s\n", __func__);
}
