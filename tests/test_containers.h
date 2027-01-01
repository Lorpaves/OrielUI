#pragma once
#include "Controls/Box.h"
#include "Controls/Disclosure.h"
#include "Controls/SplitView.h"
#include "Controls/TabView.h"
#include "test_ownership.h"
#include "test_slider.h"
#include "test_toggles.h"
#include "test_touch_screen.h"

static View *add_fixed(View *parent, float width, float height) {
	View *view = view_create();
	view->sizing_rule_horizontal = view->sizing_rule_vertical = SIZING_RULE_FIXED;
	view->width = width;
	view->height = height;
	view_add_subview(parent, view);
	view_release(view);
	return view;
}

static void drag_mouse(View *root, float x, float y) {
	send_mouse(root, SDL_EVENT_MOUSE_MOTION, x, y);
	view_layout(root);
}

// MARK: ---分组框---
static void test_box(void) {
	View root;
	init_box(&root, 300, 300);
	Box *box = box_create("通知");
	view_add_subview(&root, &box->base);
	view_release(&box->base);
	const View *item = add_fixed(box_get_content_view(box), 40, 20);
	view_layout(&root);
	const float title = box->title.base.height;
	assert(title > 0 && !box->title.base.hidden && box->title.base.x + box->title.base.padding.left == 7);
	// 边框从标题底部往上 2 开始，内容再往里 5。
	assert(item->x == 5 && is_close(item->y, title - 2 + 5, 0.01f) && is_close(box->base.height, title - 2 + 5 + 20 + 5, 0.01f));
	assert(box_set_title(box, NULL));
	view_layout(&root);
	assert(box->title.base.hidden && item->x == 5 && item->y == 5 && box->base.width == 50 && box->base.height == 30);
	box_set_content_margins(box, 12, 8);
	view_layout(&root);
	assert(item->x == 12 && item->y == 8 && box->base.width == 64 && box->base.height == 36);

	int old_content = 1;
	SDL_zero(owned);
	view_set_associated_object(box->content, &old_content, &old_content, destroy_owned);
	View *content = view_create();
	box_set_content_view(box, content);
	view_release(content);
	assert(old_content == -1 && box_get_content_view(box) == content && content->parent == &box->base);
	view_destroy(&root);

	// 分隔线的方向由外层决定。
	for (int horizontal = 0; horizontal < 2; horizontal++) {
		init_box(&root, 200, 100);
		root.axis = horizontal ? AXIS_HORIZONTAL : AXIS_VERTICAL;
		add_fixed(&root, 20, 20);
		Box *line = box_create_separator();
		view_add_subview(&root, &line->base);
		view_release(&line->base);
		view_layout(&root);
		assert(line->base.width == (horizontal ? 1 : 200) && line->base.height == (horizontal ? 100 : 1) && (horizontal ? line->base.x : line->base.y) == 20);
		assert(!box_get_content_view(line) && !box_get_title(line) && !box_set_title(line, "a"));
		view_destroy(&root);
	}
	printf("PASS: %s\n", __func__);
}

// MARK: ---折叠---
static int disclosure_changes;

static void SDLCALL note_disclosure(Disclosure *disclosure) {
	(void)disclosure;
	disclosure_changes++;
}

static void SDLCALL destroy_disclosure(Disclosure *disclosure) {
	disclosure_changes++;
	view_destroy(&disclosure->base);
}

