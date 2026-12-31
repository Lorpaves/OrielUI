#pragma once
#include "test_grid_view.h"
#include "test_table_view.h"

// 遮罩需要 GPU 才能画出来，这里没有窗口，只检查画之前的部分。画面与系统的 CAGradientLayer 比较过。

// MARK: ---淡出---
static int get_fades(const ScrollView *scroll, Gradient masks[2]) {
	return view_get_class(&scroll->base)->get_content_masks(&scroll->base, masks);
}

// 两端的不透明度。没有遮罩时都是 255。
static bool fades_are(const ScrollView *scroll, int first, int last) {
	Gradient masks[2] = {{.stops = {{.color = {0, 0, 0, 255}}, {{0}, 0}, {{0}, 0}, {.color = {0, 0, 0, 255}}}}};
	get_fades(scroll, masks);
	return SDL_abs(masks[0].stops[0].color.a - first) <= 1 && SDL_abs(masks[0].stops[3].color.a - last) <= 1;
}

static void test_edge_fade(void) {
	ScrollView scroll;
	View content;
	Gradient masks[2];
	scroll_view_init(&scroll);
	scroll.bar_style = SCROLL_BAR_OVERLAY;
	init_box(&content, 100, 300);
	View *root = &scroll.base;
	root->sizing_rule_horizontal = root->sizing_rule_vertical = SIZING_RULE_FIXED;
	root->width = root->height = 100;
	view_add_subview(root, &content);
	view_layout(root);
	scroll_view_scroll_to(&scroll, 0, 50);
	assert(!get_fades(&scroll, masks)); // 默认不淡出
	scroll.edge_fade = 20;
	assert(get_fades(&scroll, masks) == 1 && masks[0].type == GRADIENT_LINEAR && masks[0].end.x == 0 && masks[0].end.y == 1);
	assert(masks[0].stop_count == 4 && is_close(masks[0].stops[1].position, 0.2f, 1e-4f) && is_close(masks[0].stops[2].position, 0.8f, 1e-4f));
	assert(masks[0].stops[1].color.a == 255 && masks[0].stops[2].color.a == 255 && fades_are(&scroll, 0, 0));

	// 只有还能继续滚动的一边淡出，离尽头越近越清楚。
	const struct { float y; int first, last; } steps[] = {{0, 255, 0}, {5, 191, 0}, {10, 128, 0}, {20, 0, 0}, {180, 0, 0}, {190, 0, 128}, {200, 0, 255}};
	for (size_t i = 0; i < SDL_arraysize(steps); i++) {
		scroll_view_scroll_to(&scroll, 0, steps[i].y);
		assert(fades_are(&scroll, steps[i].first, steps[i].last));
	}
	// 拉过头时与到头相同。
	root->bounds_origin.y = 230;
	assert(fades_are(&scroll, 0, 255));
	root->bounds_origin.y = -30;
	assert(fades_are(&scroll, 255, 0));
	// 视图很小时，两端各占一半。
	scroll.edge_fade = 80;
	scroll_view_scroll_to(&scroll, 0, 100);
	assert(get_fades(&scroll, masks) == 1 && masks[0].stops[1].position == 0.5f && masks[0].stops[2].position == 0.5f);

	// 两个方向各一个。不能滚动的方向，以及内容没有超出时不需要。
	content.width = 300;
	scroll.horizontal = true;
	view_layout(root);
	assert(get_fades(&scroll, masks) == 2 && masks[0].end.x == 1 && masks[0].end.y == 0 && masks[1].end.y == 1);
	scroll.vertical = false;
	assert(get_fades(&scroll, masks) == 1 && masks[0].end.x == 1);
	content.width = content.height = 100;
	scroll.vertical = true;
	view_layout(root);
	assert(!get_fades(&scroll, masks));
	view_destroy(root);
	printf("PASS: %s\n", __func__);
}

static bool SDLCALL is_late_header(TableView *table, int row) {
	(void)table;
	return row >= 8 && row % 4 == 0;
}

