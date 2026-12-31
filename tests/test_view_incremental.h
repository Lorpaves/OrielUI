#pragma once
#include "Controls/Label.h"
#include "Graphics/Renderer.h"
#include "Controls/ScrollView.h"
#include "View/View.h"
#include <assert.h>
#include <stdio.h>

// MARK: ---布局---
static int measure_count;

static Size SDLCALL count_measure(View *view, float width, float height) {
	(void)view, (void)height;
	measure_count++;
	return (Size){width == FLT_MAX ? 40 : SDL_min(width, 40), 20};
}

static void test_incremental_layout(void) {
	View root, rows[3], cells[3][2];
	view_init(&root);
	root.sizing_rule_horizontal = root.sizing_rule_vertical = SIZING_RULE_FIXED;
	root.width = 300;
	root.height = 200;
	for (int i = 0; i < 3; i++) {
		view_init(&rows[i]);
		rows[i].axis = AXIS_HORIZONTAL;
		rows[i].spacing = 10;
		view_add_subview(&root, &rows[i]);
		for (int j = 0; j < 2; j++) {
			view_init(&cells[i][j]);
			override_class(&cells[i][j])->fitting_size = count_measure;
			view_add_subview(&rows[i], &cells[i][j]);
		}
	}
	bool changed = view_layout_if_needed(&root);
	assert(changed && rows[2].y == 40 && cells[2][1].x == 50 && measure_count == 12);
	changed = view_layout_if_needed(&root);
	assert(!changed && measure_count == 12);

	// 只重新测量标记过的一行，下面的行只移动位置。
	measure_count = 0;
	rows[0].padding.top = 15;
	view_set_needs_layout(&rows[0]);
	changed = view_layout_if_needed(&root);
	assert(changed && rows[1].y == 35 && cells[2][1].y == 55 && !measure_count);
	view_set_needs_layout(&cells[1][0]);
	view_layout_if_needed(&root);
	assert(measure_count == 2); // 宽度和高度各一次

	// 增删子视图和修改最外层的大小，不需要标记。
	view_remove_from_superview(&rows[0]);
	changed = view_layout_if_needed(&root);
	assert(changed && rows[1].y == 0 && cells[1][0].y == 0);
	root.alignment_x = 0.5f;
	view_set_needs_layout(&root);
	view_layout_if_needed(&root);
	assert(rows[1].x == 105);
	root.width = 400;
	changed = view_layout_if_needed(&root);
	assert(changed && rows[1].x == 155 && cells[1][1].x == 205);

	// 漏掉标记时可以查出来。
	assert(!view_find_stale_layout(&root));
	cells[2][0].min_width = 80;
	assert(!view_layout_if_needed(&root) && view_find_stale_layout(&root) == &cells[2][0]);
	assert(!view_find_stale_layout(&root)); // 已经重新布局
	view_destroy(&root);
	view_destroy(&rows[0]);
	printf("PASS: %s\n", __func__);
}

typedef struct RandomTree {
	Uint64 seed;
	View *views[60];
	int count;
} RandomTree;

static int pick(RandomTree *tree, int count) {
	return (int)SDL_rand_r(&tree->seed, count);
}

static void randomize_layout(RandomTree *tree, View *view) {
	const SizingRule rules[] = {SIZING_RULE_FIT, SIZING_RULE_FIT, SIZING_RULE_FIXED, SIZING_RULE_GROW};
	view->sizing_rule_horizontal = rules[pick(tree, 4)];
	view->sizing_rule_vertical = rules[pick(tree, 4)];
	if (view->sizing_rule_horizontal == SIZING_RULE_FIXED) view->width = (float)pick(tree, 200);
	if (view->sizing_rule_vertical == SIZING_RULE_FIXED) view->height = (float)pick(tree, 120);
	view->axis = pick(tree, 2) ? AXIS_HORIZONTAL : AXIS_VERTICAL;
	view->spacing = (float)pick(tree, 9);
	view->padding = (EdgeInset){(float)pick(tree, 9), (float)pick(tree, 9), (float)pick(tree, 9), (float)pick(tree, 9)};
	view->alignment_x = (float)pick(tree, 3) / 2;
	view->alignment_y = (float)pick(tree, 3) / 2;
	view->min_width = pick(tree, 4) ? 0 : (float)pick(tree, 60);
	view->min_height = pick(tree, 4) ? 0 : (float)pick(tree, 40);
	view->max_width = pick(tree, 5) ? 0 : 60 + (float)pick(tree, 100);
	view->max_height = pick(tree, 5) ? 0 : 40 + (float)pick(tree, 100);
	view->hidden = !pick(tree, 8);
}

static char *const random_texts[] = {"短", "Hello world", "中文和 English 混排，需要换行的一段文字", "A longer line of text that wraps", ""};

// 树中只有 Label 和普通的 View。
static bool is_label(const View *view) {
	return view->view_class != NULL;
}

static View *add_random_view(RandomTree *tree) {
	View *parent = tree->views[pick(tree, tree->count)];
	if (is_label(parent) || tree->count == SDL_arraysize(tree->views)) return NULL;
	View *view = pick(tree, 3) ? view_create() : &label_create(random_texts[pick(tree, SDL_arraysize(random_texts))])->base;
	if (!is_label(view)) randomize_layout(tree, view);
	View *target = parent->first_child;
	if (target && pick(tree, 2)) view_insert_subview_left(parent, view, target);
	else if (target && pick(tree, 2)) view_insert_subview_right(parent, view, target);
	else view_add_subview(parent, view);
	view_release(view);
	return tree->views[tree->count++] = view;
}