static void test_disclosure(void) {
	View root;
	init_box(&root, 300, 200);
	disclosure_changes = 0;
	Disclosure *disclosure = disclosure_create("更多选项");
	disclosure->on_change = note_disclosure;
	view_add_subview(&root, &disclosure->base);
	view_release(&disclosure->base);
	const View *item = add_fixed(disclosure_get_content_view(disclosure), 40, 20), *below = add_fixed(&root, 10, 10);
	view_layout(&root);
	assert(!disclosure->expanded && !disclosure->content->parent && disclosure->base.height == 24 && below->y == 24 && disclosure->label.base.x == 12);

	// 鼠标只有点箭头才有反应，移到外面松开时不切换。
	click_toggle(&root, 30, 12);
	assert(!disclosure->expanded && disclosure_changes == 0);
	send_mouse(&root, SDL_EVENT_MOUSE_BUTTON_DOWN, 4, 12);
	assert(disclosure->pressed && !disclosure->expanded);
	send_mouse(&root, SDL_EVENT_MOUSE_MOTION, 60, 12);
	assert(!disclosure->pressed);
	send_mouse(&root, SDL_EVENT_MOUSE_BUTTON_UP, 60, 12);
	assert(!disclosure->expanded && disclosure_changes == 0);
	click_toggle(&root, 4, 12);
	view_layout(&root);
	assert(disclosure->expanded && disclosure_changes == 1 && disclosure->content->parent == &disclosure->base);
	assert(item->x == 12 && item->y == 24 && disclosure->base.height == 44 && below->y == 44);

	// 手指点标题也可以。
	finger_down(&root, 30, 12);
	send_finger(&root, SDL_EVENT_FINGER_UP, 1, 30, 12);
	view_layout(&root);
	assert(!disclosure->expanded && disclosure_changes == 2 && !disclosure->content->parent && below->y == 24);

	disclosure->base.focus_rule = FOCUS_ALWAYS; // 不受系统设置影响
	view_become_first_responder(&disclosure->base);
	send_key(&root, SDLK_SPACE, 0, false);
	send_key(&root, SDLK_SPACE, 0, true); // 按住不放
	assert(disclosure->expanded && disclosure_changes == 3);
	disclosure_set_expanded(disclosure, false);
	assert(!disclosure->expanded && disclosure_changes == 3);
	disclosure_set_enabled(disclosure, false);
	click_toggle(&root, 4, 12);
	assert(!disclosure->expanded && disclosure_changes == 3 && !disclosure->base.responder->can_become_first_responder(&disclosure->base));
	disclosure_set_enabled(disclosure, true);

	// 收起时内容也一起释放，回调里可以释放自己。
	int content = 1;
	SDL_zero(owned);
	view_set_associated_object(disclosure->content, &content, &content, destroy_owned);
	disclosure->on_change = destroy_disclosure;
	disclosure_set_expanded(disclosure, true);
	click_toggle(&root, 4, 12);
	assert(disclosure_changes == 4 && content == -1 && owned.destroyed == 1 && root.first_child == below);
	view_destroy(&root);
	printf("PASS: %s\n", __func__);
}

// MARK: ---分栏---
static struct { int resizes, collapses; } split_calls;

static void SDLCALL note_split_resize(SplitView *split) {
	(void)split;
	split_calls.resizes++;
}

static void SDLCALL note_split_collapse(SplitView *split, SplitItem *item) {
	assert(split_view_find_item(split, item->view) == item);
	split_calls.collapses++;
}

// 左边 100，最小 80，可以收起；右边最小 90。
static SplitView *add_split_view(View *root) {
	SplitView *split = split_view_create();
	View *left = view_create(), *right = view_create();
	SplitItem *sidebar = split_view_add_sidebar(split, left);
	assert(sidebar->minimum_thickness == 144 && sidebar->can_collapse && sidebar->holding_priority > 250);
	sidebar->thickness = 100;
	sidebar->minimum_thickness = 80;
	split_view_add_item(split, right)->minimum_thickness = 90;
	view_release(left);
	view_release(right);
	split->on_resize = note_split_resize;
	split->on_collapse = note_split_collapse;
	view_add_subview(root, &split->base);
	view_release(&split->base);
	view_layout(root);
	SDL_zero(split_calls);
	return split;
}

static bool panes_are(const SplitView *split, float left, float right) {
	const View *a = split->base.first_child, *b = a->next_sibling;
	return is_close(a->width, left, 0.02f) && is_close(b->width, right, 0.02f) && is_close(b->x + b->width, split->base.x + split->base.width, 0.02f);
}

