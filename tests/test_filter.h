#pragma once
#include "Graphics/Filter.h"
#include "View/ViewInternal.h"
#include "test_mask.h"

static bool matrix_is(const FilterEffect *effect, const float expected[3][4]) {
	for (int i = 0; i < 12; i++) {
		if (!is_close(effect->matrix[i / 4][i % 4], expected[i / 4][i % 4], 1e-4f)) return false;
	}
	return true;
}

static void test_filter_matrix(void) {
	// 前三个的数值来自 QuartzCore 的 CAColorMatrixMakeBrightness、CAColorMatrixMakeContrast 和 CAColorMatrixMakeSaturation。
	static const struct { Filter filter; float matrix[3][4]; } known[] = {
		{FILTER_BRIGHTNESS(0.2f), {{1, 0, 0, 0.2f}, {0, 1, 0, 0.2f}, {0, 0, 1, 0.2f}}},
		{FILTER_CONTRAST(0.5f), {{0.5f, 0, 0, 0.25f}, {0, 0.5f, 0, 0.25f}, {0, 0, 0.5f, 0.25f}}},
		{FILTER_SATURATION(0.25f), {{0.40945f, 0.5364f, 0.05415f, 0}, {0.15945f, 0.7864f, 0.05415f, 0}, {0.15945f, 0.5364f, 0.30415f, 0}}},
		{FILTER_GRAYSCALE(0.75f), {{0.40945f, 0.5364f, 0.05415f, 0}, {0.15945f, 0.7864f, 0.05415f, 0}, {0.15945f, 0.5364f, 0.30415f, 0}}},
		{FILTER_COLOR_INVERT, {{-1, 0, 0, 1}, {0, -1, 0, 1}, {0, 0, -1, 1}}},
		{FILTER_COLOR_MULTIPLY({255, 51, 0, 255}), {{1, 0, 0, 0}, {0, 0.2f, 0, 0}, {0, 0, 0, 0}}}
	};
	for (size_t i = 0; i < SDL_arraysize(known); i++) {
		FilterEffect effect = filter_resolve((FilterList){&known[i].filter, 1}, false);
		assert(matrix_is(&effect, known[i].matrix) && effect.blur == 0 && effect.opacity == 1 && filter_changes_color(&effect));
	}
	// 色相转一圈回到原来的颜色，途中灰色不变。
	const Filter hues[] = {FILTER_HUE_ROTATION(90), FILTER_HUE_ROTATION(150), FILTER_HUE_ROTATION(120)};
	FilterEffect effect = filter_resolve(FILTERS(hues), false);
	for (int i = 0; i < 12; i++) assert(is_close(effect.matrix[i / 4][i % 4], i % 5 == 0, 2e-3f));
	effect = filter_resolve((FilterList){hues, 1}, false);
	for (int i = 0; i < 3; i++) assert(is_close(effect.matrix[i][0] + effect.matrix[i][1] + effect.matrix[i][2], 1, 1e-4f));

	// 依次起作用，顺序不同结果也不同，途中不会截断。模糊合成一次。
	static const Filter first[] = {FILTER_BLUR(3), FILTER_BRIGHTNESS(0.4f), FILTER_CONTRAST(0.5f), FILTER_BLUR(4)};
	static const Filter second[] = {FILTER_CONTRAST(0.5f), FILTER_BRIGHTNESS(0.4f)}, back[] = {FILTER_BRIGHTNESS(0.9f), FILTER_BRIGHTNESS(-0.9f)};
	effect = filter_resolve(FILTERS(first), false);
	assert(is_close(effect.blur, 5, 1e-4f) && is_close(effect.matrix[0][0], 0.5f, 1e-4f) && is_close(effect.matrix[0][3], 0.45f, 1e-4f));
	effect = filter_resolve(FILTERS(second), false);
	assert(effect.blur == 0 && is_close(effect.matrix[0][3], 0.65f, 1e-4f));
	effect = filter_resolve(FILTERS(back), false);
	assert(is_close(effect.matrix[1][1], 1, 1e-4f) && is_close(effect.matrix[1][3], 0, 1e-4f));
	const Filter faded = FILTER_COLOR_MULTIPLY({255, 255, 255, 51}), dynamic = {.type = FILTER_TYPE_COLOR_MULTIPLY, .color = COLOR_TEXT};
	assert(is_close(filter_resolve((FilterList){&faded, 1}, false).opacity, 0.2f, 1e-4f));
	assert(filter_resolve((FilterList){&dynamic, 1}, false).matrix[0][0] == 0 && filter_resolve((FilterList){&dynamic, 1}, true).matrix[0][0] == 1); // 随外观变化

	const Filter negative = FILTER_SATURATION(-1); // 与系统相同，当作 0
	assert(is_close(filter_resolve((FilterList){&negative, 1}, false).matrix[0][0], 0.2126f, 1e-4f));
	static const Filter nothing[] = {FILTER_BLUR(0), FILTER_SATURATION(1), FILTER_CONTRAST(1), FILTER_HUE_ROTATION(0)};
	effect = filter_resolve(FILTERS(nothing), false);
	assert(filter_is_identity(&effect));
	effect = filter_resolve((FilterList){0}, false);
	assert(filter_is_identity(&effect));
	printf("PASS: %s\n", __func__);
}

