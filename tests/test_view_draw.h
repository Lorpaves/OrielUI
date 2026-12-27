#pragma once
#include "../Font.h"
#include "../Image.h"
#include "../Label.h"
#include "../Renderer.h"
#include "../View.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>

// 自定义视图在自己的背景之上绘制一块色标。
static bool SDLCALL draw_marker(const View *view, ViewDrawContext *ctx) {
	View marker = {
		.x = view->x + 4, .y = view->y + 4,
		.width = 8, .height = 8, .opacity = 1,
		.background_color = {255, 0, 0, 255}
	};
	return view_draw_background(&marker, ctx);
}

static bool SDLCALL reject_draw(const View *view, ViewDrawContext *ctx) {
	(void)view;
	(void)ctx;
	return false;
}

static void test_view_draw_content(void) {
	Renderer r = {0};
	View parent, child;
	view_init(&parent);
	view_init(&child);
	assert(parent.draw_content && child.draw_content == parent.draw_content);
	View *plain = view_create();
	assert(plain && plain->draw_content == parent.draw_content);
	free(plain);
	parent.type = VIEW_TYPE_CUSTOM;
	parent.width = parent.height = 40;
	parent.background_color = (SDL_Color){0, 0, 255, 255};
	parent.draw_content = draw_marker;
	child.width = child.height = 20;
	child.background_color = (SDL_Color){0, 255, 0, 255};
	view_add_subview(&parent, &child);

	bool ok = view_prepare_draw(&parent, &r);
	assert(ok && r.view_count == 3);
	assert(r.views[0].color[2] == 1 && r.views[1].color[0] == 1 && r.views[2].color[1] == 1);
	assert(r.list.command_count == 1 && r.list.commands[0].count == 3);

	// 子节点绘制失败，不能提交已经收集的父节点或兄弟节点。
	child.draw_content = reject_draw;
	ok = view_prepare_draw(&parent, &r);
	assert(!ok && !r.view_count && !r.list.command_count);

	// 没有可见背景时，仍然调用内容回调。
	child.draw_content = NULL;
	parent.background_color.a = 0;
	ok = view_prepare_draw(&parent, &r);
	assert(ok && r.view_count == 2 && r.views[0].color[0] == 1);
	renderer_deinit(&r);
	printf("PASS: custom view content order and error recovery\n");
}

// 只测试布局树生成的绘制顺序，不需要创建窗口或 GPU 设备。
static void test_view_draw(void) {
	Renderer r = {0};
	View root, panel, card, sibling;
	view_init(&root);
	view_init(&panel);
	view_init(&card);
	view_init(&sibling);
	View *nodes[] = {&root, &panel, &card, &sibling};
	for (size_t i = 0; i < SDL_arraysize(nodes); i++) {
		nodes[i]->sizing_rule_horizontal = nodes[i]->sizing_rule_vertical = SIZING_RULE_FIXED;
		nodes[i]->width = nodes[i]->height = 20;
	}
	root.width = root.height = 160;
	root.padding.left = 10;
	root.background_color = (SDL_Color){255, 255, 255, 255};
	panel.width = panel.height = 60;
	panel.padding.left = 6;
	card.background_color = (SDL_Color){0, 128, 255, 255};
	card.corner_radius = (CornerRadii){
		.top_left = 1, .top_right = 3, .bottom_left = 5, .bottom_right = 7
	};
	card.opacity = 0.5f;
	card.shadow = (Shadow){.color = {0, 0, 0, 255}, .offset_y = 3, .opacity = 0.5f};
	sibling.border = (Border){.width = 2, .color = {255, 0, 0, 255}};
	view_add_subview(&root, &panel);
	view_add_subview(&panel, &card);
	view_add_subview(&root, &sibling);
	view_layout(&root);

	bool ok = view_prepare_draw(&root, &r);
	assert(ok && r.view_dirty && r.shadow_dirty);
	assert(r.view_count == 3 && r.shadow_count == 1);
	assert(r.views[1].rect[0] == 16 && r.shadows[0].rect[0] == 16);
	assert(r.views[1].color[1] == 128 / 255.0f && r.views[2].border_width == 2);
	assert(r.shadows[0].opacity == 0.25f);
	// Metal 从左上角开始顺时针读取，主体与阴影必须一致。
	const float expected_radii[4] = {1, 3, 7, 5};
	for (size_t i = 0; i < SDL_arraysize(expected_radii); i++) {
		assert(r.views[1].corner_radius[i] == expected_radii[i]);
		assert(r.shadows[0].corner_radius[i] == expected_radii[i]);
	}
	assert(r.shadows[0].offset[1] == 3);

	// Root → Card 阴影 → Card 与下一个兄弟的主体（合并）。
	const DrawCommand *cmd = r.list.commands;
	assert(r.list.command_count == 3);
	assert(cmd[0].kind == DRAW_VIEW && cmd[0].first == 0 && cmd[0].count == 1);
	assert(cmd[1].kind == DRAW_SHADOW && cmd[1].first == 0 && cmd[1].count == 1);
	assert(cmd[2].kind == DRAW_VIEW && cmd[2].first == 1 && cmd[2].count == 2);

	card.shadow.opacity = 0;
	ok = view_prepare_draw(&root, &r);
	assert(ok && r.shadow_count == 0 && r.list.command_count == 1);
	assert(r.list.commands[0].count == 3);

	// 大量兄弟节点触发三个 CPU 数组的扩容。
	View group, children[65];
	view_init(&group); // 透明度会传给子视图，未初始化时为 0，整组不可见
	for (size_t i = 0; i < SDL_arraysize(children); i++) {
		children[i] = card;
		children[i].parent = NULL;
		children[i].shadow.opacity = 1;
		view_add_subview(&group, &children[i]);
	}
	ok = view_prepare_draw(&group, &r);
	assert(ok && r.view_count == 65 && r.shadow_count == 65 && r.list.command_count == 130);
	assert(r.list.commands[128].first == 64 && r.list.commands[129].first == 64);
	View empty = {0};
	ok = view_prepare_draw(&empty, &r);
	assert(ok && r.view_count == 0 && r.shadow_count == 0 && r.list.command_count == 0);
	renderer_deinit(&r);
	printf("PASS: view_draw layout, shadow order, batching and growth\n");
}

