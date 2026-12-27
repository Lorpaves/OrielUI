#pragma once
#include "../Emoji.h"
#include "../Font.h"
#include "../Image.h"
#include "../ImageLoader.h"
#include "../Label.h"
#include "../Renderer.h"
#include "../ScrollView.h"
#include "../View.h"
#include <SDL3_image/SDL_image.h>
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
	assert(r.shadows[0].opacity == 0.5f && r.views[1].opacity == 1);
	// Metal 从左上角开始顺时针读取，主体与阴影必须一致。
	const float expected_radii[4] = {1, 3, 7, 5};
	for (size_t i = 0; i < SDL_arraysize(expected_radii); i++) {
		assert(r.views[1].corner_radius[i] == expected_radii[i]);
		assert(r.shadows[0].corner_radius[i] == expected_radii[i]);
	}
	assert(r.shadows[0].offset[1] == 3);

	// Root → 半透明的 Card（阴影和主体作为一组）→ 下一个兄弟。组外的兄弟不能并入组内。
	const DrawCommand *cmd = r.list.commands;
	assert(r.list.command_count == 5 && r.list.group_count == 1);
	assert(cmd[0].kind == DRAW_VIEW && cmd[0].first == 0 && cmd[0].count == 1);
	assert(cmd[1].kind == DRAW_GROUP && cmd[1].first == 0);
	assert(cmd[2].kind == DRAW_SHADOW && cmd[2].first == 0 && cmd[2].count == 1);
	assert(cmd[3].kind == DRAW_VIEW && cmd[3].first == 1 && cmd[3].count == 1);
	assert(cmd[4].kind == DRAW_VIEW && cmd[4].first == 2 && cmd[4].count == 1);
	const RenderGroup *group_info = &r.list.groups[0];
	assert(group_info->begin == 2 && group_info->end == 4 && group_info->opacity == 0.5f);

	// 不透明时阴影和主体直接绘制，主体与兄弟合并。
	card.opacity = 1;
	ok = view_prepare_draw(&root, &r);
	cmd = r.list.commands;
	assert(ok && r.list.command_count == 3 && !r.list.group_count);
	assert(cmd[1].kind == DRAW_SHADOW && cmd[2].first == 1 && cmd[2].count == 2);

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
	const ClipMask *mask = &r.list.clips[0];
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
	assert(ok && r.list.clip_count == 1 && r.view_count == 3);

	// 圆角嵌套没有层数限制，每层都指向外一层。
	View chain[40];
	for (int i = 0; i < (int)SDL_arraysize(chain); i++) {
		init_box(&chain[i], 50, 50);
		chain[i].corner_radius.top_left = 4;
		chain[i].clip_to_bounds = true;
		if (i) view_add_subview(&chain[i - 1], &chain[i]);
	}
	ok = view_prepare_draw(&chain[0], &r);
	assert(ok && r.list.clip_count == SDL_arraysize(chain));
	for (Uint32 i = 0; i < r.list.clip_count; i++) assert(r.list.clips[i].parent == i);
	renderer_deinit(&r);
	printf("PASS: %s\n", __func__);
}

static void test_view_opacity(void) {
	Renderer r = {0};
	View root, panel, card, sibling;
	init_box(&root, 200, 100);
	init_box(&panel, 40, 40);
	init_box(&card, 20, 20);
	init_box(&sibling, 20, 20);
	panel.opacity = 0.5f;
	card.opacity = 0.25f;
	card.shadow = (Shadow){.color = {0, 0, 0, 255}, .radius = 4, .offset_x = 30, .opacity = 0.5f};
	view_add_subview(&root, &panel);
	view_add_subview(&panel, &card);
	view_add_subview(&root, &sibling);
	view_layout(&root);

	// 有重叠的半透明子树成组：组内按不透明绘制，透明度只在叠加时生效一次。
	bool ok = view_prepare_draw(&root, &r);
	assert(ok && r.view_count == 4 && r.shadow_count == 1 && r.list.group_count == 2);
	for (Uint32 i = 0; i < r.view_count; i++) assert(r.views[i].opacity == 1);
	assert(r.shadows[0].opacity == 0.5f);
	const RenderGroup *outer = &r.list.groups[0], *inner = &r.list.groups[1];
	assert(outer->opacity == 0.5f && inner->opacity == 0.25f);
	assert(outer->parent == 0 && inner->parent == 1);
	assert(outer->begin < inner->begin && inner->end <= outer->end);
	// 组的范围包含阴影，外层包含内层。
	assert(rect_is(inner->bounds, 0, 0, 54, 24));
	assert(rect_is(outer->bounds, 0, 0, 54, 40));

	// 只有一层内容时不会重叠，直接相乘，不使用离屏纹理。
	card.shadow.opacity = 0;
	panel.background_color.a = 0;
	ok = view_prepare_draw(&root, &r);
	assert(ok && !r.list.group_count && r.views[1].opacity == 0.125f);

	// 自定义内容可能自行叠加，按一组处理。
	card.draw_content = draw_marker;
	ok = view_prepare_draw(&root, &r);
	assert(ok && r.list.group_count && r.views[2].opacity == 1);

	// 组内的圆角裁剪从头开始，外层的遮罩只在叠加时使用一次。
	card.draw_content = NULL;
	card.shadow.opacity = 1;
	root.clip_to_bounds = card.clip_to_bounds = true;
	root.corner_radius.top_left = card.corner_radius.top_left = 8;
	View dot;
	init_box(&dot, 4, 4);
	view_add_subview(&card, &dot);
	view_layout(&root);
	ok = view_prepare_draw(&root, &r);
	assert(ok && r.list.clip_count == 2 && r.list.clips[1].parent == 0);
	for (Uint32 i = 0; i < r.list.command_count; i++) {
		if (r.list.commands[i].kind == DRAW_GROUP && r.list.commands[i].first == 0)
			assert(r.list.commands[i].mask == 1);
	}

	panel.opacity = 0;
	ok = view_prepare_draw(&root, &r);
	assert(ok && r.view_count == 2 && !r.shadow_count);
	renderer_deinit(&r);
	printf("PASS: %s\n", __func__);
}