// 只生成命令，不需要 GPU。
static void test_filter_draw(void) {
	static const Filter blur[] = {FILTER_BLUR(4)}, gray[] = {FILTER_GRAYSCALE(1)}, nothing[] = {FILTER_BLUR(0)};
	Renderer r = {0};
	View root, box, child;
	init_box(&root, 200, 200);
	init_box(&box, 60, 40);
	init_box(&child, 20, 20);
	view_add_subview(&root, &box);
	view_add_subview(&box, &child);
	view_layout(&root);
	bool ok = view_prepare_draw(&root, &r);
	assert(ok && !r.list.group_count && !r.list.filter_count);
	box.content_filters = FILTERS(nothing); // 没有效果的不需要多画
	ok = view_prepare_draw(&root, &r);
	assert(ok && !r.list.group_count);

	// 整个子树为一组。半透明在外面一组，处理之后才起作用。
	box.content_filters = FILTERS(gray);
	box.opacity = 0.5f;
	ok = view_prepare_draw(&root, &r);
	const RenderGroup *group = &r.list.groups[1];
	assert(ok && r.list.group_count == 2 && r.list.filter_count == 1 && r.list.groups[0].opacity == 0.5f && !r.list.groups[0].filter);
	assert(group->filter == 1 && group->opacity == 1 && !r.list.filters[0].blurs && r.views[1].opacity == 1 && r.views[2].opacity == 1);
	box.opacity = 1;

	// 模糊超出视图，屏幕以外的部分也可能看得见。
	box.content_filters = FILTERS(blur);
	ok = view_prepare_draw(&root, &r);
	group = &r.list.groups[0];
	int margin = r.list.filters[0].blur.margin;
	assert(ok && r.list.filters[0].blurs && margin >= 12 && r.list.commands[1].clip.w > 200 && box.internal.drawn_bounds.w == 60 + 24);
	assert(group->bounds.w == 60 && group->bounds.h == 40);
	// blur_radius 与 FILTER_BLUR 相同，一起使用时仍然只模糊一次。负数当作 0。
	const Blur expected = r.list.filters[0].blur;
	box.content_filters = (FilterList){0};
	box.blur_radius = 4;
	ok = view_prepare_draw(&root, &r);
	assert(ok && r.list.filter_count == 1 && SDL_memcmp(&r.list.filters[0].blur, &expected, sizeof expected) == 0);
	box.blur_radius = 3;
	box.content_filters = FILTERS(blur);
	ok = view_prepare_draw(&root, &r);
	assert(ok && r.list.filter_count == 1 && is_close(r.list.filters[0].effect.blur, 5, 1e-4f));
	box.blur_radius = -3;
	ok = view_prepare_draw(&root, &r);
	assert(ok && r.list.filters[0].effect.blur == 4);
	box.blur_radius = 0;
	box.x = -65;
	child.x = -65;
	ok = view_prepare_draw(&root, &r);
	assert(ok && r.list.group_count == 1 && r.list.groups[0].bounds.x == -margin && r.list.groups[0].bounds.w == margin - 5); // 离边缘 5，只画用得到的部分
	box.x = -80;
	ok = view_prepare_draw(&root, &r);
	assert(ok && !r.list.group_count);
	box.x = child.x = 0;

	// 与 CALayer 相同，处理之后再按 clip_to_bounds 裁剪。
	box.clip_to_bounds = true;
	ok = view_prepare_draw(&root, &r);
	assert(ok && r.list.commands[1].clip.w == 60 && r.list.commands[1].clip.h == 40);
	box.clip_to_bounds = false;

	// 阴影按处理之后的样子，在外面一组。外层的组包含模糊的部分。
	box.shadow = (Shadow){.color = {0, 0, 0, 255}, .radius = 5, .opacity = 1};
	ok = view_prepare_draw(&root, &r);
	assert(ok && !r.shadow_count && r.list.group_count == 2 && r.list.groups[0].shadow.enabled && !r.list.groups[0].filter);
	assert(r.list.groups[1].filter == 1 && r.list.groups[1].parent == 1 && r.list.groups[0].bounds.w > 60);
	renderer_deinit(&r);
	view_destroy(&root);
	printf("PASS: %s\n", __func__);
}