static void test_split_view_sizes(void) {
	View root;
	init_box(&root, 300, 100);
	SplitView *split = add_split_view(&root);
	const struct { float width, left, right; } sizes[] = {{300, 100, 199}, {400, 100, 299}, {180, 89, 90}, {300, 89, 210}}; // 右边先改变，到最小之后才是左边
	for (size_t i = 0; i < SDL_arraysize(sizes); i++) {
		root.width = sizes[i].width;
		view_set_needs_layout(&root);
		view_layout(&root);
		assert(panes_are(split, sizes[i].left, sizes[i].right) && split->base.first_child->height == 100);
	}
	split_item_set_thickness(split_view_get_item(split, 0), 120);
	view_layout(&root);
	assert(panes_are(split, 120, 179));
	split_item_set_maximum_thickness(split_view_get_item(split, 0), 110);
	view_layout(&root);
	assert(panes_are(split, 110, 189) && !split_view_get_item(split, 2) && !split_view_find_item(split, &root));
	// 移除一栏之后，其他的填满。
	view_remove_from_superview(split->base.first_child);
	view_layout(&root);
	assert(split->base.first_child->x == 0 && split->base.first_child->width == 300);
	view_destroy(&root);

	// 没有指定大小时平分，相同优先级的按比例改变。
	init_box(&root, 100, 168);
	split = split_view_create();
	view_set_axis(&split->base, AXIS_VERTICAL);
	split_view_set_divider_style(split, SPLIT_DIVIDER_THICK);
	for (int i = 0; i < 3; i++) {
		View *pane = view_create();
		view_add_subview(&split->base, pane); // 直接添加的也是一栏
		view_release(pane);
	}
	view_add_subview(&root, &split->base);
	view_release(&split->base);
	view_layout(&root);
	for (int i = 0; i < 3; i++) assert(split_view_get_item(split, i)->view->height == 50 && split_view_get_item(split, i)->view->y == (float)i * 59);
	split_item_set_thickness(split_view_get_item(split, 0), 90);
	view_layout(&root);
	root.height = 318;
	view_set_needs_layout(&root);
	view_layout(&root);
	const float expected[] = {180, 60, 60};
	for (int i = 0; i < 3; i++) assert(is_close(split_view_get_item(split, i)->view->height, expected[i], 0.02f));
	view_destroy(&root);
	printf("PASS: %s\n", __func__);
}

static void test_split_view_drag(void) {
	View root;
	init_box(&root, 300, 100);
	SplitView *split = add_split_view(&root);
	const SplitItem *sidebar = split_view_get_item(split, 0);
	const View *left = split->base.first_child, *right = left->next_sibling;
	const ViewResponder *responder = split->base.responder;
	// 细线在 100 到 101，两边各多 2。
	const struct { float x; bool hit; } places[] = {{97.5f, false}, {98, true}, {100.5f, true}, {102.5f, true}, {103, false}};
	for (size_t i = 0; i < SDL_arraysize(places); i++) assert((view_hit_test(&root, (SDL_FPoint){places[i].x, 50}) == &split->base) == places[i].hit);
	assert(responder->can_cancel_tracking(&split->base, NULL, true) && !responder->can_cancel_tracking(&split->base, NULL, false));
	assert(responder->cursor_for_location(&split->base, (SDL_FPoint){100, 50}) == SDL_SYSTEM_CURSOR_EW_RESIZE);

	// 到最小宽度后停住，小于一半时收起，拖出来时先展开为最小宽度。
	const struct { float x, width; bool collapsed; int resizes, collapses; } path[] = {
		{130.5f, 130, false, 1, 0}, {60.5f, 80, false, 2, 0}, {40.5f, 80, false, 2, 0}, {39.5f, 100, true, 3, 1}, {5, 100, true, 3, 1}, {40.5f, 80, false, 4, 2}, {120.5f, 120, false, 5, 2}, {290, 209, false, 6, 2}
	};
	send_mouse(&root, SDL_EVENT_MOUSE_BUTTON_DOWN, 100.5f, 50);
	for (size_t i = 0; i < SDL_arraysize(path); i++) {
		drag_mouse(&root, path[i].x, 50);
		assert(sidebar->collapsed == path[i].collapsed && sidebar->thickness == path[i].width && split_calls.resizes == path[i].resizes && split_calls.collapses == path[i].collapses);
		assert(right->x == (path[i].collapsed ? 0 : path[i].width + 1) && right->x + right->width == 300);
	}
	send_mouse(&root, SDL_EVENT_MOUSE_BUTTON_UP, 290, 50);
	assert(responder->cursor_for_location(&split->base, (SDL_FPoint){209.5f, 50}) == SDL_SYSTEM_CURSOR_W_RESIZE); // 右边已经最小

	// 收起后从左边拖出来。
	split_view_set_collapsed(split, split_view_get_item(split, 0), true, false);
	view_layout(&root);
	assert(left->hidden && right->x == 0 && right->width == 300 && split_calls.collapses == 2); // 不调用回调
	assert(responder->cursor_for_location(&split->base, (SDL_FPoint){2, 50}) == SDL_SYSTEM_CURSOR_E_RESIZE && view_hit_test(&root, (SDL_FPoint){6, 50}) == right);
	send_mouse(&root, SDL_EVENT_MOUSE_BUTTON_DOWN, 2, 50);
	drag_mouse(&root, 30, 50);
	assert(sidebar->collapsed && split_calls.collapses == 2);
	drag_mouse(&root, 102, 50);
	assert(!sidebar->collapsed && !left->hidden && left->x == 0 && left->width == 100 && right->x == 101 && split_calls.collapses == 3);
	// 拖动途中移除一栏。
	view_remove_from_superview(split->base.first_child);
	drag_mouse(&root, 150, 50);
	send_mouse(&root, SDL_EVENT_MOUSE_BUTTON_UP, 150, 50);
	assert(right->x == 0 && right->width == 300 && !split->drag.before);
	view_destroy(&root);
	printf("PASS: %s\n", __func__);
}

