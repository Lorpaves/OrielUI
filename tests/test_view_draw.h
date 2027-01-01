#pragma once
#include "Controls/AttributedLabel.h"
#include "Text/AttributedText.h"
#include "Text/Bidi.h"
#include "Controls/Button.h"
#include "Text/Emoji.h"
#include "Text/Font.h"
#include "Controls/Image.h"
#include "Graphics/ImageLoader.h"
#include "Controls/Label.h"
#include "Text/LineBreak.h"
#include "Graphics/Renderer.h"
#include "Controls/ScrollView.h"
#include "Platform/SystemFocus.h"
#include "Platform/SystemText.h"
#include "Controls/TextField.h"
#include "Text/TextLayout.h"
#include "View/View.h"
#include "View/ViewInternal.h"
#include <SDL3_image/SDL_image.h>
#include <assert.h>
#include <float.h>
#include <stdio.h>
#include <stdlib.h>

// 复制 view 现在的 ViewClass，返回后可以替换其中的方法，只影响这一个视图。
static ViewClass *override_class(View *view) {
	static ViewClass classes[64];
	static int count;
	ViewClass *copy = &classes[count++ % 64];
	*copy = *view_get_class(view);
	view->view_class = copy;
	return copy;
}

// 各平台的默认字体不同，只有 macOS 上的文字大小可以与系统控件的实测值比较。
#ifdef SDL_PLATFORM_APPLE
enum { HAS_MAC_FONTS = true };
#else
enum { HAS_MAC_FONTS = false };
#endif

static void ignore_word(void *context, size_t start, size_t end) {
	(void)context;
	(void)start;
	(void)end;
}

// Linux 和 Windows 上可能没有安装 ICU，这时不能按词典分词。
static bool has_dictionary(void) {
	return system_text_find_words("世界", 6, TEXT_BOUNDARY_WORD, ignore_word, NULL);
}