static FilterEffect shown_filter;
static bool filter_animating;

static bool SDLCALL record_filter(const View *view, ViewDrawContext *ctx) {
	filter_animating = animation_get_filter(view, &shown_filter);
	if (!filter_animating) shown_filter = view_get_filter_effect(view, ctx->dark);
	return true;
}

static void test_filter_animation(void) {
	static const Filter soft[] = {FILTER_BLUR(8)}, dimmed[] = {FILTER_GRAYSCALE(1), FILTER_BRIGHTNESS(-0.2f)};
	Renderer *r = renderer_create();
	View root, box;
	init_box(&root, 200, 200);
	init_box(&box, 100, 100);
	override_class(&box)->draw_content = record_filter;
	view_add_subview(&root, &box);
	view_layout(&root);
	mask_draw(&root, r, 0);
	assert(filter_is_identity(&shown_filter) && !box.internal.animator);

	// 从没有到有。
	animation_begin(&root, ANIMATION_LINEAR(1));
	box.content_filters = FILTERS(soft);
	animation_end();
	mask_draw(&root, r, 1);
	assert(filter_animating && shown_filter.blur == 0);
	mask_draw(&root, r, 1.25);
	assert(is_close(shown_filter.blur, 2, 1e-3f) && !filter_changes_color(&shown_filter) && box.content_filters.items == soft);
	mask_draw(&root, r, 2.1);
	assert(shown_filter.blur == 8 && !box.internal.animator);

	// 种类和个数都不同，也能互相变化。途中去掉，从现在的样子恢复。
	animation_begin(&root, ANIMATION_LINEAR(1));
	box.content_filters = FILTERS(dimmed);
	animation_end();
	mask_draw(&root, r, 3);
	mask_draw(&root, r, 3.5);
	assert(is_close(shown_filter.blur, 4, 1e-3f) && is_close(shown_filter.matrix[0][3], -0.1f, 1e-3f) && is_close(shown_filter.matrix[0][0], 0.6063f, 1e-3f));
	animation_begin(&root, ANIMATION_LINEAR(1));
	box.content_filters = (FilterList){0};
	animation_end();
	mask_draw(&root, r, 3.5);
	assert(is_close(shown_filter.blur, 4, 1e-3f));
	mask_draw(&root, r, 4.25);
	assert(shown_filter.blur == 0 && is_close(shown_filter.matrix[0][3], -0.05f, 1e-3f)); // 模糊本来就在变为 0，按原来的动画结束
	mask_draw(&root, r, 5);
	assert(filter_is_identity(&shown_filter) && !box.internal.animator);

	// blur_radius 同样带动画，换成 content_filters 时从现在的样子接着变化。
	animation_begin(&root, ANIMATION_LINEAR(1));
	box.blur_radius = 10;
	animation_end();
	mask_draw(&root, r, 5.1);
	mask_draw(&root, r, 5.6);
	assert(is_close(shown_filter.blur, 5, 1e-2f) && box.blur_radius == 10);
	mask_draw(&root, r, 7);
	assert(shown_filter.blur == 10 && !box.internal.animator);
	animation_begin(&root, ANIMATION_LINEAR(1));
	box.blur_radius = 0;
	box.content_filters = FILTERS(soft);
	animation_end();
	mask_draw(&root, r, 8);
	mask_draw(&root, r, 8.5);
	assert(is_close(shown_filter.blur, 9, 1e-2f));
	mask_draw(&root, r, 10);
	assert(shown_filter.blur == 8);

	// 直接修改数组中的数值，不在动画中时立即改变。
	Filter own[] = {FILTER_SATURATION(0.5f)};
	box.content_filters = FILTERS(own);
	mask_draw(&root, r, 11);
	own[0].amount = 0;
	mask_draw(&root, r, 11);
	assert(is_close(shown_filter.matrix[0][0], 0.2126f, 1e-4f));
	view_destroy(&root);
	renderer_destory(r);
	printf("PASS: %s\n", __func__);
}