static void test_split_view_collapse(void) {
	View root;
	Uint64 now = SDL_NS_PER_SECOND * 1000, next = VIEW_UPDATE_NEVER;
	init_box(&root, 300, 100);
	SplitView *split = add_split_view(&root);
	SplitItem *sidebar = split_view_get_item(split, 0);
	const View *left = split->base.first_child, *right = left->next_sibling;
	view_update(&root, now, &next);
	split_view_set_collapsed(split, sidebar, true, true);
	view_layout(&root);
	assert(sidebar->collapsed && !left->hidden && sidebar->thickness == 100 && left->x == -101 && left->width == 100 && right->x == 0); // 宽度不变，移到外面
	view_update(&root, now += SDL_MS_TO_NS(16), &next);
	view_update(&root, now += SDL_MS_TO_NS(100), &next);
	assert(!left->hidden);
	next = VIEW_UPDATE_NEVER;
	view_update(&root, now += SDL_MS_TO_NS(400), &next);
	view_layout(&root);
	assert(left->hidden && right->width == 300);
	split_view_set_collapsed(split, sidebar, false, true);
	view_layout(&root);
	assert(!left->hidden && left->x == 0 && left->width == 100 && right->x == 101 && split_calls.collapses == 0);
	// 移出去的途中又展开，之后不会隐藏。
	split_view_set_collapsed(split, sidebar, true, true);
	view_update(&root, now += SDL_MS_TO_NS(16), &next);
	split_view_set_collapsed(split, sidebar, false, true);
	view_update(&root, now += SDL_NS_PER_SECOND, &next);
	view_layout(&root);
	assert(!left->hidden && panes_are(split, 100, 199));
	view_destroy(&root);
	printf("PASS: %s\n", __func__);
}

// MARK: ---标签页---
static struct { int selects, index, asks; bool refuses; } tab_calls;

static void SDLCALL note_tab(TabView *tabs, int index) {
	assert(tabs->selected_index == index);
	tab_calls.selects++;
	tab_calls.index = index;
}

static bool SDLCALL ask_tab(TabView *tabs, int index) {
	assert(tabs->selected_index != index);
	tab_calls.asks++;
	return !tab_calls.refuses;
}

static TabView *add_tab_view(View *root, View *pages[3]) {
	static const char *const labels[] = {"General", "Appearance", "Advanced"};
	TabView *tabs = tab_view_create();
	assert(tabs->selected_index == -1 && tabs->pill.hidden);
	for (int i = 0; i < 3; i++) {
		pages[i] = view_create();
		assert(tab_view_add_tab(tabs, labels[i], pages[i]) == i);
		view_release(pages[i]);
	}
	tabs->on_select = note_tab;
	tabs->should_select = ask_tab;
	view_add_subview(root, &tabs->base);
	view_release(&tabs->base);
	view_layout(root);
	SDL_zero(tab_calls);
	return tabs;
}

static SDL_FPoint get_tab_center(const TabView *tabs, int index) {
	const View *view = tabs->pill.next_sibling;
	while (index-- > 0) view = view->next_sibling;
	return (SDL_FPoint){view->x + view->width / 2, view->y + view->height / 2};
}