static void init_box(View *view, float width, float height) {
	view_init(view);
	view->sizing_rule_horizontal = view->sizing_rule_vertical = SIZING_RULE_FIXED;
	view->width = width;
	view->height = height;
	view->background_color = (SDL_Color){255, 255, 255, 255};
}

static bool rect_is(SDL_Rect rect, int x, int y, int w, int h) {
	return rect.x == x && rect.y == y && rect.w == w && rect.h == h;
}

static void test_view_clip_to_bounds(void) {
	Renderer r = {0};
	View root, panel, wide, sibling;
	init_box(&root, 200, 100);
	init_box(&panel, 40, 40);
	init_box(&wide, 90, 20);
	init_box(&sibling, 20, 20);
	view_add_subview(&root, &panel);
	view_add_subview(&panel, &wide);
	view_add_subview(&root, &sibling);
	view_layout(&root);
	const DrawCommand *cmd;

	// 默认不裁剪，全部合并成一次绘制。
	assert(!panel.clip_to_bounds);
	bool ok = view_prepare_draw(&root, &r);
	assert(ok && r.view_count == 4 && r.list.command_count == 1);

	// 直角只用裁剪矩形，且不影响自己的背景和后面的兄弟节点。
	panel.clip_to_bounds = true;
	ok = view_prepare_draw(&root, &r);
	cmd = r.list.commands;
	assert(ok && r.list.command_count == 3 && !r.list.clip_count);
	assert(cmd[0].count == 2 && cmd[1].count == 1 && cmd[2].count == 1);
	assert(rect_is(cmd[1].clip, 0, 0, 40, 40) && !cmd[1].mask);
	assert(SDL_RectsEqual(&cmd[0].clip, &cmd[2].clip));

	// 圆角增加遮罩，可见边框不会被子视图盖住。
	panel.corner_radius = (CornerRadii){.top_left = 1, .top_right = 3, .bottom_left = 5, .bottom_right = 7};
	panel.border = (Border){.width = 2, .color = {0, 0, 0, 255}};
	ok = view_prepare_draw(&root, &r);
	cmd = r.list.commands;
	assert(ok && rect_is(cmd[1].clip, 2, 2, 36, 36) && cmd[1].mask == 1 && !cmd[2].mask);
	const ClipMask *mask = &r.list.clips[0].mask;
	assert(mask->inset == 2 && mask->rect[2] == 40);
	assert(mask->corner_radius[2] == 7 && mask->corner_radius[3] == 5);

	// 嵌套时与外层求交，并保留外层圆角。
	View inner;
	init_box(&inner, 90, 90);
	wide.clip_to_bounds = true;
	wide.corner_radius.top_left = 4;
	view_add_subview(&wide, &inner);
	view_layout(&root);
	ok = view_prepare_draw(&root, &r);
	cmd = r.list.commands;
	assert(ok && r.list.clip_count == 2 && cmd[2].mask == 2 && r.list.clips[1].parent == 1);
	assert(rect_is(cmd[2].clip, 2, 2, 36, 18));

	// 完全移出可见区域的子树直接跳过。
	wide.x = 300;
	ok = view_prepare_draw(&root, &r);
	assert(ok && r.list.clip_count == 1 && r.view_count == 4);

	// 圆角嵌套超过上限时报错，不会提交不完整的画面。
	View chain[CLIP_MASK_MAX + 1];
	for (int i = 0; i <= CLIP_MASK_MAX; i++) {
		init_box(&chain[i], 50, 50);
		chain[i].corner_radius.top_left = 4;
		chain[i].clip_to_bounds = i < CLIP_MASK_MAX;
		if (i) view_add_subview(&chain[i - 1], &chain[i]);
	}
	ok = view_prepare_draw(&chain[0], &r);
	assert(ok && r.list.clip_count == CLIP_MASK_MAX);
	chain[CLIP_MASK_MAX].clip_to_bounds = true;
	ok = view_prepare_draw(&chain[0], &r);
	assert(!ok && !r.list.command_count && !r.list.clip_count);
	renderer_deinit(&r);
	printf("PASS: %s\n", __func__);
}