// 停住的标题不淡出，靠近顶部的途中逐渐变清楚，不会突然变化。
static void test_edge_fade_headers(void) {
	TableStage table;
	table_stage_init(&table, 100);
	table.table.row_height = 20;
	table.table.is_header = is_late_header;
	table_view_reload(&table.table);
	view_layout(&table.table.base);
	ScrollView *scroll = &table.table.scroll;
	scroll->edge_fade = 20;
	const struct { float y; int first; } rows[] = {{0, 255}, {60, 0}, {140, 0}, {150, 128}, {160, 255}, {200, 255}, {230, 255}, {240, 255}};
	for (size_t i = 0; i < SDL_arraysize(rows); i++) { // 第 8 行位于 160，之后每 80 有一个标题
		scroll_view_scroll_to(scroll, 0, rows[i].y);
		view_prepare_draw(&table.table.base, &table.renderer);
		assert(fades_are(scroll, rows[i].first, 0));
	}
	table_stage_destroy(&table);

	// 第二个分区的标题和页脚不停住，第一个分区的标题离开后恢复淡出。
	static const GridSection pinned = {
		.group = &grid_row, .header = {.height = GRID_ABSOLUTE(20), .pins_to_visible_bounds = true}, .footer = {.height = GRID_ABSOLUTE(20), .pins_to_visible_bounds = true}
	};
	static const GridSection plain = {.group = &grid_row, .header = {.height = GRID_ABSOLUTE(20)}, .footer = {.height = GRID_ABSOLUTE(20)}};
	GridStage grid;
	grid_stage_init(&grid, &pinned, 30);
	grid.section_count = 2;
	grid.layouts[1] = &plain;
	grid_view_reload(&grid.grid);
	view_layout(&grid.grid.base);
	scroll = &grid.grid.scroll;
	scroll->edge_fade = 10;
	float full = (float)grid.grid.content_height / 2; // 两个分区一样高，都是 540
	assert(full == 540);
	// 依次为停住、开始被推走、推走一半以上、完全离开。页脚在分区的末尾到达底部之前停住。
	const struct { float y; int first, last; } steps[] = {{100, 255, 255}, {500, 255, 0}, {505, 128, 0}, {515, 0, 0}, {600, 0, 0}, {340, 255, 255}, {345, 255, 128}, {350, 255, 0}};
	for (size_t i = 0; i < SDL_arraysize(steps); i++) {
		scroll_view_scroll_to(scroll, 0, steps[i].y);
		view_prepare_draw(&grid.grid.base, &grid.renderer);
		assert(fades_are(scroll, steps[i].first, steps[i].last));
	}
	grid_stage_destroy(&grid);
	printf("PASS: %s\n", __func__);
}

// MARK: ---任意视图---
static struct { bool drawn; Gradient mask; float opacity; SDL_Rect clip; } shown_mask;

static bool SDLCALL record_mask(const View *view, ViewDrawContext *ctx) {
	shown_mask.drawn = true;
	shown_mask.mask = view->mask_gradient ? *view->mask_gradient : (Gradient){0};
	shown_mask.opacity = view->transform.rotation; // 用来检查另一个动画
	shown_mask.clip = ctx->clip;
	return true;
}

static void mask_draw(View *root, Renderer *r, double seconds) {
	Uint64 now = SDL_NS_PER_SECOND + (Uint64)(seconds * SDL_NS_PER_SECOND), next;
	shown_mask.drawn = false;
	view_update(root, now, &next);
	view_prepare_draw(root, r);
	if (r->animating) view_update(root, now, &next);
}