static bool tab_is(const TabView *tabs, View *const pages[], int index) {
	const View *pill = &tabs->pill;
	const SDL_FPoint center = get_tab_center(tabs, index);
	for (int i = 0; i < tabs->tab_count; i++) {
		if ((pages[i]->parent == &tabs->page) != (i == index)) return false;
	}
	return tabs->selected_index == index && is_close(pill->x + pill->width / 2, center.x, 0.01f) && is_close(pill->y + pill->height / 2, center.y, 0.01f);
}

static void test_tab_view(void) {
	View root, *pages[3];
	init_box(&root, 400, 300);
	TabView *tabs = add_tab_view(&root, pages);
	assert(tab_is(tabs, pages, 0) && tabs->tab_count == 3 && tab_calls.selects == 0 && tab_view_get_tab_view(tabs, 2) == pages[2] && !tab_view_get_label(tabs, 3));

	// 松开才切换，可以滑到另一个上，滑到外面时不变。
	SDL_FPoint at = get_tab_center(tabs, 1), last = get_tab_center(tabs, 2);
	send_mouse(&root, SDL_EVENT_MOUSE_BUTTON_DOWN, at.x, at.y);
	assert(tabs->selected_index == 0);
	send_mouse(&root, SDL_EVENT_MOUSE_BUTTON_UP, at.x, at.y);
	view_layout(&root);
	assert(tab_is(tabs, pages, 1) && tab_calls.selects == 1 && tab_calls.asks == 1);
	send_mouse(&root, SDL_EVENT_MOUSE_BUTTON_DOWN, at.x, at.y);
	drag_mouse(&root, last.x, last.y);
	assert(tabs->selected_index == 1);
	send_mouse(&root, SDL_EVENT_MOUSE_BUTTON_UP, last.x, last.y);
	view_layout(&root);
	assert(tab_is(tabs, pages, 2) && tab_calls.index == 2 && tab_calls.selects == 2);
	send_mouse(&root, SDL_EVENT_MOUSE_BUTTON_DOWN, at.x, at.y);
	drag_mouse(&root, at.x, at.y + 100);
	send_mouse(&root, SDL_EVENT_MOUSE_BUTTON_UP, at.x, at.y + 100);
	assert(tabs->selected_index == 2 && tab_calls.selects == 2);

	// 方向键到头后停住，不同意时不切换。
	tabs->bar.focus_rule = FOCUS_ALWAYS; // 不受系统设置影响
	view_become_first_responder(&tabs->bar);
	send_key(&root, SDLK_RIGHT, 0, false);
	assert(tabs->selected_index == 2 && tab_calls.selects == 2);
	send_key(&root, SDLK_LEFT, 0, false);
	view_layout(&root);
	assert(tab_is(tabs, pages, 1) && tab_calls.selects == 3);
	tab_calls.refuses = true;
	send_key(&root, SDLK_LEFT, 0, false);
	assert(tabs->selected_index == 1 && tab_calls.selects == 3);
	tab_view_select_index(tabs, 0); // 由程序切换时不询问，也不通知
	tab_view_select_index(tabs, 7);
	view_layout(&root);
	assert(tab_is(tabs, pages, 0) && tab_calls.selects == 3 && tab_calls.asks == 4);

	// 文字复制一份，移除时释放内容，选中旁边的一页。
	char label[] = "Renamed";
	assert(tab_view_set_label(tabs, 1, label));
	label[0] = 'x';
	assert(SDL_strcmp(tab_view_get_label(tabs, 1), "Renamed") == 0);
	int first = 1;
	SDL_zero(owned);
	view_set_associated_object(pages[0], &first, &first, destroy_owned);
	tab_view_remove_tab(tabs, 0);
	view_layout(&root);
	assert(first == -1 && tab_is(tabs, pages + 1, 0) && tabs->tab_count == 2);
	tab_view_select_index(tabs, 1);
	tab_view_remove_tab(tabs, 0);
	view_layout(&root);
	assert(tab_is(tabs, pages + 2, 0) && tabs->tab_count == 1);
	tab_view_remove_tab(tabs, 0);
	assert(tabs->tab_count == 0 && tabs->selected_index == -1 && tabs->pill.hidden && !tabs->page.first_child);
	view_destroy(&root);
	printf("PASS: %s\n", __func__);
}

