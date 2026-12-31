#pragma once
#include "test_effect.h"

// MARK: ---所有权---
static int released_views;
static void SDLCALL count_view_release(View *view) {
	(void)view;
	released_views++;
}

static void SDLCALL count_context_release(void *context) {
	++*(int *)context;
}

static void test_view_references(void) {
	const ViewClass counted = {.deinit = count_view_release};
	View root;
	view_init(&root);
	assert(!view_retain(&root)); // 栈上的视图不能外借所有权
	view_release(&root);
	View *child = view_create(), *leaf = view_create();
	child->view_class = leaf->view_class = &counted;
	released_views = 0;
	int first = 0, second = 0;
	view_set_context(child, &first, count_context_release);
	view_set_context(child, &second, count_context_release);
	assert(first == 1 && !second);
	view_add_subview(child, leaf);
	view_add_subview(&root, child);
	View *held = view_retain(child);
	view_release(child);
	view_release(leaf);
	assert(held == child && leaf->parent == child);
	view_destroy(&root);
	assert(!released_views && !held->parent && held->first_child == leaf);
	assert(!second && view_get_context(held) == &second);
	view_init(&root);
	view_add_subview(&root, held);
	view_add_subview(leaf, &root); // 拒绝祖先环
	assert(!view_get_superview(&root) && view_get_first_subview(&root) == held);
	View other;
	view_init(&other);
	view_add_subview(&other, held);
	assert(!view_get_first_subview(&root) && view_get_superview(held) == &other);
	view_remove_from_superview(held);
	assert(!view_get_superview(held) && !second && !released_views);
	view_destroy(&other);
	view_add_subview(&root, held);
	view_release(held); // 只留下新的父视图持有的引用
	view_destroy(&root);
	assert(released_views == 2 && first == 1 && second == 1);
	printf("PASS: %s\n", __func__);
}

static void test_view_properties(void) {
	View root, child;
	view_init(&root);
	view_init(&child);
	view_add_subview(&root, &child);
	view_layout(&root);
	view_set_padding(&child, (EdgeInset){.left = 5});
	assert(view_get_padding(&child).left == 5 && view_layout_if_needed(&root));
	view_set_spacing(&root, 4);
	view_set_axis(&root, AXIS_HORIZONTAL);
	assert(view_get_axis(&root) == AXIS_HORIZONTAL && view_get_spacing(&root) == 4 && view_layout_if_needed(&root));
	view_set_hidden(&child, true);
	assert(view_get_hidden(&child) && view_layout_if_needed(&root));
	view_take_needs_display(&root);
	view_set_opacity(&child, 0.5f);
	assert(view_get_opacity(&child) == 0.5f && view_take_needs_display(&root));
	view_set_corner_radii(&child, (CornerRadii){.top_left = 3});
	assert(view_get_corner_radii(&child).top_left == 3 && view_take_needs_display(&root));
	assert(!view_layout_if_needed(&root));
	view_destroy(&root);
	printf("PASS: %s\n", __func__);
}

// MARK: ---ViewClass---
static int class_calls;

static Size SDLCALL class_size(View *view, float width, float height) {
	(void)view, (void)width, (void)height;
	return (Size){40, 30};
}

static bool SDLCALL count_label_layout(View *view, LayoutStep step) {
	class_calls++;
	return view->view_class->superclass->layout_subviews(view, step); // 相当于 super
}

static void test_view_class(void) {
	// 同一种控件共用一份，替换其中一项之后其余的不变。
	Label first, second;
	label_init(&first, "一段需要换行的文字");
	label_init(&second, "");
	assert(first.base.view_class && first.base.view_class == second.base.view_class);
	const ViewClass *label_class = first.base.view_class;
	ViewClass counting = view_class_inherit(label_class);
	counting.layout_subviews = count_label_layout;
	assert(counting.superclass == label_class && counting.draw_content == label_class->draw_content);
	first.base.view_class = &counting;
	assert(view_is_kind_of(&first.base, &counting) && view_is_kind_of(&first.base, label_class) && !view_is_kind_of(&second.base, &counting));
	class_calls = 0;
	view_layout(&first.base);
	assert(class_calls == 4 && first.line_nums == 1);

	// 以 ScrollView 为基础的控件。
	TableView table;
	GridView grid;
	table_view_init(&table);
	grid_view_init(&grid);
	assert(view_is_kind_of(&table.base, &scroll_view_class) && view_is_kind_of(&grid.base, &scroll_view_class));
	assert(table.base.view_class != grid.base.view_class && table.base.view_class->update == scroll_view_class.update);
	assert(!view_is_kind_of(&first.base, &scroll_view_class));

	// 没有设置时为普通的视图，按子视图计算大小。
	View plain, child;
	view_init(&plain);
	view_init(&child);
	const ViewClass sized = {.fitting_size = class_size};
	child.view_class = &sized;
	view_add_subview(&plain, &child);
	view_layout(&plain);
	assert(!plain.view_class && !view_is_kind_of(&plain, &sized) && plain.width == 40 && plain.height == 30);
	view_destroy(&plain);
	view_destroy(&table.base);
	view_destroy(&grid.base);
	view_destroy(&first.base);
	view_destroy(&second.base);
	printf("PASS: %s\n", __func__);
}