static void test_mask_animation(void) {
	static const Gradient fade = {.end = {0, 1}, .stop_count = 2, .stops = {{.color = {255, 0, 0, 255}}, {.color = {0, 0, 0, 0}}}};
	static const Gradient wide = {.end = {1, 0}, .stop_count = 2, .stops = {{.color = {0, 0, 0, 0}}, {.color = {0, 0, 0, 255}}}};
	Renderer *r = renderer_create();
	View root, box;
	init_box(&root, 200, 200);
	init_box(&box, 100, 100);
	override_class(&box)->draw_content = record_mask;
	view_add_subview(&root, &box);
	view_layout(&root);
	const SDL_Color *first = &shown_mask.mask.stops[0].color, *last = &shown_mask.mask.stops[GRADIENT_MAX_STOPS - 1].color;
	mask_draw(&root, r, 0);
	assert(shown_mask.drawn && !shown_mask.mask.stop_count);

	// 另一个动画进行到一半时，从没有遮罩到有：从全部不透明开始，方向直接到位，不影响正在进行的。
	animation_begin(&root, ANIMATION_LINEAR(2));
	box.transform.rotation = 80;
	animation_end();
	mask_draw(&root, r, 1);
	mask_draw(&root, r, 1.5);
	assert(is_close(shown_mask.opacity, 20, 0.01f));
	animation_begin(&root, ANIMATION_LINEAR(1));
	box.mask_gradient = &fade;
	animation_end();
	mask_draw(&root, r, 1.5);
	assert(shown_mask.mask.end.y == 1 && first->a == 255 && last->a == 255 && is_close(shown_mask.opacity, 20, 0.01f));
	mask_draw(&root, r, 2);
	assert(first->a == 255 && SDL_abs(last->a - 128) <= 1 && is_close(shown_mask.opacity, 40, 0.01f) && box.mask_gradient == &fade);
	mask_draw(&root, r, 2.6);
	assert(shown_mask.mask.stop_count == 2 && last->a == 0 && is_close(shown_mask.opacity, 64, 0.01f));
	mask_draw(&root, r, 3.5);
	assert(shown_mask.opacity == 80 && !box.internal.animator); // 结束后释放

	// 换成另一个，方向和不透明度一起变化。途中去掉，从现在的样子开始恢复。
	animation_begin(&root, ANIMATION_LINEAR(1));
	box.mask_gradient = &wide;
	animation_end();
	mask_draw(&root, r, 4);
	mask_draw(&root, r, 4.5);
	assert(is_close(shown_mask.mask.end.x, 0.5f, 1e-3f) && is_close(shown_mask.mask.end.y, 0.5f, 1e-3f) && SDL_abs(first->a - 128) <= 1 && SDL_abs(last->a - 128) <= 1);
	animation_begin(&root, ANIMATION_LINEAR(1));
	box.mask_gradient = NULL;
	animation_end();
	mask_draw(&root, r, 4.5);
	assert(SDL_abs(first->a - 128) <= 1);
	mask_draw(&root, r, 5.25);
	assert(SDL_abs(first->a - 191) <= 1 && !box.mask_gradient);
	mask_draw(&root, r, 6);
	assert(!shown_mask.mask.stop_count && !box.internal.animator);

	// 不在动画中时直接改变。
	box.mask_gradient = &fade;
	mask_draw(&root, r, 7);
	assert(shown_mask.mask.stop_count == 2 && last->a == 0);
	view_destroy(&root);
	renderer_destory(r);
	printf("PASS: %s\n", __func__);
}

static void test_mask_bounds(void) {
	static const Gradient fade = {.end = {0, 1}, .stop_count = 2, .stops = {{.color = {0, 0, 0, 255}}, {.color = {0, 0, 0, 0}}}};
	Renderer r = {0};
	View root, box, child;
	init_box(&root, 200, 200);
	init_box(&box, 100, 60);
	init_box(&child, 150, 150);
	override_class(&child)->draw_content = record_mask;
	view_add_subview(&root, &box);
	view_add_subview(&box, &child);
	view_layout(&root);
	child.width = child.height = 150;
	box.mask_gradient = &fade;
	view_prepare_draw(&root, &r);
	// 只画视图以内的部分。
	assert(shown_mask.clip.w == 100 && shown_mask.clip.h == 60 && box.internal.drawn_bounds.w == 100 && box.internal.drawn_bounds.h == 60);
	// 已经完全透明的地方仍然响应点击。
	assert(view_hit_test(&root, (SDL_FPoint){50, 59}) == &child && view_hit_test(&root, (SDL_FPoint){50, 80}) == &root);
	// 渐变填写错误时报告失败，与背景相同。
	Gradient invalid = {.stop_count = 1};
	box.mask_gradient = &invalid;
	assert(!view_prepare_draw(&root, &r));
	view_destroy(&root);
	renderer_deinit(&r);
	printf("PASS: %s\n", __func__);
}