// 数值为 NSTabView 的 contentRect 和图层。
static void test_tab_view_layout(void) {
	const struct { ControlSize size; float bar, top, bottom; } cases[] = {
		{CONTROL_SIZE_REGULAR, 24, 28.5f, 27.5f}, {CONTROL_SIZE_SMALL, 20, 22.5f, 22.5f}, {CONTROL_SIZE_MINI, 16, 17.5f, 17.5f}, {CONTROL_SIZE_LARGE, 28, 30.5f, 29.5f}, {CONTROL_SIZE_EXTRA_LARGE, 24, 28.5f, 27.5f}
	};
	View root, *pages[3];
	init_box(&root, 400, 300);
	TabView *tabs = add_tab_view(&root, pages);
	const View *bar = &tabs->bar, *page = &tabs->page;
	for (size_t i = 0; i < SDL_arraysize(cases); i++) {
		tab_view_set_control_size(tabs, cases[i].size);
		tab_view_set_position(tabs, TAB_POSITION_TOP);
		view_layout(&root);
		assert(bar->y == 0 && bar->height == cases[i].bar && is_close(bar->x + bar->width / 2, 200, 0.51f) && tabs->pill.height == cases[i].bar - 4);
		assert(page->x == 3 && page->width == 394 && page->y == cases[i].top && page->y + page->height == 297);
		tab_view_set_position(tabs, TAB_POSITION_BOTTOM);
		view_layout(&root);
		assert(bar->y + bar->height == 300 && page->y == 3 && is_close(300 - page->y - page->height, cases[i].bottom, 0.01f));
	}
	tab_view_set_position(tabs, TAB_POSITION_NONE);
	view_layout(&root);
	assert(bar->hidden && page->x == 3 && page->y == 3 && page->width == 394 && page->height == 294);
	tab_view_set_bordered(tabs, false);
	view_layout(&root);
	assert(page->x == 0 && page->y == 0 && page->width == 400 && page->height == 300 && tab_view_get_tab_view(tabs, 0)->parent == page);
	view_destroy(&root);
	printf("PASS: %s\n", __func__);
}

// 收起的途中，分隔线跟着右边一起移动。
static void test_split_view_draw(void) {
	Renderer r = {0};
	View root;
	Uint64 now = SDL_NS_PER_SECOND * 2000, next = VIEW_UPDATE_NEVER;
	init_box(&root, 300, 100);
	root.background.color.a = 0;
	SplitView *split = add_split_view(&root);
	bool ok = view_prepare_draw(&root, &r);
	assert(ok && r.view_count == 1 && placed_at(r.views[0].rect, 100, 0, 1, 100));
	split_view_set_collapsed(split, split_view_get_item(split, 0), true, true);
	view_layout(&root);
	ok = view_prepare_draw(&root, &r); // 从这一帧开始
	assert(ok && placed_at(r.views[0].rect, 100, 0, 1, 100));
	view_update(&root, now, &next);
	view_update(&root, now += SDL_MS_TO_NS(125), &next);
	ok = view_prepare_draw(&root, &r);
	assert(ok && r.view_count == 1 && r.views[0].rect[0] > 5 && r.views[0].rect[0] < 95 && r.views[0].rect[2] == 1);
	view_update(&root, now += SDL_NS_PER_SECOND, &next);
	view_update(&root, now += SDL_NS_PER_SECOND, &next);
	view_layout(&root);
	ok = view_prepare_draw(&root, &r);
	assert(ok && r.view_count == 0 && split->base.first_child->hidden); // 收起后没有分隔线
	renderer_deinit(&r);
	view_destroy(&root);
	printf("PASS: %s\n", __func__);
}