// 高度固定时，文字仍然按最终的宽度换行。
static void test_fixed_height_wraps(void) {
	View root;
	view_init(&root);
	init_box(&root, 200, 300);
	Label label;
	label_init(&label, "这一段文字很长，需要按照最终的宽度换成好几行才能完整地显示出来");
	AttributedText *text = attributed_text_create(label_get_text(&label));
	AttributedLabel rich;
	attributed_label_init(&rich, text);
	View *views[] = {&label.base, &rich.base};
	for (int i = 0; i < 2; i++) {
		views[i]->sizing_rule_horizontal = SIZING_RULE_GROW;
		views[i]->sizing_rule_vertical = SIZING_RULE_FIXED;
		views[i]->height = 25;
		view_add_subview(&root, views[i]);
	}
	view_layout_if_needed(&root);
	int wide = label.line_nums;
	assert(wide > 1 && rich.line_nums == wide && label.base.height == 25 && rich.base.height == 25);
	root.width = 100;
	view_layout_if_needed(&root);
	assert(label.line_nums > wide && rich.line_nums == label.line_nums && !view_find_stale_layout(&root));
	view_destroy(&root);
	attributed_text_destroy(text);
	printf("PASS: %s\n", __func__);
}

// MARK: ---滚动---
static SDL_FRect revealed;

static SDL_FPoint SDLCALL reveal_rect(View *view, SDL_FRect rect) {
	revealed = rect;
	return view->bounds_origin = (SDL_FPoint){0, 50};
}

// 与 NSView 的 bounds.origin 相同，不需要 ScrollView 也能移动子视图。
static void test_bounds_origin(void) {
	Renderer r = {0};
	View root, box, child;
	view_init(&root);
	init_box(&root, 200, 200);
	init_box(&box, 100, 100);
	init_box(&child, 20, 20);
	child.background = background_color((SDL_Color){255, 0, 0, 255});
	view_add_subview(&root, &box);
	view_add_subview(&box, &child);
	view_layout(&root);
	box.bounds_origin = (SDL_FPoint){-30, -40};
	bool ok = view_prepare_draw(&root, &r);
	assert(ok && r.view_count == 3 && r.views[2].rect[0] == 30 && r.views[2].rect[1] == 40);
	assert(view_hit_test(&root, (SDL_FPoint){35, 45}) == &child && view_hit_test(&root, (SDL_FPoint){5, 5}) == &box);
	SDL_FPoint shown = view_convert_to_root(&child, (SDL_FPoint){1, 2}), back = view_convert_from_root(&child, shown);
	assert(shown.x == 31 && shown.y == 42 && back.x == 1 && back.y == 2);
	assert(child.x == 0 && child.y == 0 && !view_find_stale_layout(&root)); // 不影响布局

	// 由内到外依次滚动，外层得到的是里面滚动之后的位置。
	const ViewClass reveals = {.scroll_rect_to_visible = reveal_rect};
	box.view_class = root.view_class = &reveals;
	view_scroll_rect_to_visible(&child, (SDL_FRect){0, 60, 20, 20});
	assert(box.bounds_origin.y == 50 && root.bounds_origin.y == 50 && revealed.y == 10 && revealed.h == 20);
	renderer_deinit(&r);
	view_destroy(&root);
	printf("PASS: %s\n", __func__);
}

static struct { int count; View *views[16]; ScrollPhase phases[16]; bool handles, keeps, destroys; } wheel_log;

static bool SDLCALL log_wheel(View *view, const ScrollGesture *gesture) {
	int index = wheel_log.count++ % 16;
	wheel_log.views[index] = view;
	wheel_log.phases[index] = gesture->phase;
	if (wheel_log.destroys) view_destroy(view);
	return gesture->phase == SCROLL_PHASE_CANCELLED ? wheel_log.keeps : wheel_log.handles;
}

static bool send_scroll(View *root, ScrollPhase phase, float x, float dy) {
	static double time = 10;
	time += 0.01;
	return view_send_scroll(root, &(ScrollGesture){.phase = phase, .x = x, .y = 10, .dy = dy, .time = time});
}