// now 为毫秒。
static bool update_at(View *root, Uint64 now) {
	return view_update(root, SDL_MS_TO_NS(now));
}

static bool is_close(float actual, float expected, float tolerance) {
	return SDL_fabsf(actual - expected) <= tolerance;
}

static bool send_gesture(View *root, ScrollPhase phase, float y, float dy, double time) {
	return scroll_view_handle_gesture(root, &(ScrollGesture){.phase = phase, .x = 10, .y = y, .dy = dy, .time = time});
}

static void test_scroll_layout(void) {
	// 高 100 的列表里有 50 行，每行 20，间距 2，内边距上下各 4。
	View root, footer, rows[50];
	ScrollView list;
	init_box(&root, 200, 160);
	root.axis = AXIS_VERTICAL;
	scroll_view_init(&list);
	list.base.spacing = 2;
	list.base.padding = (EdgeInset){.top = 4, .bottom = 4};
	init_box(&footer, 200, 60);
	view_add_subview(&root, &list.base);
	view_add_subview(&root, &footer);
	for (int i = 0; i < 50; i++) {
		view_init(&rows[i]);
		rows[i].min_height = 20;
		rows[i].sizing_rule_horizontal = SIZING_RULE_GROW;
		rows[i].background_color = (SDL_Color){(Uint8)i, 0, 0, 255};
		view_add_subview(&list.base, &rows[i]);
	}
	view_layout(&root);
	// 列表占据剩余空间，行保持原高度，内容尺寸包含间距和内边距。
	assert(list.base.height == 100 && list.base.width == 200 && footer.y == 100);
	assert(rows[0].height == 20 && rows[49].y == 4 + 49 * 22);
	assert(list.y.content == 8 + 50 * 20 + 49 * 2 && list.x.content == 200);

	// 只生成可见的行：4 + 4 × 22 = 92 之后还能露出第 5 行的一部分。
	Renderer r = {0};
	bool ok = view_prepare_draw(&root, &r);
	assert(ok && r.view_count == 1 + 5 + 1);
	assert(r.views[1].rect[1] == 4 && r.views[1].color[0] == 0);
	assert(rect_is(r.list.commands[1].clip, 0, 0, 200, 100));

	// 滚动只改变绘制位置，不改变布局结果。
	assert(scroll_view_scroll_to(&list, 0, 220) && !scroll_view_scroll_to(&list, 0, 220));
	ok = view_prepare_draw(&root, &r);
	assert(ok && rows[10].y == 224 && r.views[2].rect[1] == 4 && r.views[2].color[0] == 10 / 255.0f);
	assert(r.views[1].rect[1] == -18 && r.views[1].color[0] == 9 / 255.0f); // 上一行还露出 2 个像素

	// 到达边缘后停止，水平方向没有开启。内容变短后回到新的末尾。
	assert(scroll_view_scroll_to(&list, 50, 99999) && list.y.position == list.y.content - 100 && list.x.position == 0);
	while (list.base.last_child != &rows[5]) view_remove_subview(&list.base, list.base.last_child);
	view_layout(&root);
	assert(list.y.content == 8 + 6 * 20 + 5 * 2 && list.y.position == list.y.content - 100);

	// 内容不足时不能滚动，居中等对齐方式仍然有效。超出时从起点排列，否则开头的部分滚动不到。
	ScrollView small;
	View item;
	scroll_view_init(&small);
	small.horizontal = true;
	small.base.sizing_rule_horizontal = small.base.sizing_rule_vertical = SIZING_RULE_FIXED;
	small.base.width = small.base.height = 100;
	small.base.alignment_x = small.base.alignment_y = 0.5f;
	init_box(&item, 20, 20);
	view_add_subview(&small.base, &item);
	view_layout(&small.base);
	assert(item.x == 40 && item.y == 40 && !scroll_view_scroll_to(&small, 10, 10));
	item.width = item.height = 300;
	view_layout(&small.base);
	assert(item.x == 0 && item.y == 0 && scroll_view_scroll_to(&small, 999, 999));
	assert(small.x.position == 200 && small.y.position == 200);
	renderer_deinit(&r);
	printf("PASS: %s\n", __func__);
}

