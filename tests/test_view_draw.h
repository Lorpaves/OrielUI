#pragma once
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
	View group = {0}, children[65];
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