static void test_view_opacity(void) {
	Renderer r = {0};
	View root, panel, card, sibling;
	init_box(&root, 100, 100);
	init_box(&panel, 40, 40);
	init_box(&card, 20, 20);
	init_box(&sibling, 20, 20);
	panel.opacity = 0.5f;
	card.opacity = 0.5f;
	card.shadow = (Shadow){.color = {0, 0, 0, 255}, .opacity = 0.5f};
	view_add_subview(&root, &panel);
	view_add_subview(&panel, &card);
	view_add_subview(&root, &sibling);
	view_layout(&root);

	bool ok = view_prepare_draw(&root, &r);
	assert(ok && r.view_count == 4 && r.shadow_count == 1);
	assert(r.views[0].opacity == 1 && r.views[1].opacity == 0.5f);
	assert(r.views[2].opacity == 0.25f && r.shadows[0].opacity == 0.125f);
	assert(r.views[3].opacity == 1);

	// 自定义内容同样继承当前节点的透明度。
	card.draw_content = draw_marker;
	ok = view_prepare_draw(&root, &r);
	assert(ok && r.view_count == 5 && r.views[3].opacity == 0.25f);

	panel.opacity = 0;
	ok = view_prepare_draw(&root, &r);
	assert(ok && r.view_count == 2 && !r.shadow_count);
	renderer_deinit(&r);
	printf("PASS: %s\n", __func__);
}

static void test_image_layout(void) {
	View column;
	init_box(&column, 100, 300);
	column.axis = AXIS_VERTICAL;
	Image image;
	bool ok = image_init(&image, "missing.png");
	assert(!ok && !image.surface);
	view_add_subview(&column, &image.base);
	view_layout(&column);
	assert(image.base.width == 0 && image.base.height == 0);

	// 小图保持原尺寸，大图缩到容器宽度并保持比例。
	image.surface = SDL_CreateSurface(80, 40, SDL_PIXELFORMAT_RGBA32);
	view_layout(&column);
	assert(image.base.width == 80 && image.base.height == 40);
	SDL_DestroySurface(image.surface);
	image.surface = SDL_CreateSurface(400, 200, SDL_PIXELFORMAT_RGBA32);
	view_layout(&column);
	assert(image.base.width == 100 && image.base.height == 50);

	// 没有 GPU 设备时明确报错。
	Renderer r = {0};
	ok = view_prepare_draw(&column, &r);
	assert(!ok && !r.view_count && !r.list.command_count);
	renderer_deinit(&r);
	image_deinit(&image);
	printf("PASS: %s\n", __func__);
}

static void test_emoji_font_size(void) {
	bool ok = font_manager_init();
	assert(ok);
	if (font_manager->fallbacks[1]) {
		// 位图字体不能按最大档（160 像素）参与排版，高分屏使用对应的大图。
		Renderer r = {0};
		TTF_Font *font = font_manager->base_font;
		TTF_Font *retina = renderer_get_font(&r, font, 2.0f);
		int w, h, w2, h2;
		assert(retina);
		ok = TTF_GetStringSize(font, "😀", 0, &w, &h) && TTF_GetStringSize(retina, "😀", 0, &w2, &h2);
		assert(ok && w == 20 && h <= 28 && w2 == 40);
		renderer_deinit(&r);
	}
	font_manager_deinit();
	printf("PASS: %s\n", __func__);
}