// 与 scrollWheel: 相同，从指针下面的视图开始。触控板的手势一直发送给第一个响应的视图。
static void test_scroll_wheel(void) {
	static const ViewResponder logs = {.scroll_wheel = log_wheel};
	View root, boxes[2], *inner = view_create();
	view_init(&root);
	init_box(&root, 200, 100);
	root.axis = AXIS_HORIZONTAL;
	for (int i = 0; i < 2; i++) {
		init_box(&boxes[i], 100, 100);
		boxes[i].responder = &logs;
		view_add_subview(&root, &boxes[i]);
	}
	inner->sizing_rule_horizontal = inner->sizing_rule_vertical = SIZING_RULE_FIXED;
	inner->width = inner->height = 50;
	inner->responder = &logs;
	view_add_subview(&boxes[0], inner);
	view_release(inner);
	view_layout(&root);

	SDL_zero(wheel_log);
	assert(!send_scroll(&root, SCROLL_PHASE_WHEEL, 10, 5)); // 都不处理时依次询问
	assert(wheel_log.count == 2 && wheel_log.views[0] == inner && wheel_log.views[1] == &boxes[0]);
	assert(!send_scroll(&root, SCROLL_PHASE_WHEEL, 10, 0) && !send_scroll(&root, SCROLL_PHASE_MOMENTUM, 10, 5) && wheel_log.count == 2);

	SDL_zero(wheel_log);
	wheel_log.handles = true;
	assert(send_scroll(&root, SCROLL_PHASE_BEGAN, 10, 0) && send_scroll(&root, SCROLL_PHASE_CHANGED, 150, 5)); // 移动后才确定由谁响应
	assert(send_scroll(&root, SCROLL_PHASE_CHANGED, 10, 5) && send_scroll(&root, SCROLL_PHASE_ENDED, 10, 0) && send_scroll(&root, SCROLL_PHASE_MOMENTUM, 10, 5));
	assert(wheel_log.count == 5 && wheel_log.views[0] == inner);
	for (int i = 1; i < 5; i++) assert(wheel_log.views[i] == &boxes[1]);

	// 惯性途中在别处开始新的手势，先通知原来的视图。
	wheel_log.count = 0;
	assert(send_scroll(&root, SCROLL_PHASE_BEGAN, 10, 5) && wheel_log.count == 2);
	assert(wheel_log.views[0] == &boxes[1] && wheel_log.phases[0] == SCROLL_PHASE_CANCELLED && wheel_log.views[1] == inner && wheel_log.phases[1] == SCROLL_PHASE_BEGAN);
	wheel_log.count = 0;
	wheel_log.keeps = true; // 仍由原来的响应
	assert(send_scroll(&root, SCROLL_PHASE_BEGAN, 150, 5) && wheel_log.count == 2 && wheel_log.views[0] == inner && wheel_log.views[1] == inner);
	assert(send_scroll(&root, SCROLL_PHASE_MOMENTUM_ENDED, 150, 0) && !send_scroll(&root, SCROLL_PHASE_MOMENTUM, 150, 5));

	// 主动放弃、移除和在回调中销毁。
	assert(send_scroll(&root, SCROLL_PHASE_CHANGED, 10, 5));
	view_cancel_scroll(inner);
	assert(!send_scroll(&root, SCROLL_PHASE_MOMENTUM, 10, 5) && send_scroll(&root, SCROLL_PHASE_CHANGED, 150, 5));
	view_remove_from_superview(&boxes[1]);
	assert(!send_scroll(&root, SCROLL_PHASE_MOMENTUM, 150, 5));
	wheel_log.handles = false;
	wheel_log.destroys = true;
	wheel_log.count = 0;
	assert(send_scroll(&root, SCROLL_PHASE_CHANGED, 10, 5) && wheel_log.count == 1 && !boxes[0].first_child);
	assert(!send_scroll(&root, SCROLL_PHASE_MOMENTUM, 10, 5));
	view_destroy(&boxes[1]);
	view_destroy(&root);
	printf("PASS: %s\n", __func__);
}

// 一个列表还在惯性滚动时，在另一个上开始滚动：前一个停住，后一个跟随手指。
static void test_scroll_two_lists(void) {
	View root, items[2];
	ScrollView lists[2];
	view_init(&root);
	init_box(&root, 200, 100);
	root.axis = AXIS_HORIZONTAL;
	for (int i = 0; i < 2; i++) {
		scroll_view_init(&lists[i]);
		init_box(&items[i], 100, 1000);
		view_add_subview(&lists[i].base, &items[i]);
		view_add_subview(&root, &lists[i].base);
	}
	view_layout(&root);
	assert(lists[0].base.width == 100 && lists[0].y.content == 1000);
	send_scroll(&root, SCROLL_PHASE_CHANGED, 10, 30);
	send_scroll(&root, SCROLL_PHASE_ENDED, 10, 0);
	send_scroll(&root, SCROLL_PHASE_MOMENTUM, 10, 20);
	assert(lists[0].y.position == 50 && lists[0].tracking && !lists[1].tracking);
	send_scroll(&root, SCROLL_PHASE_BEGAN, 150, 0);
	assert(!lists[0].tracking && lists[1].bar_alpha == 1);
	double rest = lists[0].y.position;
	send_scroll(&root, SCROLL_PHASE_CHANGED, 150, 40);
	assert(lists[1].tracking && lists[1].y.position == 40 && lists[0].y.position == rest);
	view_destroy(&root);
	printf("PASS: %s\n", __func__);
}