// 自定义视图在自己的背景之上绘制一块色标。
static bool SDLCALL draw_marker(const View *view, ViewDrawContext *ctx) {
	View marker = {
		.x = view->x + 4, .y = view->y + 4,
		.width = 8, .height = 8, .opacity = 1,
		.background = background_color((SDL_Color){255, 0, 0, 255})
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
	assert(!parent.view_class && !view_get_class(&parent)->draw_content);
	View *plain = view_create();
	assert(plain && !plain->view_class);
	view_destroy(plain);
	parent.width = parent.height = 40;
	parent.background = background_color((SDL_Color){0, 0, 255, 255});
	override_class(&parent)->draw_content = draw_marker;
	child.width = child.height = 20;
	child.background = background_color((SDL_Color){0, 255, 0, 255});
	view_add_subview(&parent, &child);

	bool ok = view_prepare_draw(&parent, &r);
	assert(ok && r.view_count == 3);
	assert(r.views[0].color[2] == 1 && r.views[1].color[0] == 1 && r.views[2].color[1] == 1);
	assert(r.list.command_count == 1 && r.list.commands[0].count == 3);

	// 子节点绘制失败，不能提交已经收集的父节点或兄弟节点。
	override_class(&child)->draw_content = reject_draw;
	ok = view_prepare_draw(&parent, &r);
	assert(!ok && !r.view_count && !r.list.command_count);

	// 没有可见背景时，仍然调用内容回调。
	child.view_class = NULL;
	parent.background.color.a = 0;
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
	root.background = background_color((SDL_Color){255, 255, 255, 255});
	panel.width = panel.height = 60;
	panel.padding.left = 6;
	card.background = background_color((SDL_Color){0, 128, 255, 255});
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

// 从系统读取的位置和宽度只适合系统的字体，其他平台的字体不同，只检查规则。
static bool uses_system_font(void) {
#ifdef SDL_PLATFORM_MACOS
	return true;
#else
	return false;
#endif
}

static void init_box(View *view, float width, float height) {
	view_init(view);
	view->sizing_rule_horizontal = view->sizing_rule_vertical = SIZING_RULE_FIXED;
	view->width = width;
	view->height = height;
	view->background = background_color((SDL_Color){255, 255, 255, 255});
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

static void test_view_gradient(void) {
	static const Gradient sunset = {
		.end = {1, 0}, .stop_count = 3,
		.stops = {{{255, 0, 0, 255}, 0}, {{0, 255, 0, 255}, 0}, {{0, 0, 255, 128}, 0}}
	};
	static const Gradient glow = {
		.type = GRADIENT_RADIAL, .start = {0.5f, 0.5f}, .end = {1, 1}, .stop_count = 2,
		.stops = {{{255, 255, 255, 255}, 0.2f}, {{0, 0, 0, 255}, 0.8f}}
	};
	Renderer r = {0};
	View root, a, b, c, d;
	init_box(&root, 100, 100);
	View *nodes[] = {&a, &b, &c, &d};
	for (int i = 0; i < 4; i++) {
		init_box(nodes[i], 10, 10);
		view_add_subview(&root, nodes[i]);
	}
	a.background = b.background = background_gradient(&sunset);
	c.background = background_gradient(&glow);
	view_layout(&root);

	// 相邻视图共用同一份数据，与纯色视图合并为一次绘制。
	bool ok = view_prepare_draw(&root, &r);
	assert(ok && r.view_count == 5 && r.list.command_count == 1 && r.list.gradient_count == 2);
	assert(r.views[0].gradient == 0 && r.views[1].gradient == 1 && r.views[2].gradient == 1);
	assert(r.views[3].gradient == 2 && r.views[4].gradient == 0);
	// 没有填写位置时均匀分布。
	const GradientData *data = r.list.gradients;
	assert(!data[0].radial && data[0].count == 3 && data[0].end[0] == 1);
	assert(data[0].positions[0] == 0 && data[0].positions[1] == 0.5f && data[0].positions[2] == 1);
	assert(data[0].colors[1][1] == 1 && data[0].colors[2][3] == 128 / 255.0f);
	assert(data[1].radial && data[1].positions[0] == 0.2f && data[1].positions[1] == 0.8f);

	Gradient invalid = {.stop_count = 1};
	d.background = background_gradient(&invalid);
	ok = view_prepare_draw(&root, &r);
	assert(!ok && !r.view_count && !r.list.gradient_count);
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
	panel.background.color.a = 0;
	ok = view_prepare_draw(&root, &r);
	assert(ok && !r.list.group_count && r.views[1].opacity == 0.125f);

	// 自定义内容可能自行叠加，按一组处理。
	override_class(&card)->draw_content = draw_marker;
	ok = view_prepare_draw(&root, &r);
	assert(ok && r.list.group_count && r.views[2].opacity == 1);

	// 组内的圆角裁剪从头开始，外层的遮罩只在叠加时使用一次。
	card.view_class = NULL;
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

static Uint64 next_update; // 最近一次更新请求的时间

static bool update_ns(View *root, Uint64 now) {
	return view_update(root, now, &next_update);
}

// now 为毫秒。
static bool update_at(View *root, Uint64 now) {
	return update_ns(root, SDL_MS_TO_NS(now));
}

static bool is_close(float actual, float expected, float tolerance) {
	return SDL_fabsf(actual - expected) <= tolerance;
}

static bool send_gesture(View *root, ScrollPhase phase, float y, float dy, double time) {
	return view_send_scroll(root, &(ScrollGesture){.phase = phase, .x = 10, .y = y, .dy = dy, .time = time});
}

static void test_scroll_layout(void) {
	// 高 100 的列表里有 50 行，每行 20，间距 2，内边距上下各 4。
	View root, footer, rows[50];
	ScrollView list;
	init_box(&root, 200, 160);
	root.axis = AXIS_VERTICAL;
	scroll_view_init(&list);
	list.bar_style = SCROLL_BAR_OVERLAY;
	list.base.spacing = 2;
	list.base.padding = (EdgeInset){.top = 4, .bottom = 4};
	init_box(&footer, 200, 60);
	view_add_subview(&root, &list.base);
	view_add_subview(&root, &footer);
	for (int i = 0; i < 50; i++) {
		view_init(&rows[i]);
		rows[i].min_height = 20;
		rows[i].sizing_rule_horizontal = SIZING_RULE_GROW;
		rows[i].background = background_color((SDL_Color){(Uint8)i, 0, 0, 255});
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
	while (list.base.last_child != &rows[5]) view_remove_from_superview(list.base.last_child);
	view_layout(&root);
	assert(list.y.content == 8 + 6 * 20 + 5 * 2 && list.y.position == list.y.content - 100);

	// 内容不足时不能滚动，居中等对齐方式仍然有效。超出时从起点排列，否则开头的部分滚动不到。
	ScrollView small;
	View item;
	scroll_view_init(&small);
	small.bar_style = SCROLL_BAR_OVERLAY;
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

	// 普通滚轮立即移动，到头不回弹，与 NSScrollView 一致。
	scroll.bounces = true;
	assert(send_gesture(root, SCROLL_PHASE_WHEEL, 10, -120, 8.0) && scroll_view_get_offset(&scroll).y == 480);
	assert(send_gesture(root, SCROLL_PHASE_WHEEL, 10, 9999, 9.0) && scroll_view_get_offset(&scroll).y == 600);
	assert(!send_gesture(root, SCROLL_PHASE_WHEEL, 10, 10, 9.1) && scroll.y.stretch == 0);
	view_destroy(root);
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
			update_ns(root, (Uint64)(now * SDL_NS_PER_SECOND));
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
		update_ns(root, (Uint64)((1000.022 + i * 0.016) * SDL_NS_PER_SECOND));
	}
	float before = scroll_view_get_offset(&scroll).y;
	send_gesture(root, SCROLL_PHASE_BEGAN, 10, 0, 1000.17);
	update_ns(root, (Uint64)(1000.18 * SDL_NS_PER_SECOND));
	update_ns(root, (Uint64)(1001.0 * SDL_NS_PER_SECOND));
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
	view_destroy(&outer.base);
	printf("PASS: %s\n", __func__);
}

// 清除之前的重新绘制请求，这样返回值只反映接下来的事件。
static void drain_display(View *root) {
	view_handle_event(root, &(SDL_Event){0});
}

static bool send_mouse(View *root, Uint32 type, float x, float y) {
	static bool held;
	drain_display(root);
	if (type != SDL_EVENT_MOUSE_MOTION) held = type == SDL_EVENT_MOUSE_BUTTON_DOWN;
	SDL_Event event = {.type = type};
	if (type == SDL_EVENT_MOUSE_MOTION) {
		event.motion.state = held ? SDL_BUTTON_LMASK : 0;
		event.motion.x = x;
		event.motion.y = y;
	} else {
		event.button.button = SDL_BUTTON_LEFT;
		event.button.x = x;
		event.button.y = y;
	}
	return view_handle_event(root, &event);
}

static void test_view_transform(void) {
	Renderer r = {0};
	View root, box, inner;
	init_box(&root, 200, 200);
	root.padding = (EdgeInset){.top = 50, .left = 50};
	init_box(&box, 100, 60); // 占据 (50, 50) 到 (150, 110)，中心为 (100, 80)
	init_box(&inner, 10, 10);
	view_add_subview(&root, &box);
	view_add_subview(&box, &inner);
	box.transform.rotation = 90;
	view_layout(&root);

	// 布局不受影响，绘制时先画到离屏纹理，再贴到旋转后的位置。
	assert(box.x == 50 && box.y == 50 && box.width == 100);
	bool ok = view_prepare_draw(&root, &r);
	assert(ok && r.list.group_count == 1 && r.list.groups[0].transformed && r.view_count == 3);
	const RenderGroup *group = &r.list.groups[0];
	assert(rect_is(group->bounds, 49, 49, 102, 62)); // 四周各留一个像素
	// 左上角顺时针转到右上角：(-51, -31) → (31, -51)。
	const TextVertex *vertices = &r.list.vertices[group->first_vertex];
	assert(vertices[0].pos.x == 131 && vertices[0].pos.y == 29 && vertices[0].uv.x == 0 && vertices[0].uv.y == 0);
	assert(vertices[5].pos.x == 69 && vertices[5].pos.y == 131 && vertices[5].uv.x == 1 && vertices[5].uv.y == 1);

	// 放大时提高精细程度，缩小时降低，略微放大时不变。
	const float scales[][2] = {{1.1f, 1}, {1.5f, 2}, {2, 2}, {3, 4}, {10, 4}, {0.7f, 1}, {0.5f, 0.5f}, {-2, 2}};
	box.transform.rotation = 0;
	for (size_t i = 0; i < SDL_arraysize(scales); i++) {
		box.transform.scale_x = box.transform.scale_y = scales[i][0];
		ok = view_prepare_draw(&root, &r);
		assert(ok && r.list.group_count == 1 && r.list.groups[0].scale == scales[i][1]);
	}
	// 缩放为 0 时不显示，整圈的旋转等于没有变换。
	box.transform.scale_x = 0;
	ok = view_prepare_draw(&root, &r);
	assert(ok && r.view_count == 1 && !r.list.group_count);
	box.transform.scale_x = box.transform.scale_y = 1;
	box.transform.rotation = 720;
	ok = view_prepare_draw(&root, &r);
	assert(ok && r.view_count == 3 && !r.list.group_count);

	// 内外两层的变换依次叠加，透明度只应用一次。
	box.transform.rotation = 30;
	box.opacity = 0.5f;
	inner.transform.scale_x = inner.transform.scale_y = 2;
	ok = view_prepare_draw(&root, &r);
	assert(ok && r.list.group_count == 2 && r.list.groups[1].parent == 1 && r.list.groups[1].in_transform);
	assert(r.list.groups[0].opacity == 0.5f && r.list.groups[1].opacity == 1);
	assert(r.views[1].opacity == 1 && r.views[2].opacity == 1);
	assert(r.list.vertices[r.list.groups[0].first_vertex].color.a == 0.5f);

	// 位置换算与绘制互逆。
	SDL_FPoint point = view_to_local(&box, (SDL_FPoint){100, 80});
	assert(is_close(point.x, 100, 0.001f) && is_close(point.y, 80, 0.001f));
	box.transform.rotation = 90;
	box.transform.scale_x = 2;
	point = view_to_local(&box, (SDL_FPoint){100, 180}); // 中心下方 100，对应右边 50
	assert(is_close(point.x, 150, 0.001f) && is_close(point.y, 80, 0.001f));
	renderer_deinit(&r);
	printf("PASS: %s\n", __func__);
}

static void test_scroll_transform(void) {
	// 可见 100 × 100，内容高 1000，占据 (100, 100) 到 (200, 200)。
	View root, item;
	ScrollView scroll;
	init_box(&root, 300, 300);
	root.padding = (EdgeInset){.top = 100, .left = 100};
	scroll_view_init(&scroll);
	scroll.base.sizing_rule_horizontal = scroll.base.sizing_rule_vertical = SIZING_RULE_FIXED;
	scroll.base.width = scroll.base.height = 100;
	init_box(&item, 100, 1000);
	view_add_subview(&root, &scroll.base);
	view_add_subview(&scroll.base, &item);
	view_layout(&root);

	// 放大 2 倍后占据 (50, 50) 到 (250, 250)，内容仍然紧跟手指，移动一半的距离。
	ScrollGesture wheel = {.phase = SCROLL_PHASE_WHEEL, .x = 60, .y = 60, .dy = 40, .time = 1};
	assert(!view_send_scroll(&root, &wheel));
	scroll.base.transform.scale_x = scroll.base.transform.scale_y = 2;
	assert(view_send_scroll(&root, &wheel) && scroll.y.position == 20);

	// 顺时针转 90 度后，内容的下方朝左，需要向左滚动。
	scroll.base.transform.scale_x = scroll.base.transform.scale_y = 1;
	scroll.base.transform.rotation = 90;
	scroll_view_scroll_to(&scroll, 0, 100);
	wheel = (ScrollGesture){.phase = SCROLL_PHASE_WHEEL, .x = 150, .y = 150, .dx = -30, .time = 2};
	assert(view_send_scroll(&root, &wheel) && is_close(scroll.y.position, 130, 0.001f));
	wheel.dx = 0;
	wheel.dy = 30;
	assert(!view_send_scroll(&root, &wheel)); // 横向没有内容可以滚动

	// 右侧的滚动条转到了下方。
	scroll_view_scroll_to(&scroll, 0, 0);
	scroll.bar_alpha = 1;
	send_mouse(&root, SDL_EVENT_MOUSE_MOTION, 190, 195);
	assert(scroll.y.hovered);
	send_mouse(&root, SDL_EVENT_MOUSE_MOTION, 195, 110);
	assert(!scroll.y.hovered);
	// 隐藏后不再响应。
	scroll.base.transform.scale_x = 0;
	send_mouse(&root, SDL_EVENT_MOUSE_MOTION, 190, 195);
	assert(!scroll.y.hovered);
	printf("PASS: %s\n", __func__);
}

static void test_scroll_bar(void) {
	ScrollView scroll;
	View item;
	scroll_view_init(&scroll);
	scroll.bar_style = SCROLL_BAR_OVERLAY;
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
	update_at(root, base + 400);
	assert(scroll.bar_alpha == 1);
	// 开始淡出之前可以一直休眠，淡出时逐帧更新，之后不再更新。
	assert(next_update > SDL_MS_TO_NS(base + 495) && next_update < SDL_MS_TO_NS(base + 505));
	update_at(root, base + 625);
	assert(scroll.bar_alpha > 0.3f && scroll.bar_alpha < 0.7f && next_update == SDL_MS_TO_NS(base + 625));
	assert(update_at(root, base + 900) && scroll.bar_alpha == 0 && !update_at(root, base + 950));
	assert(next_update == VIEW_UPDATE_NEVER);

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
	send_mouse(root, SDL_EVENT_MOUSE_BUTTON_UP, 100, 300);
	renderer_deinit(&r);
	view_destroy(root);
	printf("PASS: %s\n", __func__);
}

static void init_legacy(ScrollView *scroll, float width, float height) {
	scroll_view_init(scroll);
	scroll->bar_style = SCROLL_BAR_LEGACY;
	scroll->base.sizing_rule_horizontal = scroll->base.sizing_rule_vertical = SIZING_RULE_FIXED;
	scroll->base.width = width;
	scroll->base.height = height;
}

// 高度等于宽度，如按比例缩放的图片。
static Size SDLCALL fit_square(View *view, float width, float height) {
	(void)view, (void)height;
	return (Size){0, width == FLT_MAX ? 0 : width};
}

static int SDLCALL count_ten(TableView *table) {
	(void)table;
	return 10;
}

static View *SDLCALL make_tall_row(TableView *table, int row) {
	(void)row;
	View *view = table_view_dequeue(table, "row");
	if (view) return view;
	view = view_create();
	init_box(view, 10, 60);
	view->sizing_rule_horizontal = SIZING_RULE_GROW;
	view_manage_allocation(view);
	return view;
}

// 始终显示的滚动条，期望的位置和颜色由 NSScrollerStyleLegacy 的 NSScrollView 得到。
static void test_legacy_scroll_bar(void) {
	ScrollView scroll;
	View item;
	Renderer r = {0};
	init_legacy(&scroll, 280, 160);
	init_box(&item, 0, 800);
	item.sizing_rule_horizontal = SIZING_RULE_GROW;
	view_add_subview(&scroll.base, &item);
	view_layout(&scroll.base);
	View *root = &scroll.base;

	// 内容让出一列，不需要先滚动就能看到轨道和滑块。
	assert(scroll.y.occupies && !scroll.x.occupies && item.width == 263 && scroll.y.viewport == 160);
	bool ok = view_prepare_draw(root, &r);
	assert(ok && r.view_count == 3);
	const float *track = r.views[1].rect, *knob = r.views[2].rect;
	assert(track[0] == 266 && track[1] == 3 && track[2] == 11 && track[3] == 154);
	assert(knob[0] == 266 && knob[1] == 3 && knob[2] == 11 && is_close(knob[3], 30.5f, 0.5f));
	assert(!view_layout_if_needed(root));

	// 指针经过时不变宽，可以拖动，点按空白处翻一页。
	send_mouse(root, SDL_EVENT_MOUSE_MOTION, 265, 10);
	assert(scroll.y.hovered);
	send_mouse(root, SDL_EVENT_MOUSE_MOTION, 262, 10);
	assert(!scroll.y.hovered);
	send_mouse(root, SDL_EVENT_MOUSE_BUTTON_DOWN, 270, 10);
	send_mouse(root, SDL_EVENT_MOUSE_MOTION, 270, 9999);
	assert(scroll.y.dragging && scroll.y.position == 640);
	send_mouse(root, SDL_EVENT_MOUSE_BUTTON_UP, 270, 9999);
	update_at(root, SDL_GetTicks() + 60000);
	ok = view_prepare_draw(root, &r);
	assert(ok && r.view_count == 3 && r.views[2].rect[2] == 11 && is_close(r.views[2].rect[1] + r.views[2].rect[3], 157, 0.5f));

	// 小号的更窄。
	scroll.bar_size = CONTROL_SIZE_SMALL;
	view_layout(root);
	assert(item.width == 267);
	ok = view_prepare_draw(root, &r);
	assert(ok && r.views[1].rect[0] == 270 && r.views[1].rect[2] == 7);
	scroll.bar_size = CONTROL_SIZE_REGULAR;

	// 放得下时不占位置，也不显示。刚好放得下，但是被另一个方向的滚动条占用之后就放不下了。
	item.height = 160;
	view_layout(root);
	ok = view_prepare_draw(root, &r);
	assert(ok && !scroll.y.occupies && item.width == 280 && r.view_count == 1);
	scroll.horizontal = true;
	item.sizing_rule_horizontal = SIZING_RULE_FIXED;
	item.width = 600;
	view_layout(root);
	assert(scroll.x.occupies && scroll.y.occupies && scroll.x.viewport == 263 && scroll.y.viewport == 143);
	float start, length;
	scroll_view_get_bar(&scroll, true, &start, &length);
	assert(start == 3 && is_close(length, 137 * 143 / 160.0f, 0.01f));
	scroll_view_scroll_to(&scroll, 9999, 9999);
	assert(scroll.x.position == 600 - 263 && scroll.y.position == 160 - 143);

	// 系统的设置改变后重新排列。
	scroll.bar_style = SCROLL_BAR_AUTOMATIC;
	scroll.prefers_legacy_bars = !scroll_get_preferences().bars_always_visible;
	view_layout(root);
	assert(scroll.x.occupies == scroll.prefers_legacy_bars);
	update_at(root, SDL_GetTicks() + 61000);
	view_layout_if_needed(root);
	assert(scroll.x.occupies == scroll_get_preferences().bars_always_visible && scroll.prefers_legacy_bars == scroll.x.occupies);
	view_destroy(root);

	// 占用一列之后内容反而放得下，不会来回改变。
	static const ViewClass square_class = {.fitting_size = fit_square};
	init_legacy(&scroll, 300, 290);
	view_init(&item);
	item.view_class = &square_class;
	item.sizing_rule_horizontal = SIZING_RULE_GROW;
	view_add_subview(root, &item);
	for (int i = 0; i < 3; i++) {
		view_layout(root);
		assert(scroll.y.occupies && item.width == 283 && item.height == 283 && !view_layout_if_needed(root));
	}
	scroll.base.width = 280;
	view_layout_if_needed(root);
	assert(!scroll.y.occupies && item.width == 280 && item.height == 280);
	view_destroy(root);

	// 行高在绘制时才确定，之后才知道放不下。
	TableView table;
	table_view_init(&table);
	table.scroll.bar_style = SCROLL_BAR_LEGACY;
	table.base.sizing_rule_horizontal = table.base.sizing_rule_vertical = SIZING_RULE_FIXED;
	table.base.width = 200;
	table.base.height = 500;
	table.row_height = -1;
	table.row_count = count_ten;
	table.cell_for_row = make_tall_row;
	view_layout(&table.base);
	assert(!table.scroll.y.occupies);
	ok = view_prepare_draw(&table.base, &r);
	assert(ok && table.scroll.y.occupies && table.scroll.y.content == 600 && table_view_get_cell(&table, 0)->width == 183 && table_view_get_cell(&table, 7)->y == 420);
	view_destroy(&table.base);
	renderer_deinit(&r);
	printf("PASS: %s\n", __func__);
}

static bool has_children(const View *view, View *const expected[], int count) {
	const View *child = view->first_child, *previous = NULL;
	for (int i = 0; i < count; i++) {
		if (!child || child != expected[i] || child->parent != view || child->prev_sibling != previous) return false;
		previous = child;
		child = child->next_sibling;
	}
	return !child && view->last_child == previous;
}

static void SDLCALL count_deinit(View *view) {
	view->x++; // 借用不影响测试的字段计数
}

static void test_view_tree(void) {
	View a, b, items[3];
	view_init(&a);
	view_init(&b);
	View *x = &items[0], *y = &items[1], *z = &items[2];
	for (int i = 0; i < 3; i++) {
		view_init(&items[i]);
		view_add_subview(&a, &items[i]);
	}
	assert(has_children(&a, (View *[]){x, y, z}, 3));
	// 重复添加时移到末尾，添加到其他视图时从原来的视图中移除。
	view_add_subview(&a, x);
	assert(has_children(&a, (View *[]){y, z, x}, 3));
	view_add_subview(&a, x);
	assert(has_children(&a, (View *[]){y, z, x}, 3));
	view_add_subview(&b, z);
	assert(has_children(&a, (View *[]){y, x}, 2) && has_children(&b, (View *[]){z}, 1));
	view_add_subview(&b, y);
	view_add_subview(&b, x);
	assert(!a.first_child && !a.last_child && has_children(&b, (View *[]){z, y, x}, 3));

	// 释放整棵树：每个视图只释放一次，create 创建的连同内存一起释放（由 ASan 检查）。
	for (int i = 0; i < 3; i++) override_class(&items[i])->deinit = count_deinit;
	view_add_subview(&a, &b);
	View *label = label_as_view(label_create("Label")), *button = button_as_view(button_create("Button"));
	View *scroll = scroll_view_as_view(scroll_view_create()), *image = image_as_view(image_create(NULL)), *plain = view_create();
	view_add_subview(y, label);
	view_add_subview(y, button);
	view_add_subview(scroll, image);
	view_add_subview(scroll, plain);
	view_add_subview(x, scroll);
	view_release(label);
	view_release(button);
	view_release(image);
	view_release(plain);
	view_release(scroll);
	view_layout(&a);
	for (int i = 0; i < 3; i++) items[i].x = 0;
	view_destroy(&b);
	assert(!a.first_child && !b.parent && !b.first_child && x->x == 1 && y->x == 1 && z->x == 1 && !y->first_child);
	view_destroy(&a);
	view_destroy(NULL);
	printf("PASS: %s\n", __func__);
}

static void SDLCALL count_click(Button *button, void *context) {
	(void)button;
	++*(int *)context;
}

// 在 down 按下，依次移动到 path 中的位置，最后在原地松开。返回点击次数的变化。
static int press_and_release(View *root, const int *clicks, SDL_FPoint down, const SDL_FPoint *path, int count) {
	int before = *clicks;
	send_mouse(root, SDL_EVENT_MOUSE_MOTION, down.x, down.y);
	send_mouse(root, SDL_EVENT_MOUSE_BUTTON_DOWN, down.x, down.y);
	for (int i = 0; i < count; i++) {
		down = path[i];
		send_mouse(root, SDL_EVENT_MOUSE_MOTION, down.x, down.y);
	}
	send_mouse(root, SDL_EVENT_MOUSE_BUTTON_UP, down.x, down.y);
	return *clicks - before;
}

static void test_button_click(void) {
	int clicks = 0;
	View root;
	Button button;
	init_box(&root, 300, 200);
	root.padding = (EdgeInset){.top = 100, .left = 100};

	// 默认大小与同样文字的 NSButton 实测值一致。
	const struct { char *title; float width; } sizes[] = {{"OK", 42.5f}, {"Cancel", 66}, {"按钮", 50}};
	for (size_t i = 0; i < SDL_arraysize(sizes); i++) {
		button_init(&button, sizes[i].title);
		view_layout(&button.base);
		assert(!HAS_MAC_FONTS || (is_close(button.base.width, sizes[i].width, 1.1f) && button.base.height == 24));
		assert(button.base.width > 24 && button.base.height >= 24);
		button_deinit(&button);
	}

	// 占据 (100, 100) 到 (200, 140)。
	button_init(&button, "Button");
	button_set_action(&button, count_click, &clicks, NULL);
	button.base.sizing_rule_horizontal = button.base.sizing_rule_vertical = SIZING_RULE_FIXED;
	button.base.width = 100;
	button.base.height = 40;
	view_add_subview(&root, &button.base);
	view_layout(&root);

	// 按下时变化，松开后才算点击。单纯移动不需要重绘。
	assert(!send_mouse(&root, SDL_EVENT_MOUSE_MOTION, 150, 120));
	assert(send_mouse(&root, SDL_EVENT_MOUSE_BUTTON_DOWN, 150, 120) && button.pressed && clicks == 0);
	assert(!send_mouse(&root, SDL_EVENT_MOUSE_MOTION, 151, 120));
	assert(send_mouse(&root, SDL_EVENT_MOUSE_BUTTON_UP, 151, 120) && !button.pressed && clicks == 1);

	// 以下结果与 NSButton 一致：移出 1pt 就不算，拖回来仍然有效。
	const SDL_FPoint inside = {150, 120}, outside = {150, 60};
	assert(press_and_release(&root, &clicks, inside, &outside, 1) == 0);
	assert(press_and_release(&root, &clicks, inside, (SDL_FPoint[]){outside, inside}, 2) == 1);
	assert(press_and_release(&root, &clicks, inside, (SDL_FPoint[]){{150, 141}}, 1) == 0);
	assert(press_and_release(&root, &clicks, inside, (SDL_FPoint[]){{199.5f, 120}}, 1) == 1);
	assert(press_and_release(&root, &clicks, outside, &inside, 1) == 0); // 从外面按住再拖进来
	send_mouse(&root, SDL_EVENT_MOUSE_BUTTON_DOWN, 150, 120);
	assert(send_mouse(&root, SDL_EVENT_MOUSE_MOTION, 150, 60) && !button.pressed && button.tracking);
	assert(send_mouse(&root, SDL_EVENT_MOUSE_MOTION, 150, 120) && button.pressed);
	send_mouse(&root, SDL_EVENT_MOUSE_BUTTON_UP, 150, 120);

	// 没有收到松开的事件时，下一次移动会结束按下。
	clicks = 0;
	send_mouse(&root, SDL_EVENT_MOUSE_BUTTON_DOWN, 150, 120);
	SDL_Event event = {.motion = {.type = SDL_EVENT_MOUSE_MOTION, .x = 150, .y = 120}};
	assert(view_handle_event(&root, &event) && !button.pressed);
	send_mouse(&root, SDL_EVENT_MOUSE_BUTTON_UP, 150, 120);
	assert(clicks == 0);

	// 右键不算点击。
	event = (SDL_Event){.button = {.type = SDL_EVENT_MOUSE_BUTTON_DOWN, .button = SDL_BUTTON_RIGHT, .x = 150, .y = 120}};
	assert(!view_handle_event(&root, &event) && !button.pressed);

	// 关闭、隐藏后不响应。按住时关闭也会取消。
	button.enabled = false;
	assert(press_and_release(&root, &clicks, inside, NULL, 0) == 0);
	button.enabled = true;
	button.base.hidden = true;
	assert(press_and_release(&root, &clicks, inside, NULL, 0) == 0);
	button.base.hidden = false;
	// 与 NSView 相同，完全透明时仍然响应。
	button.base.opacity = 0;
	assert(press_and_release(&root, &clicks, inside, NULL, 0) == 1);
	button.base.opacity = 1;
	clicks = 0;
	send_mouse(&root, SDL_EVENT_MOUSE_BUTTON_DOWN, 150, 120);
	button.enabled = false;
	send_mouse(&root, SDL_EVENT_MOUSE_BUTTON_UP, 150, 120);
	button.enabled = true;
	assert(clicks == 0 && !button.pressed && press_and_release(&root, &clicks, inside, NULL, 0) == 1);

	// 顺时针转 90 度后占据 (130, 70) 到 (170, 170)。
	button.base.transform.rotation = 90;
	assert(press_and_release(&root, &clicks, (SDL_FPoint){150, 75}, NULL, 0) == 1);
	assert(press_and_release(&root, &clicks, (SDL_FPoint){105, 120}, NULL, 0) == 0);
	button.base.transform.rotation = 0;

	// 按钮里的按钮只触发里面的。
	int inner_clicks = 0;
	Button inner;
	button_init(&inner, "x");
	button_set_action(&inner, count_click, &inner_clicks, NULL);
	view_add_subview(&button.base, &inner.base);
	view_layout(&root);
	clicks = 0;
	SDL_FPoint center = {inner.base.x + inner.base.width / 2, inner.base.y + inner.base.height / 2};
	press_and_release(&root, &clicks, center, NULL, 0);
	assert(inner_clicks == 1 && clicks == 0);
	inner.enabled = false; // 关闭后仍然挡住外面的按钮
	press_and_release(&root, &clicks, center, NULL, 0);
	assert(inner_clicks == 1 && clicks == 0);

	button_deinit(&inner);
	button_deinit(&button);
	printf("PASS: %s\n", __func__);
}

static void SDLCALL remove_button(Button *button, void *context) {
	++*(int *)context;
	view_remove_from_superview(button_as_view(button));
}

static void test_button_in_scroll(void) {
	// 可见 100 × 100，每个按钮高 100，滚动条显示在按钮上面。
	int clicks[3] = {0};
	View root;
	ScrollView scroll;
	Button buttons[3];
	init_box(&root, 300, 300);
	scroll_view_init(&scroll);
	scroll.bar_style = SCROLL_BAR_OVERLAY;
	scroll.base.sizing_rule_horizontal = scroll.base.sizing_rule_vertical = SIZING_RULE_FIXED;
	scroll.base.width = scroll.base.height = 100;
	view_add_subview(&root, &scroll.base);
	for (int i = 0; i < 3; i++) {
		button_init(&buttons[i], "Row");
		button_set_action(&buttons[i], count_click, &clicks[i], NULL);
		buttons[i].base.sizing_rule_horizontal = buttons[i].base.sizing_rule_vertical = SIZING_RULE_FIXED;
		buttons[i].base.width = buttons[i].base.height = 100;
		view_add_subview(&scroll.base, &buttons[i].base);
	}
	view_layout(&root);

	press_and_release(&root, clicks, (SDL_FPoint){50, 50}, NULL, 0);
	scroll_view_scroll_to(&scroll, 0, 150);
	press_and_release(&root, clicks, (SDL_FPoint){50, 40}, NULL, 0);
	press_and_release(&root, clicks, (SDL_FPoint){50, 60}, NULL, 0);
	press_and_release(&root, clicks, (SDL_FPoint){50, 120}, NULL, 0); // 被裁剪掉的部分
	assert(clicks[0] == 1 && clicks[1] == 1 && clicks[2] == 1);

	// 滚动条看不见时可以点到下面的按钮，显示时由滚动条响应。
	scroll.bar_alpha = 0;
	press_and_release(&root, clicks, (SDL_FPoint){95, 60}, NULL, 0);
	assert(clicks[2] == 2);
	scroll.bar_alpha = 1;
	send_mouse(&root, SDL_EVENT_MOUSE_MOTION, 95, 60);
	assert(scroll.y.hovered);
	send_mouse(&root, SDL_EVENT_MOUSE_BUTTON_DOWN, 95, 60);
	assert(scroll.y.dragging && !buttons[2].tracking);
	send_mouse(&root, SDL_EVENT_MOUSE_MOTION, 50, 60);
	send_mouse(&root, SDL_EVENT_MOUSE_BUTTON_UP, 50, 60);
	assert(clicks[2] == 2 && !scroll.y.dragging);
	// 反过来，按住按钮经过滚动条时，滚动条不变宽。
	scroll_view_scroll_to(&scroll, 0, 200);
	send_mouse(&root, SDL_EVENT_MOUSE_BUTTON_DOWN, 50, 60);
	scroll.bar_alpha = 1;
	send_mouse(&root, SDL_EVENT_MOUSE_MOTION, 95, 60);
	assert(!scroll.y.hovered);
	send_mouse(&root, SDL_EVENT_MOUSE_BUTTON_UP, 95, 60); // 仍在按钮的范围以内，与 NSButton 和 UIControl 相同，算作点击
	send_mouse(&root, SDL_EVENT_MOUSE_MOTION, 95, 60);
	assert(scroll.y.hovered && clicks[2] == 3);

	// 按住时内容滚走了，松开不算点击。
	scroll_view_scroll_to(&scroll, 0, 0);
	send_mouse(&root, SDL_EVENT_MOUSE_BUTTON_DOWN, 50, 50);
	scroll_view_scroll_to(&scroll, 0, 100);
	send_mouse(&root, SDL_EVENT_MOUSE_BUTTON_UP, 50, 50);
	assert(clicks[0] == 1 && clicks[1] == 1);

	// 回调里可以移除并释放按钮自己。
	int removed = 0;
	Button *temporary = button_create("Remove");
	assert(temporary);
	button_set_action(temporary, remove_button, &removed, NULL);
	view_add_subview(&root, &temporary->base);
	view_release(&temporary->base);
	view_layout(&root);
	press_and_release(&root, &removed, (SDL_FPoint){temporary->base.x + 5, temporary->base.y + 5}, NULL, 0);
	assert(removed == 1 && root.last_child == &scroll.base);
	for (int i = 0; i < 3; i++) button_deinit(&buttons[i]);
	printf("PASS: %s\n", __func__);
}

static void test_button_draw(void) {
	// 只有图标的按钮，图标代替文字显示在正中。
	Renderer r = {0};
	Button button;
	View icon;
	button_init(&button, NULL);
	init_box(&icon, 16, 16);
	icon.background = background_color((SDL_Color){255, 0, 0, 255});
	view_add_subview(&button.base, &icon);
	view_layout(&button.base);
	assert(button.base.width == 40 && button.base.height == 24 && icon.x == 12 && icon.y == 4);
	bool ok = view_prepare_draw(&button.base, &r);
	assert(ok && r.view_count == 2 && is_close(r.views[0].color[3], 0.078f, 0.001f));

	// 按下时在背景和图标之间加一层，大小和圆角与按钮相同。
	send_mouse(&button.base, SDL_EVENT_MOUSE_BUTTON_DOWN, 5, 5);
	ok = view_prepare_draw(&button.base, &r);
	assert(ok && r.view_count == 3 && is_close(r.views[1].color[3], 0.098f, 0.001f) && r.views[2].color[0] == 1);
	assert(!SDL_memcmp(r.views[0].rect, r.views[1].rect, sizeof r.views[0].rect));
	assert(!SDL_memcmp(r.views[0].corner_radius, r.views[1].corner_radius, sizeof r.views[0].corner_radius));
	send_mouse(&button.base, SDL_EVENT_MOUSE_BUTTON_UP, 5, 5);
	ok = view_prepare_draw(&button.base, &r);
	assert(ok && r.view_count == 2);

	// 关闭后整体变淡，图标更淡，用户设置的透明度不变。
	button.enabled = false;
	ok = view_prepare_draw(&button.base, &r);
	assert(ok && r.view_count == 2 && r.list.group_count == 1 && r.list.groups[0].opacity == 0.5f);
	assert(r.views[0].opacity == 1 && r.views[1].opacity == 0.6f);
	assert(button.base.opacity == 1 && icon.opacity == 1);
	button_deinit(&button);
	renderer_deinit(&r);
	printf("PASS: %s\n", __func__);
}

static bool send_key(View *root, SDL_Keycode key, SDL_Keymod mod, bool repeat) {
	drain_display(root);
	SDL_Event event = {.key = {.type = SDL_EVENT_KEY_DOWN, .key = key, .mod = mod, .repeat = repeat, .down = true}};
	return view_handle_event(root, &event);
}

static void test_focus_order(void) {
	// A、分组（B、关闭的 C）、D。
	View root, group;
	Button buttons[4];
	char *titles[] = {"A", "B", "C", "D"};
	init_box(&root, 400, 100);
	root.axis = AXIS_HORIZONTAL;
	view_init(&group);
	for (int i = 0; i < 4; i++) {
		button_init(&buttons[i], titles[i]);
		assert(buttons[i].base.focus_rule == FOCUS_SYSTEM);
		buttons[i].base.focus_rule = FOCUS_ALWAYS;
	}
	View *a = &buttons[0].base, *b = &buttons[1].base, *c = &buttons[2].base, *d = &buttons[3].base;
	view_add_subview(&root, a);
	view_add_subview(&root, &group);
	view_add_subview(&group, b);
	view_add_subview(&group, c);
	view_add_subview(&root, d);
	buttons[2].enabled = false;
	view_layout(&root);

	// 以下顺序与 NSWindow 一致：跳过关闭的按钮，到头后循环。
	assert(!view_get_first_responder(&root));
	assert(send_key(&root, SDLK_TAB, 0, false) && view_get_first_responder(&root) == a);
	View *forward[] = {b, d, a, b}, *backward[] = {a, d, b};
	for (size_t i = 0; i < SDL_arraysize(forward); i++) {
		send_key(&root, SDLK_TAB, 0, false);
		assert(view_get_first_responder(&root) == forward[i]);
	}
	for (size_t i = 0; i < SDL_arraysize(backward); i++) {
		send_key(&root, SDLK_TAB, SDL_KMOD_LSHIFT, false);
		assert(view_get_first_responder(&root) == backward[i]);
	}
	assert(!send_key(&root, SDLK_TAB, SDL_KMOD_LCTRL, false) && view_get_first_responder(&root) == b);

	// 焦点所在的按钮关闭或隐藏后不再接收按键，从它的位置继续切换。
	buttons[1].enabled = false;
	assert(!view_get_first_responder(&root) && send_key(&root, SDLK_TAB, 0, false) && view_get_first_responder(&root) == d);
	buttons[1].enabled = true;
	view_become_first_responder(b);
	group.opacity = 0;
	assert(view_get_first_responder(&root) == b); // 完全透明时仍然接收
	group.opacity = 1;
	group.hidden = true;
	assert(!view_get_first_responder(&root) && send_key(&root, SDLK_TAB, SDL_KMOD_LSHIFT, false) && view_get_first_responder(&root) == a);
	group.hidden = false;

	// 点击不改变焦点。
	send_mouse(&root, SDL_EVENT_MOUSE_BUTTON_DOWN, d->x + 5, d->y + 5);
	send_mouse(&root, SDL_EVENT_MOUSE_BUTTON_UP, d->x + 5, d->y + 5);
	assert(view_get_first_responder(&root) == a);
	assert(view_end_editing(&root) && !view_get_first_responder(&root) && !view_end_editing(&root));
	assert(send_key(&root, SDLK_TAB, SDL_KMOD_LSHIFT, false) && view_get_first_responder(&root) == d); // 没有焦点时从末尾开始

	// 默认跟随系统的“键盘导航”设置。
	view_end_editing(&root);
	for (int i = 0; i < 4; i++) buttons[i].base.focus_rule = FOCUS_SYSTEM;
	bool enabled = focus_get_preferences(false).keyboard_navigation;
	send_key(&root, SDLK_TAB, 0, false);
	assert((view_get_first_responder(&root) != NULL) == enabled);
	for (int i = 0; i < 4; i++) button_deinit(&buttons[i]);
	printf("PASS: %s\n", __func__);
}

static void test_button_keys(void) {
	int clicks = 0, defaults = 0;
	View root;
	Button button, confirm;
	init_box(&root, 300, 100);
	button_init(&button, "Button");
	button_init(&confirm, "OK");
	button_set_action(&button, count_click, &clicks, NULL);
	button_set_action(&confirm, count_click, &defaults, NULL);
	confirm.shortcut = SDLK_RETURN;
	button.base.focus_rule = FOCUS_ALWAYS;
	view_add_subview(&root, &button.base);
	view_add_subview(&root, &confirm.base);
	view_layout(&root);

	// 没有焦点时空格无效。回车只触发默认按钮，与焦点无关。
	assert(!send_key(&root, SDLK_SPACE, 0, false) && clicks == 0);
	view_become_first_responder(&button.base);
	assert(send_key(&root, SDLK_SPACE, 0, false) && clicks == 1 && defaults == 0);
	assert(send_key(&root, SDLK_RETURN, 0, false) && clicks == 1 && defaults == 1);
	assert(send_key(&root, SDLK_KP_ENTER, 0, false) && clicks == 1 && defaults == 2);
	assert(!send_key(&root, SDLK_SPACE, SDL_KMOD_LGUI, false) && !send_key(&root, SDLK_RETURN, SDL_KMOD_LCTRL, false));
	assert(send_key(&root, SDLK_SPACE, SDL_KMOD_LSHIFT, false) && clicks == 2);

	// 显示为按下 0.1 秒，期间不需要逐帧更新。按住不放时，显示完才触发下一次。
	Uint64 end = button.flash_end;
	assert(!send_key(&root, SDLK_SPACE, 0, true) && clicks == 2 && button.flash_end == end);
	assert(!update_ns(&root, end - SDL_MS_TO_NS(50)) && next_update == SDL_min(end, confirm.flash_end));
	assert(update_ns(&root, end) && !button.flash_end && next_update == VIEW_UPDATE_NEVER);
	assert(send_key(&root, SDLK_SPACE, 0, true) && clicks == 3);

	// 关闭或隐藏后不响应。
	button.enabled = false;
	assert(!send_key(&root, SDLK_SPACE, 0, false) && clicks == 3);
	confirm.base.transform.scale_x = 0;
	assert(!send_key(&root, SDLK_RETURN, 0, false) && defaults == 2);

	// 回调里可以释放按钮自己。
	int removed = 0;
	Button *temporary = button_create("Remove");
	assert(temporary);
	button_set_action(temporary, remove_button, &removed, NULL);
	temporary->shortcut = SDLK_ESCAPE;
	view_add_subview(&root, &temporary->base);
	view_release(&temporary->base);
	view_layout(&root);
	assert(send_key(&root, SDLK_ESCAPE, 0, false) && removed == 1 && root.last_child == &confirm.base);
	button_deinit(&button);
	button_deinit(&confirm);
	printf("PASS: %s\n", __func__);
}

static void test_focus_ring(void) {
	Renderer r = {0};
	Button button;
	button_init(&button, NULL);
	button.base.focus_rule = FOCUS_ALWAYS;
	button.base.clip_to_bounds = true; // 焦点框在边缘之外，不能被自身裁剪
	view_layout(&button.base);
	bool ok = view_prepare_draw(&button.base, &r);
	assert(ok && r.view_count == 1);
	view_become_first_responder(&button.base);
	ok = view_prepare_draw(&button.base, &r);
	assert(ok && r.view_count == 2);
	// 与系统一致：外扩 3，宽 3.5，圆角同步变大。
	const float *view = r.views[0].rect, *ring = r.views[1].rect;
	assert(ring[0] == view[0] - 3 && ring[1] == view[1] - 3 && ring[2] == view[2] + 6 && ring[3] == view[3] + 6);
	assert(r.views[1].border_width == 3.5f && r.views[1].corner_radius[0] == 9 && r.views[1].color[3] == 0);
	assert(is_close(r.views[1].border_color[3], 0.498f, 0.004f) && !r.list.commands[r.list.command_count - 1].mask);
	// 可以单独隐藏，焦点不受影响。
	button.base.shows_focus_ring = false;
	ok = view_prepare_draw(&button.base, &r);
	assert(ok && r.view_count == 1 && view_get_first_responder(&button.base) == &button.base);
	button.base.shows_focus_ring = true;
	button.enabled = false;
	ok = view_prepare_draw(&button.base, &r);
	assert(ok && r.view_count == 1);
	button_deinit(&button);
	renderer_deinit(&r);
	printf("PASS: %s\n", __func__);
}

static void test_focus_scroll(void) {
	// 外层可见 100，内层位于外层的 300 处，可见 100，内容各高 1000。
	View root, spacer, filler, item;
	ScrollView outer, inner;
	init_box(&root, 200, 200);
	scroll_view_init(&outer);
	scroll_view_init(&inner);
	outer.base.sizing_rule_horizontal = outer.base.sizing_rule_vertical = SIZING_RULE_FIXED;
	inner.base.sizing_rule_horizontal = inner.base.sizing_rule_vertical = SIZING_RULE_FIXED;
	outer.base.width = outer.base.height = inner.base.width = inner.base.height = 100;
	init_box(&spacer, 100, 300);
	init_box(&filler, 100, 500);
	init_box(&item, 100, 20);
	item.focus_rule = FOCUS_ALWAYS;
	View end;
	init_box(&end, 100, 480);
	view_add_subview(&root, &outer.base);
	view_add_subview(&outer.base, &spacer);
	view_add_subview(&outer.base, &inner.base);
	view_add_subview(&inner.base, &filler);
	view_add_subview(&inner.base, &item);
	view_add_subview(&inner.base, &end);
	view_layout(&root);

	// 内层滚到 item 完整露出为止，多留 8。此时它在内层的 72–92，外层再滚到能看见这一段。
	assert(send_key(&root, SDLK_TAB, 0, false) && item.is_first_responder);
	assert(inner.y.animating && inner.y.target == 428 && outer.y.target == 300);
	Uint64 now = SDL_GetTicksNS();
	for (int i = 0; i < 90; i++) update_ns(&root, now + SDL_MS_TO_NS(i * 16));
	assert(inner.y.position == 428 && outer.y.position == 300 && !inner.y.animating);
	// 已经能看见时不滚动。
	view_end_editing(&root);
	view_become_first_responder(&item);
	assert(!inner.y.animating && !outer.y.animating);
	// 在上方看不见时滚回来，靠近顶部。
	scroll_view_scroll_to(&inner, 0, 900);
	view_end_editing(&root);
	view_become_first_responder(&item);
	assert(inner.y.target == 492);
	printf("PASS: %s\n", __func__);
}

// 光标和选中范围，以及内容。
static bool field_is(const TextField *field, const char *text, size_t anchor, size_t caret) {
	bool ok = SDL_strcmp(field->text, text) == 0 && field->length == SDL_strlen(text) &&
		field->anchor == anchor && field->caret == caret;
	if (!ok) SDL_Log("expected \"%s\" %zu %zu, got \"%s\" %zu %zu", text, anchor, caret, field->text, field->anchor, field->caret);
	return ok;
}

static bool type_text(View *root, const char *text) {
	drain_display(root);
	return view_handle_event(root, &(SDL_Event){.text = {.type = SDL_EVENT_TEXT_INPUT, .text = text}});
}

static bool compose(View *root, const char *text, int start, int length) {
	drain_display(root);
	return view_handle_event(root, &(SDL_Event){
		.edit = {.type = SDL_EVENT_TEXT_EDITING, .text = text, .start = start, .length = length}
	});
}

static void click_field(TextField *field, float x, int clicks) {
	SDL_Event event = {.button = {
		.type = SDL_EVENT_MOUSE_BUTTON_DOWN, .button = SDL_BUTTON_LEFT, .clicks = (Uint8)clicks,
		.x = field->base.x + 6 + x, .y = field->base.y + 12
	}};
	view_handle_event(&field->base, &event);
	event.type = SDL_EVENT_MOUSE_BUTTON_UP;
	view_handle_event(&field->base, &event);
}

static float field_x(TextField *field, size_t offset) {
	return text_layout_get_x(field->label.layout, offset);
}

static int change_count, submit_count;

static void SDLCALL count_change(TextField *field) {
	(void)field;
	change_count++;
}

static void SDLCALL count_submit(TextField *field) {
	(void)field;
	submit_count++;
}

#ifdef SDL_PLATFORM_APPLE
enum { TEST_COMMAND = SDL_KMOD_LGUI, TEST_WORD = SDL_KMOD_LALT };
#else
enum { TEST_COMMAND = SDL_KMOD_LCTRL, TEST_WORD = SDL_KMOD_LCTRL };
#endif

static void test_text_field_keys(void) {
	TextField field;
	bool ok = text_field_init(&field, NULL);
	assert(ok);
	View *root = &field.base;
	root->sizing_rule_horizontal = SIZING_RULE_FIXED;
	root->width = 400;
	view_layout(root);
	assert((HAS_MAC_FONTS ? root->height == 24 : root->height >= 24) && *field.text == 0); // 与 NSTextField 一致
	field.on_change = count_change;
	change_count = 0;

	// 没有焦点时不接收文字。
	assert(!type_text(root, "x") && !field.length);
	view_become_first_responder(root);
	assert(type_text(root, "Hello") && field_is(&field, "Hello", 5, 5) && change_count == 1);
	type_text(root, " 世界😀");
	assert(field_is(&field, "Hello 世界😀", 16, 16));

	// 移动和删除按字进行，emoji 和汉字都算一个字。
	const size_t stops[] = {12, 9, 6, 5};
	for (size_t i = 0; i < SDL_arraysize(stops); i++) {
		send_key(root, SDLK_LEFT, 0, false);
		assert(field.caret == stops[i] && field.anchor == stops[i]);
	}
	send_key(root, SDLK_RIGHT, SDL_KMOD_LSHIFT, false);
	send_key(root, SDLK_RIGHT, SDL_KMOD_LSHIFT, false);
	assert(field_is(&field, "Hello 世界😀", 5, 9));
	// 有选中时，左右键移到选中范围的两端。
	send_key(root, SDLK_RIGHT, 0, false);
	assert(field_is(&field, "Hello 世界😀", 9, 9));
	send_key(root, SDLK_DELETE, 0, false);
	send_key(root, SDLK_DELETE, 0, false);
	assert(field_is(&field, "Hello 世", 9, 9));
	send_key(root, SDLK_BACKSPACE, 0, false);
	assert(field_is(&field, "Hello ", 6, 6) && change_count == 5);
	assert(send_key(root, SDLK_DELETE, 0, false) && change_count == 5); // 没有内容可以删除
	send_key(root, SDLK_UP, 0, false);
	assert(field.caret == 0);
	send_key(root, SDLK_DOWN, SDL_KMOD_LSHIFT, false);
	assert(field_is(&field, "Hello ", 0, 6));
	type_text(root, "new"); // 替换选中的内容
	assert(field_is(&field, "new", 3, 3));

	// 按词移动，停下的位置与 NSTextView 一致。
	text_field_set_text(&field, "Hello, big-world foo.bar it's 3.14");
	send_key(root, SDLK_HOME, 0, false);
	const size_t right[] = {5, 10, 16, 24, 29, 34, 34}, left[] = {30, 25, 17, 11, 7, 0, 0};
	for (size_t i = 0; i < SDL_arraysize(right); i++) {
		send_key(root, SDLK_RIGHT, TEST_WORD, false);
		if (field.caret != right[i]) SDL_Log("right %zu: %zu, expected %zu", i, field.caret, right[i]);
		assert(field.caret == right[i]);
	}
	for (size_t i = 0; i < SDL_arraysize(left); i++) {
		send_key(root, SDLK_LEFT, TEST_WORD, false);
		assert(field.caret == left[i]);
	}
	text_field_select(&field, 8, 8);
	send_key(root, SDLK_LEFT, TEST_WORD | SDL_KMOD_LSHIFT, false);
	assert(field.anchor == 8 && field.caret == 7);
	text_field_select(&field, 8, 8);
	send_key(root, SDLK_BACKSPACE, TEST_WORD, false);
	assert(SDL_strcmp(field.text, "Hello, ig-world foo.bar it's 3.14") == 0 && field.caret == 7);

	// 回车之后全选，设置了 on_submit 时先提交，其他情况见 test_text_field_return。
	submit_count = 0;
	assert(send_key(root, SDLK_RETURN, 0, false) && field.anchor == 0 && field.caret == field.length && submit_count == 0);
	field.on_submit = count_submit;
	assert(send_key(root, SDLK_RETURN, 0, false) && submit_count == 1 && field.anchor == 0 && field.caret == field.length);

	field.enabled = false;
	assert(!type_text(root, "x"));
	view_destroy(root);
	assert(SDL_strcmp(field.text, "") == 0);
	font_manager_deinit();
	printf("PASS: %s\n", __func__);
}

static void test_text_field_edit(void) {
	// 使用虚拟的视频驱动，复制粘贴只在测试内部有效，不会改变系统剪贴板。
	bool started = !SDL_WasInit(SDL_INIT_VIDEO);
	if (started) {
		SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "dummy");
		started = SDL_InitSubSystem(SDL_INIT_VIDEO) && SDL_strcmp(SDL_GetCurrentVideoDriver(), "dummy") == 0;
	}
	TextField field;
	text_field_init(&field, "one two");
	View *root = &field.base;
	view_layout(root);
	view_become_first_responder(root);
	assert(field_is(&field, "one two", 0, 7)); // 切换过来时全选

	if (started) {
		text_field_select(&field, 0, 4);
		send_key(root, SDLK_X, TEST_COMMAND, false);
		assert(field_is(&field, "two", 0, 0));
		send_key(root, SDLK_END, 0, false);
		send_key(root, SDLK_V, TEST_COMMAND, false);
		assert(field_is(&field, "twoone ", 7, 7));
		// 换行换成空格，仍然只有一行。
		SDL_SetClipboardText("a\r\nb\tc\n\x01");
		send_key(root, SDLK_A, TEST_COMMAND, false);
		send_key(root, SDLK_V, TEST_COMMAND, false);
		assert(field_is(&field, "a b c ", 6, 6));
		// 撤销和重做，依次恢复到剪切之前。
		const char *steps[] = {"twoone ", "two", "one two"};
		for (int i = 0; i < 3; i++) {
			send_key(root, SDLK_Z, TEST_COMMAND, false);
			assert(SDL_strcmp(field.text, steps[i]) == 0);
		}
		assert(field.anchor == 0 && field.caret == 4); // 选中范围一起恢复
		send_key(root, SDLK_Z, TEST_COMMAND, false);
		assert(SDL_strcmp(field.text, "one two") == 0);
		for (int i = 1; i >= 0; i--) {
			send_key(root, SDLK_Z, TEST_COMMAND | SDL_KMOD_LSHIFT, false);
			assert(SDL_strcmp(field.text, steps[i]) == 0);
		}
	}

	// 连续输入合并为一步，移动光标后重新开始。改变之后不能再重做。
	text_field_set_text(&field, "");
	type_text(root, "a");
	type_text(root, "b");
	send_key(root, SDLK_LEFT, 0, false);
	type_text(root, "c");
	assert(field_is(&field, "acb", 2, 2));
	send_key(root, SDLK_Z, TEST_COMMAND, false);
	assert(field_is(&field, "ab", 1, 1));
	send_key(root, SDLK_Z, TEST_COMMAND, false);
	assert(field_is(&field, "", 0, 0));
	send_key(root, SDLK_Z, TEST_COMMAND | SDL_KMOD_LSHIFT, false);
	type_text(root, "z");
	send_key(root, SDLK_Z, TEST_COMMAND | SDL_KMOD_LSHIFT, false);
	assert(field_is(&field, "azb", 2, 2));
	// 记录的数量有上限。
	for (int i = 0; i < 300; i++) {
		type_text(root, "x");
		send_key(root, SDLK_LEFT, 0, false);
	}
	for (int i = 0; i < 300; i++) send_key(root, SDLK_Z, TEST_COMMAND, false);
	assert(field.length == 3 + 200);

	view_destroy(root);
	font_manager_deinit();
	if (started) SDL_QuitSubSystem(SDL_INIT_VIDEO);
	SDL_ResetHint(SDL_HINT_VIDEO_DRIVER);
	printf("PASS: %s\n", __func__);
}

static void test_text_field_composition(void) {
	TextField field;
	text_field_init(&field, "你界");
	field.on_change = count_change;
	View *root = &field.base;
	view_layout(root);
	view_become_first_responder(root);
	text_field_select(&field, 3, 3);
	change_count = 0;

	// 组字的内容直接显示，正在选字的部分单独标出，确定之前不通知。
	assert(compose(root, "ni hao", 3, 3));
	assert(field_is(&field, "你ni hao界", 9, 9) && field.mark_start == 3 && field.mark_length == 6);
	assert(field.clause_start == 6 && field.clause_length == 3 && change_count == 0);
	compose(root, "拟好", 2, 0);
	assert(field_is(&field, "你拟好界", 9, 9) && field.mark_length == 6 && !field.clause_length);
	// 组字时的回车、方向键和空格由输入法处理。
	const SDL_Keycode ignored[] = {SDLK_RETURN, SDLK_BACKSPACE, SDLK_LEFT, SDLK_SPACE, SDLK_TAB};
	for (size_t i = 0; i < SDL_arraysize(ignored); i++) assert(!send_key(root, ignored[i], 0, false));
	assert(root->is_first_responder && field_is(&field, "你拟好界", 9, 9));
	compose(root, "", 0, 0);
	assert(field_is(&field, "你界", 3, 3) && !field.mark_length && change_count == 0);
	type_text(root, "好世");
	assert(field_is(&field, "你好世界", 9, 9) && change_count == 1);

	// 直接确定，算作一步撤销，选中的内容被替换。
	text_field_select(&field, 0, 6);
	compose(root, "da", -1, -1);
	assert(field_is(&field, "da世界", 2, 2));
	type_text(root, "大");
	assert(field_is(&field, "大世界", 3, 3) && !field.mark_length && change_count == 2);
	send_key(root, SDLK_Z, TEST_COMMAND, false);
	assert(field_is(&field, "你好世界", 0, 6));
	// 取消组字不留下撤销记录。
	text_field_select(&field, 12, 12);
	compose(root, "a", 1, 0);
	compose(root, "", 0, 0);
	send_key(root, SDLK_Z, TEST_COMMAND, false);
	assert(SDL_strcmp(field.text, "你界") == 0);
	// 离开输入框时保留已经显示的内容。
	send_key(root, SDLK_END, 0, false);
	compose(root, "x", 1, 0);
	view_end_editing(root);
	assert(SDL_strcmp(field.text, "你界x") == 0 && !field.mark_length);
	view_destroy(root);
	font_manager_deinit();
	printf("PASS: %s\n", __func__);
}

static void test_text_field_pointer(void) {
	TextField field;
	const char *content = has_dictionary() ? "Hello, 世界 world" : "Hello, abcdef world"; // 中间的词都是 6 个字节
	text_field_init(&field, content);
	View *root = &field.base;
	root->sizing_rule_horizontal = SIZING_RULE_FIXED;
	root->width = 300;
	view_layout(root);

	// 点击后获得焦点，光标停在最近的位置。
	click_field(&field, 0, 1);
	assert(root->is_first_responder && field_is(&field, content, 0, 0));
	click_field(&field, field_x(&field, 10) + 1, 1);
	assert(field.caret == 10 && field.anchor == 10);
	click_field(&field, 280, 1);
	assert(field.caret == 19);
	// 双击选中一个词或一个标点，三击全选。
	click_field(&field, field_x(&field, 3), 2);
	assert(field.anchor == 0 && field.caret == 5);
	click_field(&field, field_x(&field, 5) + 0.5f, 2);
	assert(field.anchor == 5 && field.caret == 6);
	click_field(&field, field_x(&field, 10) + 1, 2);
	assert(field.anchor == 7 && field.caret == 13);
	click_field(&field, 280, 2);
	assert(field.anchor == 14 && field.caret == 19);
	click_field(&field, 10, 3);
	assert(field.anchor == 0 && field.caret == 19);

	// 拖动选择，双击后拖动按词扩大，向左时仍包括最初的词。
	float x = root->x + 6, y = root->y + 12;
	send_mouse(root, SDL_EVENT_MOUSE_BUTTON_DOWN, x + field_x(&field, 2), y);
	send_mouse(root, SDL_EVENT_MOUSE_MOTION, x + field_x(&field, 10), y + 50);
	assert(field.anchor == 2 && field.caret == 10);
	send_mouse(root, SDL_EVENT_MOUSE_BUTTON_UP, x, y);
	assert(!field.selecting);
	SDL_Event event = {.button = {
		.type = SDL_EVENT_MOUSE_BUTTON_DOWN, .button = SDL_BUTTON_LEFT, .clicks = 2, .x = x + field_x(&field, 9), .y = y
	}};
	view_handle_event(root, &event);
	event = (SDL_Event){.motion = {.type = SDL_EVENT_MOUSE_MOTION, .state = SDL_BUTTON_LMASK, .y = y}};
	event.motion.x = x + field_x(&field, 16);
	view_handle_event(root, &event);
	assert(field.anchor == 7 && field.caret == 19);
	event.motion.x = x + field_x(&field, 2);
	view_handle_event(root, &event);
	assert(field.anchor == 13 && field.caret == 0);
	send_mouse(root, SDL_EVENT_MOUSE_BUTTON_UP, x, y);

	// 内容超出时滚动，光标始终可见。离开后从头显示。
	root->width = 100;
	send_key(root, SDLK_END, 0, false);
	float width = text_layout_get_width(field.label.layout);
	assert(is_close(field.scroll, width - 88, 0.01f) && is_close(field_x(&field, field.caret), width, 0.01f));
	send_key(root, SDLK_HOME, 0, false);
	assert(field.scroll == 0);
	// 按住并拖到右侧之外，逐字选到末尾。
	send_mouse(root, SDL_EVENT_MOUSE_BUTTON_DOWN, x + 1, y);
	send_mouse(root, SDL_EVENT_MOUSE_MOTION, x + 500, y);
	Uint64 now = SDL_GetTicksNS();
	for (int i = 0; i < 60; i++) update_ns(root, now + SDL_MS_TO_NS(i * 31));
	assert(field.anchor == 0 && field.caret == 19 && field.scroll > 0);
	send_mouse(root, SDL_EVENT_MOUSE_BUTTON_UP, x + 500, y);
	view_end_editing(root);
	assert(field.scroll == 0);

	// 关闭后不响应点击。
	field.enabled = false;
	click_field(&field, 10, 1);
	assert(!root->is_first_responder);
	view_destroy(root);
	font_manager_deinit();
	printf("PASS: %s\n", __func__);
}

static void test_text_field_caret(void) {
	Renderer r = {0};
	TextField field;
	text_field_init(&field, NULL);
	View *root = &field.base;
	view_layout(root);
	// 没有焦点：背景和边框。边框在边缘之外 1。
	bool ok = view_prepare_draw(root, &r);
	assert(ok && r.view_count == 2 && r.views[1].rect[0] == root->x - 1 && r.views[1].border_width == 1);
	view_become_first_responder(root);
	ok = view_prepare_draw(root, &r);
	// 有焦点：多出光标和焦点框，光标宽 2，以输入的位置为中心。
	assert(ok && r.view_count == 4 && r.views[2].rect[2] == 2 && r.views[2].rect[0] == root->x + 6 - 1);
	assert((!HAS_MAC_FONTS || r.views[2].rect[3] == 16) && r.text_input.wanted && r.text_input.area.x == root->x + 6);

	// 闪烁：显示和隐藏时一直休眠，淡入淡出时逐帧更新。
	Uint64 start = field.blink_start;
	const struct { int ms; float alpha; int next; } steps[] = {
		{0, 1, 463}, {400, 1, 463}, {538, 0.5f, 538}, {700, 0, 813}, {888, 0.5f, 888}, {970, 1, 1000}, {1700, 0, 1813}
	};
	for (size_t i = 0; i < SDL_arraysize(steps); i++) {
		Uint64 now = start + SDL_MS_TO_NS(steps[i].ms);
		update_ns(root, now);
		assert(is_close(field.caret_alpha, steps[i].alpha, 0.01f) && next_update == start + SDL_MS_TO_NS(steps[i].next));
	}
	ok = view_prepare_draw(root, &r);
	assert(ok && r.view_count == 3); // 隐藏时不绘制
	send_key(root, SDLK_LEFT, 0, false);
	assert(field.caret_alpha == 1); // 操作后立即显示
	view_end_editing(root);
	update_ns(root, start);
	ok = view_prepare_draw(root, &r);
	assert(ok && next_update == VIEW_UPDATE_NEVER && !r.text_input.wanted);
	view_destroy(root);
	renderer_deinit(&r);
	font_manager_deinit();
	printf("PASS: %s\n", __func__);
}

// 第 index 段的文字和设置的属性。
static bool run_is(const AttributedText *text, int index, const char *expected, Uint32 attributes) {
	int count;
	const TextStyleRun *runs = attributed_text_get_runs(text, &count);
	if (index >= count) return false;
	const char *string = attributed_text_get_string(text);
	size_t end = index + 1 < count ? runs[index + 1].start : SDL_strlen(string);
	return end - runs[index].start == SDL_strlen(expected) && runs[index].style.attributes == attributes &&
		SDL_memcmp(string + runs[index].start, expected, end - runs[index].start) == 0;
}

static void test_attributed_text(void) {
	AttributedText *text = attributed_text_create("合计 128 元");
	int count;
	assert(text && run_is(text, 0, "合计 128 元", 0));
	Uint32 version = attributed_text_get_version(text);
	const SDL_Color red = {255, 0, 0, 255};
	StringRange number = attributed_text_find(text, "128");
	bool ok = attributed_text_add(text, number, (TextStyle){TEXT_WEIGHT | TEXT_COLOR, .weight = FONT_WEIGHT_BOLD, .color = red});
	assert(ok && number.start == 7 && number.length == 3 && attributed_text_get_version(text) != version);
	assert(run_is(text, 0, "合计 ", 0) && run_is(text, 1, "128", TEXT_WEIGHT | TEXT_COLOR) && run_is(text, 2, " 元", 0));
	// 重叠的部分合并，后设置的优先。范围落在字符中间时扩大到完整的字符，超出末尾的忽略。
	ok = attributed_text_add(text, (StringRange){9, 3}, (TextStyle){TEXT_COLOR | TEXT_UNDERLINE, .underline = TEXT_LINE_SINGLE});
	assert(ok && run_is(text, 1, "12", TEXT_WEIGHT | TEXT_COLOR) && run_is(text, 2, "8", TEXT_WEIGHT | TEXT_COLOR | TEXT_UNDERLINE));
	assert(run_is(text, 3, " 元", TEXT_COLOR | TEXT_UNDERLINE));
	const TextStyleRun *runs = attributed_text_get_runs(text, &count);
	assert(count == 4 && runs[1].style.color.r == 255 && runs[2].style.color.r == 0 && runs[2].style.weight == FONT_WEIGHT_BOLD);
	version = attributed_text_get_version(text);
	ok = attributed_text_add(text, attributed_text_find(text, "没有"), (TextStyle){.attributes = TEXT_COLOR}) &&
		attributed_text_add(text, (StringRange){1000, 5}, (TextStyle){.attributes = TEXT_COLOR});
	assert(ok && attributed_text_get_version(text) == version);
	ok = attributed_text_add(text, STRING_RANGE_ALL, (TextStyle){TEXT_SIZE, .size = 20});
	runs = attributed_text_get_runs(text, &count);
	assert(ok && count == 4 && runs[0].style.size == 20 && runs[3].style.size == 20);

	// 链接复制一份，图片共用。
	char link[] = "https://a.b";
	StringRange range = attributed_text_append(text, "链接", (TextStyle){TEXT_LINK, .link = link});
	SDL_memset(link, 'x', sizeof link - 1);
	SDL_Surface *surface = SDL_CreateSurface(4, 4, SDL_PIXELFORMAT_RGBA32);
	StringRange image = attributed_text_append_attachment(text, (TextAttachment){.image = surface, .width = 30, .height = 40}, (TextStyle){0});
	SDL_DestroySurface(surface);
	runs = attributed_text_get_runs(text, &count);
	assert(range.length == 6 && image.length == 3 && count == 6 && runs[5].attachment.image->w == 4);
	assert(SDL_strcmp(runs[4].style.link, "https://a.b") == 0);
	attributed_text_destroy(text);
	attributed_text_destroy(NULL);
	printf("PASS: %s\n", __func__);
}

static void test_markdown(void) {
	AttributedText *text = attributed_text_create_markdown(
		"普通 **粗 *粗斜* 体** *斜*~~删~~`a*b*`[链接 **粗**](https://a.b)"
	);
	assert(text && SDL_strcmp(attributed_text_get_string(text), "普通 粗 粗斜 体 斜删a*b*链接 粗") == 0);
	const struct { const char *string; Uint32 attributes; } runs[] = {
		{"普通 ", 0}, {"粗 ", TEXT_WEIGHT}, {"粗斜", TEXT_WEIGHT | TEXT_ITALIC}, {" 体", TEXT_WEIGHT}, {" ", 0}, {"斜", TEXT_ITALIC},
		{"删", TEXT_STRIKETHROUGH}, {"a*b*", TEXT_MONOSPACED}, {"链接 ", TEXT_LINK}, {"粗", TEXT_LINK | TEXT_WEIGHT}
	};
	for (size_t i = 0; i < SDL_arraysize(runs); i++) assert(run_is(text, (int)i, runs[i].string, runs[i].attributes));
	attributed_text_destroy(text);
	// 不成对的符号、乘号和单词中的下划线保持原样，反斜杠表示符号本身。
	const char *plain[][2] = {
		{"2 * 3 * 4", "2 * 3 * 4"}, {"snake_case_name", "snake_case_name"}, {"**没有结束", "**没有结束"},
		{"\\*星号\\* \\\\", "*星号* \\"}, {"[括号] (x)", "[括号] (x)"}, {"****", "****"}, {"", ""}
	};
	for (size_t i = 0; i < SDL_arraysize(plain); i++) {
		int count;
		text = attributed_text_create_markdown(plain[i][0]);
		assert(text && SDL_strcmp(attributed_text_get_string(text), plain[i][1]) == 0);
		const TextStyleRun *list = attributed_text_get_runs(text, &count);
		for (int j = 0; j < count; j++) assert(!list[j].style.attributes);
		attributed_text_destroy(text);
	}
	printf("PASS: %s\n", __func__);
}

static void wrap_attributed(AttributedLabel *label, float width) {
	label->base.view_class->fitting_size(&label->base, width, FLT_MAX);
}

static void test_attributed_label(void) {
	Label plain;
	AttributedLabel label;
	label_init(&plain, "Hello 你好");
	attributed_label_init(&label, NULL);
	AttributedText *text = attributed_text_create("Hello 你好");
	label.text = text;
	view_layout(&plain.base);
	view_layout(&label.base);
	assert(label.base.width == plain.base.width && label.base.height == plain.base.height); // 没有样式时完全相同
	// 只改颜色不影响大小，改字体后重新测量。
	attributed_text_add(text, (StringRange){0, 5}, (TextStyle){TEXT_COLOR, .color = {255, 0, 0, 255}});
	view_layout(&label.base);
	assert(is_close(label.base.width, plain.base.width, 1) && label.base.height == plain.base.height);
	attributed_text_add(text, (StringRange){0, 5}, (TextStyle){TEXT_SIZE, .size = 32});
	view_layout(&label.base);
	float ascent = label.lines[0].ascent;
	assert(label.base.width > plain.base.width * 1.3f && ascent == TTF_GetFontAscent(font_manager_get_font(32, FONT_WEIGHT_REGULAR)));
	// 整行都是小字时，行高也变小，不受 Label 默认字体的影响。
	attributed_text_add(text, STRING_RANGE_ALL, (TextStyle){TEXT_SIZE, .size = 9});
	view_layout(&label.base);
	assert(label.base.height < plain.base.height);
	// 上标超出一行的高度时，行高随之增加。
	attributed_text_add(text, (StringRange){0, 1}, (TextStyle){TEXT_BASELINE_OFFSET, .baseline_offset = 10});
	view_layout(&label.base);
	assert(label.lines[0].ascent == TTF_GetFontAscent(font_manager_get_font(9, FONT_WEIGHT_REGULAR)) + 10);
	attributed_text_destroy(text);

	// 图片参与排版，像一个字一样换行。
	SDL_Surface *surface = SDL_CreateSurface(8, 8, SDL_PIXELFORMAT_RGBA32);
	text = attributed_text_create("ab");
	attributed_text_append_attachment(text, (TextAttachment){.image = surface, .width = 50, .height = 60},
		(TextStyle){TEXT_BASELINE_OFFSET, .baseline_offset = -10});
	SDL_DestroySurface(surface);
	label.text = text;
	wrap_attributed(&label, 1000);
	assert(label.line_nums == 1 && label.lines[0].ascent == 50 && label.text_height == 60);
	int count;
	const TextRun *runs = text_layout_get_runs(label.layout, &label.lines[0], &count);
	assert(count == 2 && !runs[1].is_emoji && runs[1].style->run.attachment.image);
	wrap_attributed(&label, 55);
	assert(label.line_nums == 2 && label.lines[1].start_index == 2);
	attributed_text_destroy(text);

	// 段落：缩进占用宽度，对齐和间距只作用于所在的段落。
	text = attributed_text_create("一二三四五六\n七八\n九");
	attributed_text_set_paragraph(text, attributed_text_find(text, "三"), (ParagraphStyle){
		.first_line_indent = 32, .indent = 16, .tail_indent = 8, .line_spacing = 5, .spacing = 20
	});
	attributed_text_set_paragraph(text, attributed_text_find(text, "七八"), (ParagraphStyle){.alignment = TEXT_ALIGN_RIGHT});
	label.text = text;
	wrap_attributed(&label, 90);
	const TextLine *lines = label.lines;
	assert(label.line_nums == 4 && lines[0].length == 9 && lines[0].indent == 32 && lines[1].indent == 16 && lines[1].tail_indent == 8);
	float line = lines[1].y - 5;
	assert(lines[2].y == lines[1].y + line + 20 && lines[3].y == lines[2].y + line);
	assert(lines[0].alignment == TEXT_ALIGN_NATURAL && lines[2].alignment == TEXT_ALIGN_RIGHT && lines[3].alignment == TEXT_ALIGN_NATURAL);
	assert(text_layout_matches(label.layout, text));
	attributed_text_append(text, "十", (TextStyle){0});
	assert(!text_layout_matches(label.layout, text)); // 修改后需要重新布局
	attributed_text_destroy(text);
	label.text = NULL;
	attributed_label_deinit(&label);
	label_deinit(&plain);
	font_manager_deinit();
	printf("PASS: %s\n", __func__);
}

// 附件可以放到 Markdown 的中间，也可以删除，其余文字的样式不变。
static void test_text_attachment(void) {
	View view, other;
	view_init(&view);
	view_init(&other);
	AttributedText *text = attributed_text_create_markdown("**点 {btn} 重试** 或 {img}。");
	StringRange range = attributed_text_replace_with_attachment(text, attributed_text_find(text, "{btn}"), (TextAttachment){.view = &view});
	assert(range.start == 4 && range.length == 3 && SDL_strcmp(attributed_text_get_string(text), "点 \uFFFC 重试 或 {img}。") == 0);
	assert(run_is(text, 0, "点 ", TEXT_WEIGHT) && run_is(text, 1, "\uFFFC", TEXT_WEIGHT) && run_is(text, 2, " 重试", TEXT_WEIGHT));
	assert(run_is(text, 3, " 或 {img}。", 0) && attributed_text_find_view(text, &view).start == 4 && !attributed_text_find_view(text, &other).length);

	// 图片共用，没有指定大小时使用像素大小，只指定一项时保持比例。
	SDL_Surface *surface = SDL_CreateSurface(40, 20, SDL_PIXELFORMAT_RGBA32);
	range = attributed_text_replace_with_attachment(text, attributed_text_find(text, "{img}"), (TextAttachment){.image = surface, .height = 10});
	StringRange last = attributed_text_append_attachment(text, (TextAttachment){.image = surface}, (TextStyle){0});
	assert(surface->refcount == 3 && last.length == 3);
	int count;
	const TextStyleRun *runs = attributed_text_get_runs(text, &count);
	assert(count == 7 && runs[4].start == range.start && runs[4].attachment.width == 20 && runs[4].attachment.height == 10);
	assert(runs[6].start == last.start && runs[6].attachment.width == 40 && runs[6].attachment.height == 20);

	// 没有找到、没有内容或重复使用视图时，文字不变。
	Uint32 version = attributed_text_get_version(text);
	assert(!attributed_text_replace_with_attachment(text, attributed_text_find(text, "没有"), (TextAttachment){.view = &other}).length);
	assert(!attributed_text_append_attachment(text, (TextAttachment){0}, (TextStyle){0}).length);
	assert(!attributed_text_append_attachment(text, (TextAttachment){.view = &view}, (TextStyle){0}).length);
	assert(attributed_text_get_version(text) == version);

	bool ok = attributed_text_remove(text, range) && attributed_text_remove(text, (StringRange){0, 4});
	assert(ok && surface->refcount == 2 && SDL_strcmp(attributed_text_get_string(text), "\uFFFC 重试 或 。\uFFFC") == 0);
	assert(run_is(text, 1, " 重试", TEXT_WEIGHT) && attributed_text_find_view(text, &view).start == 0);
	ok = attributed_text_remove(text, STRING_RANGE_ALL);
	attributed_text_get_runs(text, &count);
	assert(ok && !count && !*attributed_text_get_string(text) && surface->refcount == 1);
	attributed_text_append(text, "新", (TextStyle){0});
	assert(run_is(text, 0, "新", 0));
	attributed_text_append_attachment(text, (TextAttachment){.image = surface}, (TextStyle){0});
	attributed_text_destroy(text);
	assert(surface->refcount == 1);
	SDL_DestroySurface(surface);
	printf("PASS: %s\n", __func__);
}

static void init_attachment(View *view, float width, float height) {
	init_box(view, width, height);
	view->sizing_rule_horizontal = view->sizing_rule_vertical = SIZING_RULE_FIXED;
}

static void test_attachment_layout(void) {
	View root, box, second;
	AttributedLabel label;
	init_attachment(&root, 400, 300);
	root.axis = AXIS_VERTICAL;
	init_attachment(&box, 50, 60);
	init_attachment(&second, 30, 10);
	attributed_label_init(&label, NULL);
	view_add_subview(&root, &label.base);
	AttributedText *text = label.text = attributed_text_create("ab");
	attributed_text_append_attachment(text, (TextAttachment){.view = &box}, (TextStyle){0});
	attributed_text_append(text, "cd", (TextStyle){0});
	attributed_text_append_attachment(text, (TextAttachment){.view = &second}, (TextStyle){TEXT_BASELINE_OFFSET, .baseline_offset = 5});
	view_layout(&root);
	int descent = -TTF_GetFontDescent(label.font), letters;
	TTF_GetStringSize(label.font, "ab", 0, &letters, NULL);
	// 成为子视图，底边位于基线，占据的宽度就是自己的宽度。
	assert(box.parent == &label.base && label.base.first_child == &box && box.next_sibling == &second);
	assert(box.x == (float)letters && box.y == 0 && label.lines[0].ascent == 60 && label.base.height == (float)(60 + descent));
	assert(second.y == 60 - 5 - 10 && second.x + second.width == label.base.width && label.base.width > (float)letters * 2 + 70);

	// 大小改变后重新排版，不修改文字。
	box.width = 80;
	box.height = 30;
	view_layout(&root);
	assert(second.x + second.width == label.base.width && label.lines[0].ascent == 30 && box.y == 0);
	float natural = label.base.width;

	// 像一个字一样换行，按所在段落对齐，Label 移动时跟随。
	root.width = natural - 1;
	root.padding = (EdgeInset){.top = 7, .left = 0};
	label.base.sizing_rule_horizontal = SIZING_RULE_GROW;
	attributed_text_set_paragraph(text, STRING_RANGE_ALL, (ParagraphStyle){.alignment = TEXT_ALIGN_RIGHT});
	view_layout(&root);
	assert(label.line_nums == 2 && second.x == root.width - 30 && second.y == 7 + label.lines[1].y + label.lines[1].ascent - 15);
	attributed_text_set_paragraph(text, STRING_RANGE_ALL, (ParagraphStyle){0});
	root.width = 400;
	root.padding = (EdgeInset){0};

	// 上下居中时，同样字号的按钮，文字与外面的基线一致。
	Button button;
	button_init(&button, "OK");
	StringRange range = attributed_text_find_view(text, &box);
	bool ok = attributed_text_remove(text, range);
	attributed_text_append_attachment(text, (TextAttachment){.view = &button.base, .alignment = TEXT_ATTACHMENT_CENTER}, (TextStyle){0});
	view_layout(&root);
	assert(ok && !box.parent && !box.follows_parent && label.base.first_child == &second && label.base.last_child == &button.base);
	const float sizes[] = {13, 14, 16, 17, 28};
	for (size_t i = 0; i < SDL_arraysize(sizes); i++) {
		ok = attributed_label_set_font(&label, sizes[i], FONT_WEIGHT_REGULAR) && label_set_font(&button.label, sizes[i], FONT_WEIGHT_REGULAR);
		view_layout(&root);
		assert(ok && button.label.base.y + button.label.lines[0].ascent == label.base.y + label.lines[0].ascent);
	}

	// 键盘焦点的顺序与文字相同。
	button.base.focus_rule = FOCUS_ALWAYS;
	TextField field;
	text_field_init(&field, "");
	field.base.sizing_rule_horizontal = SIZING_RULE_FIXED;
	field.base.width = 60;
	range = attributed_text_replace_with_attachment(text, attributed_text_find(text, "cd"), (TextAttachment){.view = &field.base});
	view_layout(&root);
	assert(range.start == 2 && label.base.first_child == &field.base && field.base.next_sibling == &second && second.next_sibling == &button.base);
	view_focus_next(&root, false);
	assert(view_get_first_responder(&root) == &field.base);
	view_focus_next(&root, false);
	assert(view_get_first_responder(&root) == &button.base);

	// 换成其他文字后，不再使用的视图自动移除，仍在使用的保留。
	AttributedText *next = attributed_text_create("");
	attributed_text_append_attachment(next, (TextAttachment){.view = &button.base}, (TextStyle){0});
	label.text = next;
	attributed_text_destroy(text);
	view_layout(&root);
	assert(label.base.first_child == &button.base && label.base.last_child == &button.base && button.base.is_first_responder && !field.base.parent);
	label.text = NULL;
	view_layout(&root);
	assert(!label.base.first_child && !button.base.parent && !view_get_first_responder(&root));
	attributed_text_destroy(next);
	view_destroy(&root);
	view_destroy(&button.base);
	view_destroy(&field.base);
	font_manager_deinit();
	printf("PASS: %s\n", __func__);
}

static void test_attachment_sizing(void) {
	View root, wide, narrow;
	AttributedLabel label;
	Label inner;
	init_attachment(&root, 200, 300);
	root.axis = AXIS_VERTICAL;
	attributed_label_init(&label, NULL);
	view_add_subview(&root, &label.base);
	init_attachment(&narrow, 20, 20);

	// 占满一行，前后的文字在其他行。去掉缩进之后的宽度就是可用的宽度。
	view_init(&wide);
	wide.sizing_rule_horizontal = SIZING_RULE_GROW;
	wide.sizing_rule_vertical = SIZING_RULE_FIXED;
	wide.height = 12;
	AttributedText *text = label.text = attributed_text_create("上");
	attributed_text_append_attachment(text, (TextAttachment){.view = &wide}, (TextStyle){0});
	attributed_text_append(text, "下", (TextStyle){0});
	attributed_text_set_paragraph(text, STRING_RANGE_ALL, (ParagraphStyle){.indent = 10, .tail_indent = 30});
	label.base.sizing_rule_horizontal = SIZING_RULE_GROW;
	view_layout(&root);
	assert(label.line_nums == 3 && wide.x == 10 && wide.width == 160 && wide.height == 12);
	assert(label.lines[1].ascent == 12 && wide.y == label.lines[1].y);
	wide.max_width = 100;
	view_layout(&root);
	assert(wide.width == 100);

	// 里面的文字太长时缩小并换行，高度随之增加，外层的行高也增加。
	label_init(&inner, "这是一段很长的文字，放不下的时候需要在附件里面换行");
	wide.sizing_rule_horizontal = wide.sizing_rule_vertical = SIZING_RULE_FIT;
	wide.max_width = 0;
	attributed_text_set_paragraph(text, STRING_RANGE_ALL, (ParagraphStyle){0});
	view_add_subview(&wide, &inner.base);
	view_layout(&root);
	assert(wide.width == 200 && inner.line_nums > 1 && wide.height == inner.base.height && label.lines[1].ascent == wide.height);
	assert(label.base.height == label.text_height && inner.base.x == wide.x && inner.base.y == wide.y);
	// 不能缩小的附件决定 Label 的最小宽度，可以缩小的只到里面最长的词。
	assert(label.base.view_class->get_min_width(&label.base) < 40);
	view_remove_from_superview(&inner.base);

	// 省略的部分不显示，也不响应点击和键盘，展开后恢复。
	attributed_text_append(text, "\n第二行", (TextStyle){0});
	attributed_text_append_attachment(text, (TextAttachment){.view = &narrow}, (TextStyle){0});
	wide.sizing_rule_horizontal = wide.sizing_rule_vertical = SIZING_RULE_FIXED;
	wide.width = 20;
	wide.height = 12;
	narrow.focus_rule = FOCUS_ALWAYS;
	label.max_lines = 1;
	view_layout(&root);
	assert(label.line_nums == 1 && !wide.omitted && narrow.omitted && view_is_hidden(&narrow));
	assert(!view_focus_next(&root, false) && narrow.parent == &label.base);
	label.max_lines = 0;
	view_layout(&root);
	assert(!narrow.omitted && view_focus_next(&root, false) && view_get_first_responder(&root) == &narrow);

	// 省略号紧跟在附件后面时，仍然是文字。
	attributed_text_remove(text, attributed_text_find(text, "下"));
	label.max_lines = 1;
	view_layout(&root);
	int count;
	const TextRun *runs = text_layout_get_runs(label.layout, &label.lines[0], &count);
	assert(label.lines[0].ellipsis && count >= 2 && runs[count - 2].is_attachment && !runs[count - 1].is_attachment);
	assert(runs[count - 1].length == 3 && runs[count - 1].width > 0 && !wide.omitted);
	label.max_lines = 0;
	view_layout(&root);

	// 高度不够时，完全在外面的不显示，露出一部分的与文字一起裁剪。
	label.base.sizing_rule_vertical = SIZING_RULE_FIXED;
	label.base.height = label.lines[1].y + 2;
	view_layout(&root);
	assert(!narrow.omitted && attributed_label_clips_attachments(&label));
	label.base.height = 10;
	view_layout(&root);
	assert(narrow.omitted && !wide.omitted);

	attributed_text_destroy(text);
	label_deinit(&inner);
	view_destroy(&root);
	font_manager_deinit();
	printf("PASS: %s\n", __func__);
}

// 文字中的按钮与普通按钮一样点击，里面可以把自己从文字中删除并释放。
static void SDLCALL remove_from_text(Button *button, void *context) {
	AttributedText *text = context;
	attributed_text_remove(text, attributed_text_find_view(text, &button->base));
	view_destroy(&button->base);
}

static void test_attachment_click(void) {
	View root;
	AttributedLabel label;
	init_attachment(&root, 300, 200);
	attributed_label_init(&label, NULL);
	view_add_subview(&root, &label.base);
	AttributedText *text = label.text = attributed_text_create("点击 ");
	Button *button = button_create("删除"), *stays = button_create("保留");
	button_set_action(button, remove_from_text, text, NULL);
	attributed_text_append_attachment(text, (TextAttachment){.view = &button->base, .alignment = TEXT_ATTACHMENT_CENTER}, (TextStyle){0});
	attributed_text_append_attachment(text, (TextAttachment){.view = &stays->base, .alignment = TEXT_ATTACHMENT_CENTER}, (TextStyle){0});
	view_layout(&root);
	float x = button->base.x + 5, y = button->base.y + 5;
	assert(!send_mouse(&root, SDL_EVENT_MOUSE_BUTTON_DOWN, 2, y) && !button->pressed);
	send_mouse(&root, SDL_EVENT_MOUSE_BUTTON_UP, 2, y);
	assert(send_mouse(&root, SDL_EVENT_MOUSE_BUTTON_DOWN, x, y) && button->pressed && !stays->pressed);
	send_mouse(&root, SDL_EVENT_MOUSE_BUTTON_UP, x, y);
	assert(label.base.first_child == &stays->base && !attributed_text_find_view(text, &button->base).length);
	view_layout(&root);
	assert(is_close(stays->base.x + 5, x, 0.01f)); // 后面的内容补上空位
	view_release(button_as_view(button));
	view_release(button_as_view(stays));
	view_destroy(&root);
	attributed_text_destroy(text);
	font_manager_deinit();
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
			assert(set && set->spec.size == sizes[j] && set->spec.weight == weights[i]);
			if (set->fallbacks[0]) {
				// 每种字号都带有同样大小的中文，10 个汉字的宽度与系统排版的实测值一致。
				const float widths[] = {109.4f, 158.8f, 266.6f, 603.9f};
				int w;
				bool ok = TTF_GetStringSize(font, "汉汉汉汉汉汉汉汉汉汉", 0, &w, NULL);
				assert(ok && (HAS_MAC_FONTS ? is_close((float)w, widths[j], 2.5f) : is_close((float)w, sizes[j] * 10, 1)));
			}
			if (set->fallbacks[1]) {
				// emoji 的大小与系统排版一致，图像由不小于它的一档缩小。高分屏选用足够清晰的大图。
				const int emoji_heights[] = {14, 20, 28, 64};
				assert(set->emoji_height == emoji_heights[j]);
				// Windows 的 emoji 是矢量图，可以放大到任意大小。
				assert(TTF_FontIsScalable(set->fallbacks[1]) || TTF_GetFontAscent(set->fallbacks[1]) >= set->emoji_height);
				TTF_Font *retina = renderer_get_font(&r, set->fallbacks[1], 2.0f);
				assert(retina && (!HAS_MAC_FONTS || TTF_GetFontAscent(retina) >= set->emoji_height * 2)); // Noto 只有一档大小

				// 按实际大小占用宽度，自然宽度下不折行，少一个像素就会折行。
				Label label;
				label_init(&label, "A 😀👩‍💻");
				label_set_font(&label, sizes[j], weights[i]);
				view_layout(&label.base);
				assert(label.line_nums == 1);
				label_set_text(&label, "A 😀👩‍💻 B😀 C");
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
	// 英文在各种粗细和字号下的宽度都与系统界面字体的实测值一致。
	const struct { float size; FontWeight weight; const char *text; float width; } samples[] = {
		{13, FONT_WEIGHT_REGULAR, "The quick brown fox jumps over the lazy dog", 270.1f},
		{16, FONT_WEIGHT_REGULAR, "The quick brown fox jumps over the lazy dog", 323.1f},
		{28, FONT_WEIGHT_REGULAR, "The quick brown fox jumps over the lazy dog", 530.5f},
		{16, FONT_WEIGHT_BOLD, "The quick brown fox jumps over the lazy dog", 343.0f},
		{16, FONT_WEIGHT_REGULAR, "AVAWA To. 12:30", 123.7f}
	};
	for (size_t i = 0; i < SDL_arraysize(samples); i++) {
		int w;
		bool ok = TTF_GetStringSize(font_manager_get_font(samples[i].size, samples[i].weight), samples[i].text, 0, &w, NULL);
		assert(ok && (!HAS_MAC_FONTS || is_close((float)w, samples[i].width, 1.5f)));
	}
	// 不属于 FontManager 的字体不受影响。
	assert(!font_manager_find_set(font_manager->latin));
	renderer_deinit(&r);

	// 混排时整行共用一条基线，emoji 可能增加行高，中文不会，与系统一致。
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
		float emoji_ascent = set->fallbacks[1] ? (float)(set->emoji_height - set->emoji_below) : 0;
		assert(mixed.lines[0].ascent == SDL_max(plain.lines[0].ascent, emoji_ascent));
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

// 生成红、绿、蓝三帧，每帧 50 毫秒。SDL_image 没有带上这种格式时返回 NULL。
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
	for (int i = 0; i < 3; i++) SDL_DestroySurface(frames[i]);
	if (ok) return stream;
	SDL_CloseIO(stream);
	return NULL;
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
		if (!stream) {
			printf("SKIP: %s animation is not supported\n", types[i]);
			continue;
		}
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
		assert(!update_at(&root, 1000) && next_update == SDL_MS_TO_NS(1050) && !update_at(&root, 1049));
		Uint64 now = 1050;
		for (int frame = 1; frame <= 7; frame++, now += 50) {
			assert(update_at(&root, now) && main_color(image.surface) == frame % 3);
			assert(!update_at(&root, now + 49));
		}
		// 长时间没有更新时不追赶，只前进一帧。
		assert(update_at(&root, now + 5000) && !update_at(&root, now + 5001));
		// 暂停后恢复，重新计时。
		image.paused = true;
		assert(!update_at(&root, now + 9000) && next_update == VIEW_UPDATE_NEVER);
		image.paused = false;
		assert(!update_at(&root, now + 9000) && update_at(&root, now + 9050));
		image_deinit(&image);
	}
	printf("PASS: %s\n", __func__);
}

// 在每个可以换行的位置插入 |，便于核对。
static void mark_breaks(const char *text, char *out) {
	BreakClass before = BREAK_NONE, previous = BREAK_NONE;
	while (*text) {
		const char *start = text;
		BreakClass next = line_break_get_class(SDL_StepUTF8(&text, NULL));
		if (line_break_allowed(before, previous, next)) *out++ = '|';
		SDL_memcpy(out, start, (size_t)(text - start));
		out += text - start;
		before = previous;
		previous = next;
	}
	*out = '\0';
}

static void test_line_break(void) {
	const char *cases[] = {
		// 汉字之间、中英文之间可以换行，单词内部不行。
		"你|好|世|界", "买|iPhone|手|机", "价|格|是|100|元", "Hello |World", "It's |fine", "don’t |stop",
		// 标点不出现在行首，左括号和左引号不出现在行尾。
		"你|好，|世|界。", "真|的？！|好", "看|《书|名》|吧", "他|说：|“你|好。”|然|后", "（注|意）|Hello", "对|(见|图)|吧",
		// 省略号、破折号不拆开，也不在行首。
		"等|等……|好", "这|是——|那", "カッ|プ",
		// 数字、网址、连字符。
		"3.14 |1,000 |50%", "2024-05-01", "long-|word", "--flag", "and/|or", "f(x)", "$100 |￥100",
		// 不换行空格两侧不断开，普通空格留在行尾。
		"10\xC2\xA0km", "a  |b", ".NET |.com", "你|好 ，|世"
	};
	for (size_t i = 0; i < SDL_arraysize(cases); i++) {
		char plain[128], marked[256];
		char *out = plain;
		for (const char *p = cases[i]; *p; p++) if (*p != '|') *out++ = *p;
		*out = '\0';
		mark_breaks(plain, marked);
		if (SDL_strcmp(marked, cases[i]) != 0) SDL_Log("expected %s, got %s", cases[i], marked);
		assert(SDL_strcmp(marked, cases[i]) == 0);
	}
	printf("PASS: %s\n", __func__);
}

static bool line_is(const Label *label, int index, const char *expected) {
	const TextLine *line = &label->lines[index];
	return line->draw_length == SDL_strlen(expected) &&
		SDL_memcmp(label_get_text(label) + line->start_index, expected, line->draw_length) == 0;
}

static void test_label_wrapping(void) {
	Label label;
	label_init(&label, "The quick brown fox 跳过了懒狗，这是一段");
	// 中文接着英文填满第一行，不会整段换到下一行。
	int english;
	bool ok = TTF_GetStringSize(label.font, "The quick brown fox ", 0, &english, NULL);
	assert(ok);
	float limit = (float)english + 55; // 放得下 3 个汉字
	label_wrap_lines(&label, limit);
	assert(label.line_nums == 2 && line_is(&label, 0, "The quick brown fox 跳过了"));
	assert(label.lines[0].width > limit - 20 && label.lines[0].width <= limit);

	// 16pt 的汉字宽 15.9，64 放得下 4 个字，差一点就放不下。
	label_set_text(&label, "一二三四五六七八");
	label_wrap_lines(&label, 64);
	assert(label.line_nums == 2 && line_is(&label, 0, "一二三四"));
	label_wrap_lines(&label, 62);
	assert(label.line_nums == 3 && line_is(&label, 0, "一二三"));

	// 放不下标点时，连同前一个字一起换行。
	label_set_text(&label, "一二三四，五六七");
	label_wrap_lines(&label, 64);
	assert(label.line_nums == 3 && line_is(&label, 0, "一二三") && line_is(&label, 1, "四，五六"));
	label_set_text(&label, "一二三《书名》");
	label_wrap_lines(&label, 64);
	assert(line_is(&label, 0, "一二三") && line_is(&label, 1, "《书名》"));

	// 省略号：尽量填满最后一行，总宽度不超出。
	label_set_text(&label, "超过一行的文字应该显示省略号");
	label.max_lines = 1;
	label_wrap_lines(&label, 100);
	assert(label.line_nums == 1 && label.lines[0].ellipsis && line_is(&label, 0, "超过一行的"));
	assert(label.lines[0].width > 90 && label.lines[0].width <= 100);
	// 正好放得下时不显示，末尾只剩空白时也不显示。
	view_layout(&label.base);
	assert(label.line_nums == 1 && !label.lines[0].ellipsis);
	label_set_text(&label, "第一行\n \n");
	label_wrap_lines(&label, 100);
	assert(label.line_nums == 1 && !label.lines[0].ellipsis);
	label_set_text(&label, "第一行\n第二行\n第三行");
	label.max_lines = 2;
	label_wrap_lines(&label, 100);
	assert(label.line_nums == 2 && !label.lines[0].ellipsis && label.lines[1].ellipsis && line_is(&label, 1, "第二行"));
	// 单词可以从中间截断，前面不留空格。
	label_set_text(&label, "Hello wonderful world");
	label.max_lines = 1;
	label_wrap_lines(&label, 110);
	assert(label.lines[0].ellipsis && label.lines[0].draw_length > 6 && label.lines[0].draw_length < 15);
	label_wrap_lines(&label, 55);
	assert(label.lines[0].ellipsis && line_is(&label, 0, "Hello"));
	label_wrap_lines(&label, 1);
	assert(label.line_nums == 1 && label.lines[0].ellipsis && label.lines[0].draw_length == 0);

	// 内容在原处改变、字体改变后重新测量，其他情况使用缓存。
	char buffer[32] = "iii";
	label_set_text(&label, buffer);
	label.max_lines = 0;
	label_wrap_lines(&label, 500);
	float narrow = label.lines[0].width;
	const TextLine *cached = label.lines;
	label_wrap_lines(&label, 500);
	assert(label.lines == cached && label.lines[0].width == narrow);
	SDL_strlcpy(buffer, "WWW", sizeof buffer);
	assert(SDL_strcmp(label_get_text(&label), "iii") == 0);
	label_set_text(&label, buffer);
	label_wrap_lines(&label, 500);
	float wide = label.lines[0].width;
	assert(wide > narrow * 3);
	label_set_font(&label, 32, FONT_WEIGHT_REGULAR);
	label_wrap_lines(&label, 500);
	assert(is_close(label.lines[0].width, wide * 2, 3));
	label_deinit(&label);
	font_manager_deinit();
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
		assert(label_get_text(&joined)[joined.lines[1].start_index] == 'C');
		assert(label_get_min_width(&joined) == label_get_min_width(&single));

		// 极窄时每行一个，不会从组合中间断开。
		label_set_text(&joined, "👩‍💻👩‍💻👩‍💻");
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

// 每个字符的层级写成一位数字，与预期比较。
static bool levels_are(const char *text, int base, const char *expected) {
	Uint32 codepoints[64];
	Uint8 levels[64];
	int count = 0;
	while (*text) codepoints[count++] = SDL_StepUTF8(&text, NULL);
	bool ok = bidi_get_levels(codepoints, count, levels) == base && (int)SDL_strlen(expected) == count;
	for (int i = 0; ok && i < count; i++) ok = levels[i] == expected[i] - '0';
	return ok;
}

static void test_bidi(void) {
	assert(levels_are("abc 你好 12", 0, "000000000"));
	assert(levels_are("אבג abc", 1, "1111222"));
	assert(levels_are("abc אבג 12 def", 0, "00001111220000"));
	// 数字中的逗号和小数点属于数字，两侧的货币符号也是。
	assert(levels_are("אב 1,234.5$", 1, "11122222222"));
	// 括号与内容一致，不会左右分开。
	assert(levels_are("אב ab (cd) גד", 1, "1112222222111"));
	assert(levels_are("ab (אב) cd", 0, "0000110000"));
	// 隔离符内的文字不影响外面的顺序。
	assert(levels_are("ab \u2067אב 1\u2069, cd", 0, "0000111200000"));
	assert(!bidi_is_right_to_left('a') && !bidi_is_right_to_left(0x4F60) && bidi_is_right_to_left(0x5D0) &&
		bidi_is_right_to_left(0x627));
	printf("PASS: %s\n", __func__);
}

// 按显示顺序拼出第 index 行的各段，以 | 分隔。
static void join_runs(const Label *label, int index, char *out) {
	int count;
	const TextRun *runs = text_layout_get_runs(label->layout, &label->lines[index], &count);
	*out = 0;
	for (int i = 0; i < count; i++) {
		if (i) SDL_strlcat(out, "|", 256);
		size_t length = SDL_strlen(out);
		SDL_memcpy(out + length, runs[i].text, runs[i].length);
		out[length + runs[i].length] = 0;
	}
}

static void test_languages(void) {
	Label label;
	char order[256];
	label_init(&label, "中文 한국어 text");
	FontSet *set = font_manager_find_set(label.font);
	// 有的系统里中文字体已经包含韩文，这时改用泰文。
	Uint32 letter = 0xD55C;
	const char *mixed = "中文 |한국어| text";
	if (font_has_text_glyph(set, letter)) {
		label_set_text(&label, "中文 ไทย text");
		mixed = "中文 |ไทย| text";
		letter = 0x0E44;
	}
	if (!font_set_find_extra(set, letter)) {
		printf("SKIP: %s\n", __func__);
		return;
	}
	// 其他语言使用单独的字体，其余仍由基础字体一起排版。
	label_wrap_lines(&label, 1000);
	join_runs(&label, 0, order);
	assert(SDL_strcmp(order, mixed) == 0);
	int faces = font_manager->face_count;
	int count;
	const TextRun *runs = text_layout_get_runs(label.layout, &label.lines[0], &count);
	assert(count == 3 && runs[0].font == label.font && runs[1].font != label.font && TTF_FontHasGlyph(runs[1].font, letter));
	// 其他字号使用同一种字体，不会再次查找。
	label_set_font(&label, 23, FONT_WEIGHT_REGULAR);
	label_wrap_lines(&label, 1000);
	runs = text_layout_get_runs(label.layout, &label.lines[0], &count);
	assert(count == 3 && TTF_GetFontSize(runs[1].font) == 23 && font_manager->face_count == faces);
	label_deinit(&label);

	// 阿拉伯文从右向左，其中的英文和数字仍从左向右。
	label_init(&label, "مرحبا Metal بالعالم 123");
	label_wrap_lines(&label, 1000);
	join_runs(&label, 0, order);
	assert(SDL_strcmp(order, "123| |بالعالم| |Metal| |مرحبا") == 0);
	float full = label.lines[0].width;
	// 换行按阅读顺序，第一行是开头的文字，不会因为分行而变宽。
	label_wrap_lines(&label, full - 1);
	assert(label.line_nums == 2 && line_is(&label, 0, "مرحبا Metal بالعالم") && line_is(&label, 1, "123"));
	// 省略号在这一段的末尾，即左边。
	label.max_lines = 1;
	label_wrap_lines(&label, full - 10);
	assert(label.line_nums == 1 && label.lines[0].ellipsis && label.lines[0].width <= full - 10);
	runs = text_layout_get_runs(label.layout, &label.lines[0], &count);
	assert(SDL_memcmp(runs[0].text, "…", runs[0].length) == 0);
	label_deinit(&label);

	// 括号两侧的空格留在原来的一侧。
	label_init(&label, "שלום (Metal) 25%");
	label_wrap_lines(&label, 1000);
	join_runs(&label, 0, order);
	assert(SDL_strcmp(order, "25%| |)|Metal|(| |שלום") == 0);
	label_deinit(&label);

	// 泰文按词断开，不会从词的中间换行。
	label_init(&label, "ภาษาไทยเป็นภาษา");
	label_wrap_lines(&label, 1000);
	full = label.lines[0].width;
	if (has_dictionary()) {
		assert(label.line_nums == 1 && label_get_min_width(&label) < full / 2);
		label_wrap_lines(&label, full - 1);
		assert(label.line_nums == 2 && line_is(&label, 0, "ภาษาไทยเป็น") && line_is(&label, 1, "ภาษา"));
	}
	label_deinit(&label);

	// 音符高出字体时行高不变，绘制时扣除 SDL_ttf 的下移。
	label_init(&label, "Tiếng Việt Ế");
	label_wrap_lines(&label, 1000);
	Label plain;
	label_init(&plain, "Tieng Viet E");
	label_wrap_lines(&plain, 1000);
	assert(label.text_height == plain.text_height);
	label_deinit(&label);
	label_deinit(&plain);

	// 没有任何字体支持的字符仍可以排版。
	label_init(&label, "a\U0010FFFDb");
	label_wrap_lines(&label, 1000);
	assert(label.line_nums == 1 && label.lines[0].width > 0);
	label_deinit(&label);
	printf("PASS: %s\n", __func__);
}