static void test_scroll_bounce(void) {
	// 可见 400，内容 1000。
	ScrollView scroll;
	View item;
	scroll_view_init(&scroll);
	scroll.base.sizing_rule_horizontal = scroll.base.sizing_rule_vertical = SIZING_RULE_FIXED;
	scroll.base.width = 200;
	scroll.base.height = 400;
	init_box(&item, 200, 1000);
	view_add_subview(&scroll.base, &item);
	view_layout(&scroll.base);
	View *root = &scroll.base;

	// 跟随手指，方向和距离与手势一致。
	send_gesture(root, SCROLL_PHASE_BEGAN, 10, 0, 1.00);
	assert(send_gesture(root, SCROLL_PHASE_CHANGED, 10, 30, 1.01) && scroll.y.position == 30);
	// 越过顶端后阻力变为 20 倍，与系统函数 _NSElasticDeltaForReboundDelta 一致。
	send_gesture(root, SCROLL_PHASE_CHANGED, 10, -1030, 1.02);
	assert(scroll.y.position == 0 && is_close(scroll.y.stretch, -50, 0.001f));
	// 手指不离开就一直保持。
	update_at(root, 1500);
	assert(is_close(scroll.y.stretch, -50, 0.001f) && scroll_view_get_offset(&scroll).y == scroll.y.stretch);
	// 反向移动先收回拉伸，多余的部分继续滚动。
	send_gesture(root, SCROLL_PHASE_CHANGED, 10, 400, 1.51);
	assert(is_close(scroll.y.stretch, -30, 0.001f) && scroll.y.position == 0);
	send_gesture(root, SCROLL_PHASE_CHANGED, 10, 625, 1.52);
	assert(scroll.y.stretch == 0 && is_close(scroll.y.position, 25, 0.01f));

	// 松手后按系统的曲线弹回，期望值来自 _NSElasticDeltaForTimeDelta(50, 0, t)。
	scroll.latency = 0; // 以下只检查曲线本身
	send_gesture(root, SCROLL_PHASE_CHANGED, 10, -1025, 1.53);
	send_gesture(root, SCROLL_PHASE_ENDED, 10, 0, 2.0);
	const float curve[] = {50, 26.763f, 14.325f, 7.668f, 4.104f, 2.197f, 1.176f, 0.629f, 0.337f};
	for (int i = 0; i < (int)SDL_arraysize(curve); i++) {
		update_at(root, (Uint64)(2000 + i * 50));
		assert(is_close(scroll.y.stretch, -curve[i], 0.01f));
	}
	// 回弹期间系统仍会发来惯性，应当忽略。
	send_gesture(root, SCROLL_PHASE_MOMENTUM, 10, -80, 2.41);
	send_gesture(root, SCROLL_PHASE_MOMENTUM_ENDED, 10, 0, 2.42);
	update_at(root, 3000);
	assert(scroll.y.stretch == 0 && !scroll.y.snapping && scroll.y.position == 0 && !scroll.tracking);

	// 惯性撞到底部时按速度冲出再弹回，期望值来自 _NSElasticDeltaForTimeDelta(0, -1000, t)。
	scroll_view_scroll_to(&scroll, 0, 595);
	send_gesture(root, SCROLL_PHASE_BEGAN, 10, 1, 4.00);
	send_gesture(root, SCROLL_PHASE_ENDED, 10, 0, 4.01);
	send_gesture(root, SCROLL_PHASE_MOMENTUM, 10, 10, 4.02);
	scroll.latency = 0;
	assert(scroll.y.position == 600 && scroll.y.snapping && scroll.ignore_momentum);
	const float overshoot[] = {0, 8.297f, 8.882f, 7.131f, 5.089f, 3.405f, 2.187f};
	for (int i = 0; i < (int)SDL_arraysize(overshoot); i++) {
		update_at(root, (Uint64)(4020 + i * 50));
		assert(is_close(scroll.y.stretch, overshoot[i], 0.02f));
	}
	// 回弹途中再次按住，从当前位置继续，不会跳动。
	float before = scroll.y.stretch;
	send_gesture(root, SCROLL_PHASE_BEGAN, 10, 0, 4.33);
	assert(is_close(scroll.y.stretch, before, 0.001f) && !scroll.y.snapping && scroll.tracking);
	update_at(root, 4500);
	assert(is_close(scroll.y.stretch, before, 0.001f));
	send_gesture(root, SCROLL_PHASE_ENDED, 10, 0, 4.6);
	update_at(root, 6000);
	assert(scroll.y.stretch == 0);

	// 关闭回弹后停在边缘。
	scroll.bounces = false;
	send_gesture(root, SCROLL_PHASE_BEGAN, 10, 0, 7.0);
	send_gesture(root, SCROLL_PHASE_CHANGED, 10, -50, 7.01);
	send_gesture(root, SCROLL_PHASE_CHANGED, 10, 500, 7.02);
	assert(scroll.y.position == 600 && scroll.y.stretch == 0);
	send_gesture(root, SCROLL_PHASE_ENDED, 10, 0, 7.03);

	// 普通滚轮平滑移动，不回弹。
	scroll.bounces = true;
	assert(send_gesture(root, SCROLL_PHASE_WHEEL, 10, -120, 8.0) && scroll.y.position == 600);
	float last = 600;
	for (Uint64 now = 8000; now < 9000; now += 16) {
		update_at(root, now);
		assert(scroll.y.position <= last);
		last = scroll.y.position;
	}
	assert(scroll.y.position == 480 && !scroll.y.animating);
	send_gesture(root, SCROLL_PHASE_WHEEL, 10, 9999, 9.0);
	for (Uint64 now = 9000; now < 10500; now += 16) update_at(root, now);
	assert(scroll.y.position == 600 && scroll.y.stretch == 0);
	printf("PASS: %s\n", __func__);
}