// 白色背景上依次叠加各层颜色的结果。
static void test_container_pixels(void) {
	Renderer *r = create_offscreen();
	if (!r) {
		printf("SKIP: %s，没有可用的显卡\n", __func__);
		return;
	}
	View root, *pages[3];
	init_box(&root, 400, 300);
	root.appearance = APPEARANCE_LIGHT;
	TabView *tabs = add_tab_view(&root, pages);
	const View *bar = &tabs->bar, *last = bar->last_child;
	SDL_Surface *image = view_cache_display(&root, r, 2);
	assert(image && pixel_is(image, 40, 200, 247, 247, 247, 255) && pixel_is(image, 40, 10, 255, 255, 255, 255));
	// 标签的底色下面没有边框的底色，上下两半相同；圆角外面有。
	const int gap = (int)((last->x - 2.5f) * 2), corner = (int)SDL_ceilf(bar->x * 2);
	assert(pixel_is(image, gap, 8, 235, 235, 235, 255) && pixel_is(image, gap, 36, 235, 235, 235, 255));
	assert(pixel_is(image, corner, 47, 247, 247, 247, 255) && pixel_is(image, corner, 0, 255, 255, 255, 255));
	SDL_DestroySurface(image);
	view_destroy(&root);

	init_box(&root, 300, 100);
	root.appearance = APPEARANCE_LIGHT;
	SplitView *split = add_split_view(&root);
	image = view_cache_display(&root, r, 2);
	assert(image && pixel_is(image, 199, 100, 255, 255, 255, 255) && pixel_is(image, 200, 100, 230, 230, 230, 255) && pixel_is(image, 201, 10, 230, 230, 230, 255) && pixel_is(image, 202, 100, 255, 255, 255, 255));
	SDL_DestroySurface(image);
	split_view_set_divider_style(split, SPLIT_DIVIDER_THICK);
	view_layout(&root);
	image = view_cache_display(&root, r, 2);
	assert(image && pixel_is(image, 209, 100, 230, 230, 230, 255) && pixel_is(image, 209, 20, 255, 255, 255, 255)); // 只有中间的圆点
	SDL_DestroySurface(image);
	view_destroy(&root);
	destroy_offscreen(r);
	printf("PASS: %s\n", __func__);
}

static bool draws_at(const Renderer *r, SDL_FRect expected) {
	for (int i = 0; i < (int)r->view_count; i++) {
		const float *rect = r->views[i].rect;
		if (SDL_RectsEqualEpsilon(&(SDL_FRect){rect[0], rect[1], rect[2], rect[3]}, &expected, 0.01f)) return true;
	}
	return false;
}

// 折叠的焦点框围绕箭头，标签页的围绕选中的一个，都比它大 3。
static void test_container_focus(void) {
	Renderer *r = create_offscreen();
	if (!r) {
		printf("SKIP: %s，没有可用的显卡\n", __func__);
		return;
	}
	View root, *pages[3];
	init_box(&root, 400, 300);
	root.padding = (EdgeInset){.top = 20, .left = 20};
	Disclosure *disclosure = disclosure_create("More");
	disclosure->base.focus_rule = FOCUS_ALWAYS;
	view_add_subview(&root, &disclosure->base);
	view_release(&disclosure->base);
	TabView *tabs = add_tab_view(&root, pages);
	tabs->bar.focus_rule = FOCUS_ALWAYS;
	const View *pill = &tabs->pill;
	view_become_first_responder(&disclosure->base);
	bool ok = view_prepare_draw(&root, r);
	assert(ok && draws_at(r, (SDL_FRect){20 + 4.25f - 9.5f, 20 + 12 - 9.5f, 19, 19}));
	view_become_first_responder(&tabs->bar);
	ok = view_prepare_draw(&root, r);
	assert(ok && draws_at(r, (SDL_FRect){pill->x - 3, pill->y - 3, pill->width + 6, pill->height + 6}));
	view_destroy(&root);
	destroy_offscreen(r);
	printf("PASS: %s\n", __func__);
}

static void test_container_accessibility(void) {
	View root, *pages[3];
	init_box(&root, 400, 300);
	const TabView *tabs = add_tab_view(&root, pages);
	AccessibilityElement element = {0};
	tabs->bar.view_class->get_accessibility(&tabs->bar, &element);
	assert(element.role == ACCESSIBILITY_ROLE_TAB_GROUP && element.value == 0 && SDL_strcmp(element.label, "General") == 0);
	view_destroy(&root);
	Disclosure *disclosure = disclosure_create("More");
	disclosure_set_expanded(disclosure, true);
	element = (AccessibilityElement){0};
	disclosure->base.view_class->get_accessibility(&disclosure->base, &element);
	assert(element.role == ACCESSIBILITY_ROLE_DISCLOSURE_TRIANGLE && element.value == 1 && element.enabled && SDL_strcmp(element.label, "More") == 0);
	view_release(&disclosure->base);
	printf("PASS: %s\n", __func__);
}