// 每次随机修改之后，只布局改变的部分，结果都与重新布局整棵树相同。
static void test_incremental_layout_random(void) {
	for (Uint64 seed = 1; seed <= 150; seed++) {
		RandomTree tree = {.seed = seed, .count = 1};
		View root;
		view_init(&root);
		root.sizing_rule_horizontal = root.sizing_rule_vertical = SIZING_RULE_FIXED;
		root.width = 400;
		root.height = 300;
		tree.views[0] = &root;
		for (int i = 0; i < 30; i++) add_random_view(&tree);
		view_layout(&root);
		for (int step = 0; step < 40; step++) {
			for (int changes = 1 + pick(&tree, 2); changes > 0; changes--) {
				View *view = tree.views[pick(&tree, tree.count)];
				int kind = pick(&tree, 10);
				if (kind == 0) {
					add_random_view(&tree);
				} else if (kind == 1) {
					root.width = 200 + (float)pick(&tree, 400);
				} else if (kind == 2 && view->parent && !view->first_child) {
					// 移到另一个视图中。
					View *parent = tree.views[pick(&tree, tree.count)];
					if (!is_label(parent) && parent != view) view_add_subview(parent, view);
				} else if (is_label(view)) {
					Label *label = TO_VIEW(view, Label);
					if (kind < 6) label_set_font(label, 12 + (float)pick(&tree, 3) * 4, FONT_WEIGHT_REGULAR);
					else label_set_text(label, random_texts[pick(&tree, SDL_arraysize(random_texts))]);
					if (kind >= 6) view_set_needs_layout(view);
				} else if (view != &root) {
					randomize_layout(&tree, view);
					view_set_needs_layout(view);
				}
			}
			// 固定的高度被 max_height 压缩后，要再布局一次才稳定，重新布局整棵树时也是这样。
			for (int i = 0; i < 5 && view_layout_if_needed(&root); i++) {}
			assert(!view_find_stale_layout(&root));
		}
		view_destroy(&root);
	}
	printf("PASS: %s\n", __func__);
}

// MARK: ---绘制---
static void init_colored(View *view, float width, float height) {
	view_init(view);
	view->sizing_rule_horizontal = view->sizing_rule_vertical = SIZING_RULE_FIXED;
	view->width = width;
	view->height = height;
	view->background = background_color((SDL_Color){255, 0, 0, 255});
}

// 屏幕以外的视图不绘制，露出一部分的要保留。
static void test_draw_culling(void) {
	View root, box, item, child;
	init_colored(&root, 400, 400);
	init_colored(&box, 100, 100);
	init_colored(&item, 20, 20);
	init_colored(&child, 10, 10);
	view_add_subview(&root, &box);
	view_add_subview(&box, &item);
	view_add_subview(&item, &child);
	view_layout(&root);
	box.clip_to_bounds = true;
	Renderer r = {0};
	const struct { float x; float shadow, scale, child_x; Uint32 views, shadows, groups; } cases[] = {
		{0, 0, 1, 0, 4, 0, 0},
		{99, 0, 1, 99, 4, 0, 0},
		{120, 0, 1, 120, 2, 0, 0},   // 完全在外面
		{110, 20, 1, 110, 2, 1, 0},  // 只露出阴影
		{110, 5, 1, 110, 2, 0, 0},
		{110, 0, 3, 110, 4, 0, 1},   // 放大后露出来
		{200, 0, 1, 50, 3, 0, 0}     // 自己在外面，子视图在里面
	};
	for (size_t i = 0; i < SDL_arraysize(cases); i++) {
		item.x = cases[i].x;
		child.x = cases[i].child_x;
		item.shadow = (Shadow){.color = {0, 0, 0, 255}, .radius = cases[i].shadow, .opacity = cases[i].shadow > 0};
		item.transform.scale_x = item.transform.scale_y = cases[i].scale;
		bool ok = view_prepare_draw(&root, &r);
		assert(ok && r.view_count == cases[i].views && r.shadow_count == cases[i].shadows && r.list.group_count == cases[i].groups);
	}
	view_destroy(&root);

	// 滚动后显示新露出的行。没有背景的行只包含子视图。
	ScrollView scroll;
	View column, rows[200], cells[200];
	view_init(&column);
	scroll_view_init(&scroll);
	scroll.bar_style = SCROLL_BAR_OVERLAY;
	scroll.base.sizing_rule_horizontal = scroll.base.sizing_rule_vertical = SIZING_RULE_FIXED;
	scroll.base.width = 100;
	scroll.base.height = 95;
	view_add_subview(&scroll.base, &column);
	for (int i = 0; i < 200; i++) {
		view_init(&rows[i]);
		init_colored(&cells[i], 50, 20);
		view_add_subview(&rows[i], &cells[i]);
		view_add_subview(&column, &rows[i]);
	}
	view_layout(&scroll.base);
	bool ok = view_prepare_draw(&scroll.base, &r);
	assert(ok && r.view_count == 5 && r.views[0].rect[1] == 0);
	scroll_view_scroll_to(&scroll, 0, 1010);
	ok = view_prepare_draw(&scroll.base, &r);
	assert(ok && r.view_count == 6 && r.views[0].rect[1] == -10 && r.views[5].rect[1] == 90);
	view_destroy(&scroll.base);
	renderer_deinit(&r);
	printf("PASS: %s\n", __func__);
}