static void test_scroll_smoothness(void) {
	ScrollView scroll;
	View item;
	scroll_view_init(&scroll);
	scroll.base.sizing_rule_horizontal = scroll.base.sizing_rule_vertical = SIZING_RULE_FIXED;
	scroll.base.width = scroll.base.height = 400;
	init_box(&item, 400, 100000);
	view_add_subview(&scroll.base, &item);
	view_layout(&scroll.base);
	View *root = &scroll.base;

	// 手指匀速移动，事件的频率与 60 Hz 的屏幕略有偏差，每帧移动的距离仍应均匀。
	const double rates[] = {59.3, 60, 61, 90, 118, 125};
	for (size_t i = 0; i < SDL_arraysize(rates); i++) {
		const double speed = 900, start = 1 + (double)i * 100;
		int sent = 0;
		send_gesture(root, SCROLL_PHASE_BEGAN, 10, 0, start);
		float previous = 0, worst = 0;
		for (int frame = 0; frame < 600; frame++) {
			double now = start + frame / 60.0;
			// 事件在发生 1–2 毫秒后才送达。
			while (start + (sent + 1) / rates[i] + 0.001 + (sent * 7 % 10) * 0.0001 <= now) {
				sent++;
				send_gesture(root, SCROLL_PHASE_CHANGED, 10, (float)(speed / rates[i]), start + sent / rates[i]);
			}
			view_update(root, (Uint64)(now * SDL_NS_PER_SECOND));
			float shown = scroll_view_get_offset(&scroll).y;
			if (frame > 60) worst = SDL_max(worst, SDL_fabsf(shown - previous - 15));
			previous = shown;
		}
		assert(worst < 2); // 不做插值时会达到 15，即整整停顿一帧
		// 同步时几乎不增加延迟，有偏差时不超过一个事件间隔加送达时间。
		assert(scroll.latency < 1 / rates[i] + 0.0045);
		send_gesture(root, SCROLL_PHASE_ENDED, 10, 0, start + 11);
		scroll_view_scroll_to(&scroll, 0, 0);
	}

	// 惯性滚动途中按住，停在当前显示的位置，不会跳动。
	send_gesture(root, SCROLL_PHASE_BEGAN, 10, 20, 1000.00);
	send_gesture(root, SCROLL_PHASE_ENDED, 10, 0, 1000.01);
	for (int i = 0; i < 10; i++) {
		send_gesture(root, SCROLL_PHASE_MOMENTUM, 10, 40, 1000.02 + i * 0.016);
		view_update(root, (Uint64)((1000.022 + i * 0.016) * SDL_NS_PER_SECOND));
	}
	float before = scroll_view_get_offset(&scroll).y;
	send_gesture(root, SCROLL_PHASE_BEGAN, 10, 0, 1000.17);
	view_update(root, (Uint64)(1000.18 * SDL_NS_PER_SECOND));
	view_update(root, (Uint64)(1001.0 * SDL_NS_PER_SECOND));
	assert(is_close(scroll_view_get_offset(&scroll).y, before, 0.001f));
	printf("PASS: %s\n", __func__);
}

static void test_scroll_nested(void) {
	// 外层可见 200，内容为内层列表（可见 100，内容 160）加一个 300 高的方块。
	ScrollView outer, inner;
	View tall, below;
	scroll_view_init(&outer);
	outer.base.sizing_rule_horizontal = outer.base.sizing_rule_vertical = SIZING_RULE_FIXED;
	outer.base.width = outer.base.height = 200;
	scroll_view_init(&inner);
	inner.base.sizing_rule_vertical = SIZING_RULE_FIXED;
	inner.base.height = 100;
	init_box(&tall, 200, 160);
	init_box(&below, 200, 300);
	view_add_subview(&outer.base, &inner.base);
	view_add_subview(&inner.base, &tall);
	view_add_subview(&outer.base, &below);
	view_layout(&outer.base);
	assert(outer.y.content == 400 && inner.y.content == 160);
	View *root = &outer.base;

	// 一次手势只由一个视图响应，内层到底后由它自己回弹，不会突然带动外层。
	send_gesture(root, SCROLL_PHASE_BEGAN, 50, 20, 1.0);
	send_gesture(root, SCROLL_PHASE_CHANGED, 50, 60, 1.01);
	assert(inner.y.position == 60 && is_close(inner.y.stretch, 1, 0.001f) && outer.y.position == 0);
	send_gesture(root, SCROLL_PHASE_ENDED, 50, 0, 1.02);
	update_at(root, 3000);
	// 内层已经到底，下一次手势交给外层，中途移到内层上方也不变。
	send_gesture(root, SCROLL_PHASE_BEGAN, 50, 30, 4.0);
	send_gesture(root, SCROLL_PHASE_CHANGED, 5, 20, 4.01);
	assert(outer.y.position == 50 && inner.y.position == 60);
	send_gesture(root, SCROLL_PHASE_ENDED, 5, 0, 4.02);
	// 画面更新后按看到的位置判断，内层只剩窗口中 0–50 的部分。
	update_at(root, 4500);
	send_gesture(root, SCROLL_PHASE_BEGAN, 60, -10, 5.0);
	assert(outer.y.position == 40 && inner.y.position == 60);
	update_at(root, 5500);
	send_gesture(root, SCROLL_PHASE_BEGAN, 20, -10, 6.0);
	assert(outer.y.position == 40 && inner.y.position == 50);
	// 不在视图上时不响应。
	assert(!send_gesture(root, SCROLL_PHASE_WHEEL, 500, 10, 7.0));
	printf("PASS: %s\n", __func__);
}

static bool send_mouse(View *root, Uint32 type, float x, float y) {
	SDL_Event event = {.type = type};
	if (type == SDL_EVENT_MOUSE_MOTION) {
		event.motion.x = x;
		event.motion.y = y;
	} else {
		event.button.button = SDL_BUTTON_LEFT;
		event.button.x = x;
		event.button.y = y;
	}
	return scroll_view_handle_event(root, &event);
}

static void test_scroll_bar(void) {
	ScrollView scroll;
	View item;
	scroll_view_init(&scroll);
	scroll.base.sizing_rule_horizontal = scroll.base.sizing_rule_vertical = SIZING_RULE_FIXED;
	scroll.base.width = 200;
	scroll.base.height = 400;
	init_box(&item, 200, 800);
	view_add_subview(&scroll.base, &item);
	view_layout(&scroll.base);
	View *root = &scroll.base;

	// 滑块的位置和长度与 NSScroller 在同样大小下的实测值一致。
	const struct { float content, value, start, length; } bars[] = {
		{800, 0, 3, 197}, {800, 0.5f, 101.5f, 197}, {800, 1, 200, 197},
		{4000, 0, 3, 39}, {4000, 0.5f, 180.5f, 39}, {4000, 1, 358, 39},
		{20000, 0, 3, 26}, {20000, 0.5f, 187, 26}, {20000, 1, 371, 26}
	};
	float start, length;
	for (size_t i = 0; i < SDL_arraysize(bars); i++) {
		item.height = bars[i].content;
		view_layout(root);
		scroll_view_scroll_to(&scroll, 0, (bars[i].content - 400) * bars[i].value);
		scroll_view_get_bar(&scroll, true, &start, &length);
		assert(is_close(start, bars[i].start, 0.5f) && is_close(length, bars[i].length, 0.5f));
	}
	scroll_view_get_bar(&scroll, false, &start, &length);
	assert(length == 0);

	// 平时隐藏，滚动时显示，静止后淡出。
	item.height = 800;
	view_layout(root);
	scroll_view_scroll_to(&scroll, 0, 0);
	Renderer r = {0};
	bool ok = view_prepare_draw(root, &r);
	assert(ok && r.view_count == 1);
	double now = (double)SDL_GetTicksNS() / SDL_NS_PER_SECOND;
	Uint64 base = (Uint64)(now * 1000);
	send_gesture(root, SCROLL_PHASE_BEGAN, 10, 0, now);
	send_gesture(root, SCROLL_PHASE_CHANGED, 10, 100, now);
	send_gesture(root, SCROLL_PHASE_ENDED, 10, 0, now);
	ok = view_prepare_draw(root, &r);
	assert(ok && r.view_count == 2 && scroll.bar_alpha == 1);
	const float *rect = r.views[1].rect;
	assert(rect[0] == 200 - 3 - 6 && rect[2] == 6 && is_close(rect[3], 197, 0.5f));
	if (!scroll_get_preferences().bars_always_visible) {
		update_at(root, base + 400);
		assert(scroll.bar_alpha == 1);
		update_at(root, base + 625);
		assert(scroll.bar_alpha > 0.3f && scroll.bar_alpha < 0.7f);
		assert(update_at(root, base + 900) && scroll.bar_alpha == 0 && !update_at(root, base + 950));
	}

	// 指针移到滚动条上变宽，移开后恢复。
	send_gesture(root, SCROLL_PHASE_WHEEL, 10, 1, now);
	scroll_view_scroll_to(&scroll, 0, 0);
	assert(send_mouse(root, SDL_EVENT_MOUSE_MOTION, 190, 50) && scroll.y.hovered);
	for (Uint64 t = base + 1000; t < base + 1400; t += 16) update_at(root, t);
	assert(scroll.y.expansion == 1 && scroll.bar_alpha == 1);
	ok = view_prepare_draw(root, &r);
	assert(ok && r.view_count == 3 && r.views[2].rect[2] == 11);

	// 拖动滑块：移动 98.5 正好是一半行程。拖到外面也继续响应，松开后停止。
	send_mouse(root, SDL_EVENT_MOUSE_BUTTON_DOWN, 190, 50);
	assert(scroll.y.dragging && scroll.y.position == 0);
	send_mouse(root, SDL_EVENT_MOUSE_MOTION, -300, 50 + 98.5f);
	assert(is_close(scroll.y.position, 200, 0.5f));
	send_mouse(root, SDL_EVENT_MOUSE_MOTION, 190, 9999);
	assert(scroll.y.position == 400);
	send_mouse(root, SDL_EVENT_MOUSE_BUTTON_UP, 190, 9999);
	send_mouse(root, SDL_EVENT_MOUSE_MOTION, 190, 50);
	assert(!scroll.y.dragging && scroll.y.position == 400);

	// 点按空白处翻一页或跳到该位置，内容区域的点击不受影响。
	send_mouse(root, SDL_EVENT_MOUSE_BUTTON_DOWN, 190, 10);
	send_mouse(root, SDL_EVENT_MOUSE_BUTTON_UP, 190, 10);
	for (Uint64 t = base + 1400; t < base + 2600; t += 16) update_at(root, t);
	assert(scroll.y.position == 0);
	send_mouse(root, SDL_EVENT_MOUSE_BUTTON_DOWN, 100, 300);
	assert(!scroll.y.dragging && !scroll.y.animating && scroll.y.position == 0);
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

static void test_font_sizes(void) {
	TTF_Font *regular = font_manager_get_font(16, FONT_WEIGHT_REGULAR);
	assert(regular && regular == font_manager_get_font(16, FONT_WEIGHT_REGULAR));
	assert(!font_manager_get_font(0, FONT_WEIGHT_REGULAR));
	const FontWeight weights[] = {FONT_WEIGHT_REGULAR, FONT_WEIGHT_LIGHT, FONT_WEIGHT_BOLD};
	const float sizes[] = {11, 16, 28, 64};
	Renderer r = {0};
	for (size_t i = 0; i < SDL_arraysize(weights); i++) {
		for (size_t j = 0; j < SDL_arraysize(sizes); j++) {
			TTF_Font *font = font_manager_get_font(sizes[j], weights[i]);
			assert(font);
			const FontSet *set = font_manager_find_set(font);
			assert(set && set->size == sizes[j] && set->weight == weights[i]);
			if (set->fallbacks[0]) {
				// 每种字号都带有同样大小的中文，一个汉字正好占一个字号的宽度。
				int w;
				bool ok = TTF_GetStringSize(font, "汉", 0, &w, NULL);
				assert(ok && w == (int)sizes[j]);
			}
			if (set->fallbacks[1]) {
				// emoji 的大小与系统排版一致，图像由不小于它的一档缩小。高分屏选用足够清晰的大图。
				const int emoji_heights[] = {14, 20, 28, 64};
				assert(set->emoji_height == emoji_heights[j]);
				assert(TTF_GetFontAscent(set->fallbacks[1]) >= set->emoji_height);
				TTF_Font *retina = renderer_get_font(&r, set->fallbacks[1], 2.0f);
				assert(retina && TTF_GetFontAscent(retina) >= set->emoji_height * 2);

				// 按实际大小占用宽度，自然宽度下不折行，少一个像素就会折行。
				Label label;
				label_init(&label, "A 😀👩‍💻");
				label_set_font(&label, sizes[j], weights[i]);
				view_layout(&label.base);
				assert(label.line_nums == 1);
				label.text = "A 😀👩‍💻 B😀 C";
				view_layout(&label.base);
				int text_width = 0, w;
				const char *parts[] = {"A ", " B", " C"};
				for (int k = 0; k < 3; k++) {
					bool ok = TTF_GetStringSize(font, parts[k], 0, &w, NULL);
					assert(ok);
					text_width += w;
				}
				assert(label.line_nums == 1);
				assert(SDL_fabsf(label.base.width - (float)(text_width + 3 * set->emoji_height)) <= 1);
				label_wrap_lines(&label, label.base.width - 2);
				assert(label.line_nums == 2);
				label_deinit(&label);
			}
		}
	}
	// 粗体确实更粗，不属于 FontManager 的字体不受影响。
	assert(TTF_GetFontWeight(font_manager_get_font(16, FONT_WEIGHT_BOLD)) > TTF_GetFontWeight(regular));
	assert(!font_manager_find_set(font_manager->latin));
	renderer_deinit(&r);

	// 混排时整行共用一条基线，取各字体中最高的，纯英文行不受影响。
	Label plain, mixed;
	label_init(&plain, "Metal");
	label_init(&mixed, "你好，Metal 😀");
	for (size_t j = 0; j < SDL_arraysize(sizes); j++) {
		bool ok = label_set_font(&plain, sizes[j], FONT_WEIGHT_BOLD) && label_set_font(&mixed, sizes[j], FONT_WEIGHT_BOLD);
		assert(ok);
		label_wrap_lines(&plain, 2000);
		label_wrap_lines(&mixed, 2000);
		assert(plain.lines[0].ascent == TTF_GetFontAscent(plain.font));
		const FontSet *set = font_manager_find_set(mixed.font);
		if (set->fallbacks[0]) assert(mixed.lines[0].ascent >= TTF_GetFontAscent(set->fallbacks[0]));
		if (set->fallbacks[1]) {
			assert(mixed.lines[0].ascent >= set->emoji_height - set->emoji_below);
			assert(mixed.base.height >= mixed.lines[0].ascent + set->emoji_below);
		}
	}
	label_deinit(&plain);
	label_deinit(&mixed);
	font_manager_deinit();
	printf("PASS: %s\n", __func__);
}

static void test_image_formats(void) {
	// 1x1 的红色 GIF，SDL 自身不支持，由 SDL_image 解码。
	static const Uint8 gif[] = {
		'G', 'I', 'F', '8', '9', 'a', 1, 0, 1, 0, 0x80, 0, 0, 0xFF, 0, 0, 0, 0, 0,
		0x2C, 0, 0, 0, 0, 1, 0, 1, 0, 0, 2, 2, 0x44, 1, 0, 0x3B
	};
	LoadedImage image;
	bool ok = image_load_memory(gif, sizeof gif, 0, &image);
	assert(ok && !image.animation && image.width == 1 && image.height == 1);
	Uint8 red, green, blue, alpha;
	ok = SDL_ReadSurfacePixel(image.surface, 0, 0, &red, &green, &blue, &alpha);
	assert(ok && red == 255 && green == 0 && blue == 0 && alpha == 255);
	SDL_DestroySurface(image.surface);
	ok = image_load_memory("not an image", 12, 0, &image);
	assert(!ok && !image.surface && !image.animation);
	// 文件头不完整的 GIF 会让 SDL_image 无限递归，应当正常返回失败。
	for (size_t length = 0; length < 19; length++) {
		ok = image_load_memory(gif, length, 0, &image);
		assert(!ok && !image.surface);
	}
	// 损坏的文件可能声明 65535 × 65535，不能按这个尺寸分配内存。
	Uint8 huge[sizeof gif];
	SDL_memcpy(huge, gif, sizeof gif);
	SDL_memset(huge + 6, 0xFF, 4);
	if (image_load_memory(huge, sizeof huge, 256, &image)) {
		assert(image.surface->w <= 256 && image.surface->h <= 256);
		SDL_DestroySurface(image.surface);
	}
	printf("PASS: %s\n", __func__);
}

static void test_image_orientation(void) {
	// 64x32 的图，左上角 16x16 为白色，其余为黑色。
	SDL_Surface *source = SDL_CreateSurface(64, 32, SDL_PIXELFORMAT_RGB24);
	SDL_Rect corner = {0, 0, 16, 16};
	bool ok = source && SDL_FillSurfaceRect(source, &corner, 0xFFFFFFFF);
	SDL_IOStream *stream = SDL_IOFromDynamicMem();
	ok = ok && stream && IMG_SaveJPG_IO(source, stream, false, 100);
	assert(ok);
	size_t size = (size_t)SDL_TellIO(stream);
	const Uint8 *jpeg = SDL_GetPointerProperty(SDL_GetIOProperties(stream), SDL_PROP_IOSTREAM_DYNAMIC_MEMORY_POINTER, NULL);

	// 在文件头之后插入一段只含方向的 EXIF。
	Uint8 exif[] = {
		0xFF, 0xE1, 0, 34, 'E', 'x', 'i', 'f', 0, 0, 'M', 'M', 0, 42, 0, 0, 0, 8,
		0, 1, 0x01, 0x12, 0, 3, 0, 0, 0, 1, 0, 1, 0, 0, 0, 0, 0, 0
	};
	Uint8 *data = malloc(size + sizeof exif);
	assert(jpeg && data);
	// 白色方块摆正后所在的角：横向、纵向，1 表示右侧或底部。
	const int expected[8][2] = {{0, 0}, {1, 0}, {1, 1}, {0, 1}, {0, 0}, {1, 0}, {1, 1}, {0, 1}};
	for (int i = 0; i < 8; i++) {
		exif[29] = (Uint8)(i + 1);
		SDL_memcpy(data, jpeg, 2);
		SDL_memcpy(data + 2, exif, sizeof exif);
		SDL_memcpy(data + 2 + sizeof exif, jpeg + 2, size - 2);
		LoadedImage image;
		ok = image_load_memory(data, size + sizeof exif, 0, &image);
		SDL_Surface *surface = image.surface;
		assert(ok && surface->w == (i < 4 ? 64 : 32) && surface->h == (i < 4 ? 32 : 64));
		assert(image.width == surface->w && image.height == surface->h);
		for (int right = 0; right < 2; right++) {
			for (int bottom = 0; bottom < 2; bottom++) {
				Uint8 red;
				ok = SDL_ReadSurfacePixel(surface, right ? surface->w - 5 : 4, bottom ? surface->h - 5 : 4, &red, NULL, NULL, NULL);
				assert(ok && (red > 128) == (right == expected[i][0] && bottom == expected[i][1]));
			}
		}
		SDL_DestroySurface(surface);

		// 缩小解码时方向不变，仍然报告原图尺寸。
		ok = image_load_memory(data, size + sizeof exif, 16, &image);
		assert(ok && image.width == (i < 4 ? 64 : 32) && image.height == (i < 4 ? 32 : 64));
		assert(image.surface->w == (i < 4 ? 16 : 8) && image.surface->h == (i < 4 ? 8 : 16));
		SDL_DestroySurface(image.surface);
	}
	// 被截断的 EXIF 不能越界读取。
	for (size_t length = 0; length < 2 + sizeof exif; length++) {
		Uint8 *truncated = malloc(length ? length : 1);
		assert(truncated);
		SDL_memcpy(truncated, data, length);
		LoadedImage image;
		ok = image_load_memory(truncated, length, 0, &image);
		assert(!ok);
		free(truncated);
	}
	free(data);
	SDL_CloseIO(stream);
	SDL_DestroySurface(source);
	printf("PASS: %s\n", __func__);
}

// 生成红、绿、蓝三帧，每帧 50 毫秒。
static SDL_IOStream *create_animation(const char *type) {
	SDL_Surface *frames[3];
	int delays[3] = {50, 50, 50};
	for (int i = 0; i < 3; i++) {
		frames[i] = SDL_CreateSurface(16, 16, SDL_PIXELFORMAT_RGBA32);
		assert(frames[i]);
		bool ok = SDL_FillSurfaceRect(frames[i], NULL, SDL_MapSurfaceRGBA(frames[i], i == 0 ? 255 : 0, i == 1 ? 255 : 0, i == 2 ? 255 : 0, 255));
		assert(ok);
	}
	IMG_Animation animation = {.w = 16, .h = 16, .count = 3, .frames = frames, .delays = delays};
	SDL_IOStream *stream = SDL_IOFromDynamicMem();
	bool ok = stream && IMG_SaveAnimationTyped_IO(&animation, stream, false, type);
	assert(ok);
	for (int i = 0; i < 3; i++) SDL_DestroySurface(frames[i]);
	return stream;
}

// 返回占主导的颜色：0 红、1 绿、2 蓝。
static int main_color(SDL_Surface *surface) {
	Uint8 c[3];
	bool ok = SDL_ReadSurfacePixel(surface, 8, 8, &c[0], &c[1], &c[2], NULL);
	assert(ok);
	return c[0] > 128 ? 0 : c[1] > 128 ? 1 : 2;
}

static void test_image_animation(void) {
	const char *types[] = {"GIF", "WEBP", "APNG"};
	for (size_t i = 0; i < SDL_arraysize(types); i++) {
		SDL_IOStream *stream = create_animation(types[i]);
		const void *data = SDL_GetPointerProperty(SDL_GetIOProperties(stream), SDL_PROP_IOSTREAM_DYNAMIC_MEMORY_POINTER, NULL);
		LoadedImage loaded;
		bool ok = image_load_memory(data, (size_t)SDL_TellIO(stream), 0, &loaded);
		SDL_CloseIO(stream); // 动画自己保留数据
		assert(ok && loaded.animation && loaded.duration == 50 && main_color(loaded.surface) == 0);

		View root;
		init_box(&root, 100, 100);
		Image image;
		image_init(&image, NULL);
		image.surface = loaded.surface;
		image.animation = loaded.animation;
		image.frame_duration = loaded.duration;
		view_add_subview(&root, &image.base);

		// 按时间推进，到点才换帧，播完一遍后从头循环。
		assert(!update_at(&root, 1000) && !update_at(&root, 1049));
		Uint64 now = 1050;
		for (int frame = 1; frame <= 7; frame++, now += 50) {
			assert(update_at(&root, now) && main_color(image.surface) == frame % 3);
			assert(!update_at(&root, now + 49));
		}
		// 长时间没有更新时不追赶，只前进一帧。
		assert(update_at(&root, now + 5000) && !update_at(&root, now + 5001));
		// 暂停后恢复，重新计时。
		image.paused = true;
		assert(!update_at(&root, now + 9000));
		image.paused = false;
		assert(!update_at(&root, now + 9000) && update_at(&root, now + 9050));
		image_deinit(&image);
	}
	printf("PASS: %s\n", __func__);
}

static size_t emoji_bytes(const char *text) {
	return emoji_length(text, SDL_strlen(text));
}

static void test_emoji_sequences(void) {
	// 每个都是一个整体。
	const char *emoji[] = {
		"😀", "👍🏽", "✌🏽", "🇨🇳", "❤️", "1️⃣", "#⃣",
		"👩‍💻", "👨‍👩‍👧‍👦", "👩🏽‍💻", "🏳️‍🌈", "❤️‍🔥", "🏴󠁧󠁢󠁥󠁮󠁧󠁿"
	};
	for (size_t i = 0; i < SDL_arraysize(emoji); i++) assert(emoji_bytes(emoji[i]) == SDL_strlen(emoji[i]));
	assert(emoji_bytes("👩‍💻👩‍💻") == SDL_strlen("👩‍💻"));
	assert(emoji_bytes("🇨🇳🇨🇳") == SDL_strlen("🇨🇳") && emoji_bytes("👩‍A") == SDL_strlen("👩"));
	// 普通文字和默认为文字样式的符号。
	const char *others[] = {"", "A", "12", "你好", "→", "★", "❤", "\xF0\x9F"};
	for (size_t i = 0; i < SDL_arraysize(others); i++) assert(!emoji_bytes(others[i]));

	TTF_Font *font = font_manager_get_font(16, FONT_WEIGHT_REGULAR);
	assert(font);
	if (font_manager_find_set(font)->fallbacks[1]) {
		// 组合 emoji 与单个 emoji 等宽，换行位置仍对应原文。
		Label single, joined;
		label_init(&single, "A 😀 B 😀\nC");
		label_init(&joined, "A 👩‍💻 B 👨‍👩‍👧‍👦\nC");
		view_layout(&single.base);
		view_layout(&joined.base);
		assert(joined.base.width == single.base.width && joined.base.height == single.base.height);
		assert(joined.line_nums == 2 && joined.lines[0].width == single.lines[0].width);
		assert(joined.lines[0].draw_length == SDL_strlen("A 👩‍💻 B 👨‍👩‍👧‍👦"));
		assert(joined.text[joined.lines[1].start_index] == 'C');
		assert(label_get_min_width(&joined) == label_get_min_width(&single));

		// 极窄时每行一个，不会从组合中间断开。
		joined.text = "👩‍💻👩‍💻👩‍💻";
		label_wrap_lines(&joined, 22);
		assert(joined.line_nums == 3);
		for (int i = 0; i < 3; i++) {
			assert(joined.lines[i].start_index == (size_t)i * SDL_strlen("👩‍💻"));
			assert(joined.lines[i].draw_length == SDL_strlen("👩‍💻") && joined.lines[i].width == 20);
		}
		label_deinit(&single);
		label_deinit(&joined);
	}

	// 按自然宽度排版时，显式换行之外不应再折行。
	Label paragraphs;
	label_init(&paragraphs, "Hello Metal\nC\r\n\nEnd");
	view_layout(&paragraphs.base);
	assert(paragraphs.line_nums == 4 && paragraphs.lines[0].draw_length == 11);
	assert(paragraphs.lines[1].start_index == 12 && paragraphs.lines[1].draw_length == 1);
	assert(paragraphs.lines[2].start_index == 15 && paragraphs.lines[2].draw_length == 0);
	assert(paragraphs.lines[3].start_index == 16);
	label_deinit(&paragraphs);
	font_manager_deinit();
	printf("PASS: %s\n", __func__);
}
