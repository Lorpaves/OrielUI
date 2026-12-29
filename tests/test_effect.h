#pragma once
#include "Controls/Button.h"
#include "Controls/GlassEffectView.h"
#include "Controls/Label.h"
#include "Controls/ScrollView.h"
#include "Controls/Shape.h"
#include "Graphics/Renderer.h"
#include "test_animation.h"
#include <assert.h>
#include <stdio.h>

// 模糊的比例合计为 1，宽度与圆角矩形的阴影相同。
static void test_shadow_blur(void) {
	const float radii[] = {0, 1, 3, 8, 9, 20, 48, 130, 400};
	for (size_t n = 0; n < SDL_arraysize(radii); n++) {
		RenderList list = {0};
		RenderGroup group = {0};
		bool ok = render_list_set_shadow(&list, &group, (SDL_FColor){0, 0, 0, 0.5f}, radii[n], (SDL_FPoint){2.6f, -3});
		const GroupShadow *shadow = &group.shadow;
		assert(ok && shadow->offset_x == 3 && shadow->offset_y == -3 && shadow->blur.tap_count <= BLUR_MAX_TAPS);
		assert(list.vertex_count == (Uint32)(shadow->blur.tap_count + 2) * 6 && list.vertices[0].color.a == 0.5f);
		float total = 0, center = 0, variance = 0, size = (float)(1 << shadow->blur.levels);
		for (int i = 0; i < shadow->blur.tap_count; i++) {
			float share = list.vertices[12 + i * 6].color.a, at = SDL_fabsf(shadow->blur.taps[i]), low = SDL_floorf(at);
			total += share;
			center += share * shadow->blur.taps[i];
			// 在两个像素之间取样，等于两个像素各取一部分。
			variance += share * (low * low * (low + 1 - at) + (low + 1) * (low + 1) * (at - low));
			assert((at + 1) * size <= (float)shadow->blur.margin);
		}
		assert(is_close(total, 1, 1e-4f) && is_close(center, 0, 1e-4f));
		float expected = radii[n] * radii[n] / 5, measured = (variance + (size > 1 ? 0.25f : 0)) * size * size;
		assert(is_close(measured, expected, SDL_max(0.25f, expected * 0.02f)));
		SDL_free(list.vertices);
	}
	printf("PASS: %s\n", __func__);
}

static void test_content_shadow(void) {
	Renderer r = {0};
	View root, box, child;
	view_init(&root);
	init_box(&root, 200, 200);
	init_box(&box, 40, 30);
	init_box(&child, 20, 20);
	root.background_color.a = box.background_color.a = 0;
	child.background_color = (SDL_Color){255, 0, 0, 255};
	box.shadow = (Shadow){.color = {0, 0, 255, 255}, .radius = 6, .offset_y = 50, .opacity = 0.5f, .follows_content = true};
	view_add_subview(&root, &box);
	view_add_subview(&box, &child);
	view_layout(&root);
	bool ok = view_prepare_draw(&root, &r);
	// 没有背景，形状由子视图决定。不使用圆角矩形的阴影。
	assert(ok && !r.shadow_count && r.view_count == 1 && r.list.group_count == 1 && r.list.command_count == 2);
	const RenderGroup *group = &r.list.groups[0];
	assert(group->shadow.blur.margin >= 6 && group->shadow.offset_y == 50 && group->bounds.w == 20 && group->bounds.h == 20);
	const SDL_FColor *color = &r.list.vertices[group->shadow.first_vertex].color;
	assert(color->b == 1 && color->a == 0.5f);
	// 自己在屏幕上方看不见，但阴影看得见，仍然要绘制。再往上时不需要。
	box.y = child.y = -45;
	ok = view_prepare_draw(&root, &r);
	assert(ok && r.view_count == 1 && box.drawn_bounds.y + box.drawn_bounds.h > 25);
	// 外层的组包含阴影，否则会被截掉。
	box.y = child.y = 10;
	root.opacity = 0.5f;
	root.background_color = (SDL_Color){255, 255, 255, 255};
	root.width = root.height = 60;
	ok = view_prepare_draw(&root, &r);
	assert(ok && r.list.group_count == 2 && r.list.groups[0].bounds.y + r.list.groups[0].bounds.h >= 10 + 20 + 50);
	// 完全透明时与没有阴影相同。
	box.shadow.opacity = 0;
	root.opacity = 1;
	ok = view_prepare_draw(&root, &r);
	assert(ok && !r.list.group_count);
	renderer_deinit(&r);
	view_destroy(&root);
	printf("PASS: %s\n", __func__);
}

static void test_path_contains(void) {
	Path *path = path_create();
	path_add_ellipse(path, (SDL_FRect){0, 0, 40, 40});
	assert(path_contains(path, (SDL_FPoint){20, 20}, false) && path_contains(path, (SDL_FPoint){39.5f, 20}, false));
	assert(!path_contains(path, (SDL_FPoint){3, 3}, false) && !path_contains(path, (SDL_FPoint){40.5f, 20}, false));
	path_add_ellipse(path, (SDL_FRect){10, 10, 20, 20});
	assert(path_contains(path, (SDL_FPoint){20, 20}, false) && !path_contains(path, (SDL_FPoint){20, 20}, true));
	assert(path_contains(path, (SDL_FPoint){5, 20}, true));
	path_clear(path);
	assert(!path_contains(path, (SDL_FPoint){0, 0}, false));
	path_destroy(path);
	printf("PASS: %s\n", __func__);
}

static int clipped_clicks;

static void SDLCALL count_clipped_click(Button *button) {
	(void)button;
	clipped_clicks++;
}

static void click_at(View *root, float x, float y) {
	view_handle_event(root, &(SDL_Event){.button = {.type = SDL_EVENT_MOUSE_BUTTON_DOWN, .button = SDL_BUTTON_LEFT, .x = x, .y = y, .clicks = 1}});
	view_handle_event(root, &(SDL_Event){.button = {.type = SDL_EVENT_MOUSE_BUTTON_UP, .button = SDL_BUTTON_LEFT, .x = x, .y = y, .clicks = 1}});
}

// 只有形状以内能点击，形状与 Shape 一样缩放到视图的大小。
static void test_clip_path_events(void) {
	Path *circle = path_create_svg("M12 0a12 12 0 1 0 0 24 12 12 0 0 0 0-24z");
	View root, box;
	view_init(&root);
	init_box(&root, 200, 200);
	init_box(&box, 100, 100);
	box.clip_path = circle;
	box.clip_view_box = (SDL_FRect){0, 0, 24, 24};
	Button button;
	button_init(&button, "");
	button.on_click = count_clipped_click;
	button.base.sizing_rule_horizontal = button.base.sizing_rule_vertical = SIZING_RULE_FIXED;
	button.base.width = button.base.height = 100;
	view_add_subview(&root, &box);
	view_add_subview(&box, &button.base);
	view_layout(&root);
	clipped_clicks = 0;
	click_at(&root, 5, 5);
	assert(!clipped_clicks && !view_contains(&box, (SDL_FPoint){5, 5}) && view_contains(&box, (SDL_FPoint){50, 2}));
	click_at(&root, 50, 50);
	click_at(&root, 90, 50);
	assert(clipped_clicks == 2);
	box.clip_path = NULL;
	click_at(&root, 5, 5);
	assert(clipped_clicks == 3);
	view_destroy(&root);
	path_destroy(circle);
	printf("PASS: %s\n", __func__);
}

static Gradient shown_text; // 没有渐变时 stop_count 为 0
static float shown_text_weights[GRADIENT_TYPE_COUNT];

static bool SDLCALL record_text(const View *view, ViewDrawContext *ctx) {
	(void)ctx;
	const Label *label = TO_VIEW(view, Label);
	shown_text = label->text_gradient ? *label->text_gradient : (Gradient){0};
	animation_get_gradients(view, label->text_gradient, shown_text_weights);
	return true;
}

// 角向的渐变从较近的一边转过去，也能与其他类型互相变化。
static void test_conic_animation(void) {
	AnimationStage stage;
	stage_init(&stage);
	Label label;
	label_init(&label, "渐变");
	label.base.draw_content = record_text;
	view_add_subview(&stage.root, &label.base);
	const SDL_Color red = {255, 0, 0, 255}, blue = {0, 0, 255, 255};
	Gradient gradients[2];
	const float angles[2] = {170, -170}; // 相差 20 度，而不是 340 度
	for (int i = 0; i < 2; i++) {
		float angle = angles[i] * SDL_PI_F / 180;
		gradients[i] = (Gradient){
			.type = GRADIENT_CONIC, .start = {0.5f, 0.5f}, .end = {0.5f + SDL_cosf(angle), 0.5f + SDL_sinf(angle)},
			.stop_count = 2, .stops = {{.color = red}, {.color = blue}}
		};
	}
	label.text_gradient = &gradients[0];
	stage_draw(&stage, 0);
	animation_begin(&stage.root, ANIMATION_LINEAR(1));
	label.text_gradient = &gradients[1];
	animation_end();
	stage_draw(&stage, 1);
	stage_draw(&stage, 1.5);
	assert(shown_text.type == GRADIENT_CONIC && is_close(shown_text.end.x, -0.5f, 1e-3f) && is_close(shown_text.end.y, 0.5f, 1e-3f));
	stage_draw(&stage, 2.1);
	assert(shown_text.stop_count == 2 && label.text_gradient == &gradients[1]);

	// 变为径向的途中又变为线性，三种同时存在，合计为 1。
	const Gradient radial = {.type = GRADIENT_RADIAL, .end = {1, 1}, .stop_count = 2, .stops = {{.color = red}, {.color = blue}}};
	const Gradient linear = {.end = {1, 0}, .stop_count = 2, .stops = {{.color = red}, {.color = blue}}};
	animation_begin(&stage.root, ANIMATION_LINEAR(1));
	label.text_gradient = &radial;
	animation_end();
	stage_draw(&stage, 3);
	stage_draw(&stage, 3.5);
	const float *weights = shown_text_weights;
	assert(is_close(weights[GRADIENT_CONIC], 0.5f, 1e-3f) && is_close(weights[GRADIENT_RADIAL], 0.5f, 1e-3f) && weights[GRADIENT_LINEAR] == 0);
	animation_begin(&stage.root, ANIMATION_LINEAR(1));
	label.text_gradient = &linear;
	animation_end();
	stage_draw(&stage, 3.5);
	stage_draw(&stage, 3.75);
	assert(weights[GRADIENT_CONIC] > 0.1f && weights[GRADIENT_RADIAL] > 0.1f && weights[GRADIENT_LINEAR] > 0.1f);
	assert(is_close(weights[0] + weights[1] + weights[2], 1, 1e-4f));
	stage_draw(&stage, 4.6);
	assert(weights[GRADIENT_LINEAR] == 1 && shown_text.stop_count == 2 && label.text_gradient == &linear);
	stage_destroy(&stage);
	printf("PASS: %s\n", __func__);
}

// 先取景，再画阴影，最后显示，阴影才不会透过毛玻璃。
static void test_glass(void) {
	for (int kind = 0; kind < MATERIAL_KIND_COUNT; kind++) {
		const Material *light = material_get((MaterialKind)kind, false), *dark = material_get((MaterialKind)kind, true);
		assert(light->blur == 30 && dark->blur == 30 && light->saturation >= 1 && light->tint.r > 0.9f && dark->tint.r < 0.3f);
		assert(light->brightest > light->darkest && dark->brightest > dark->darkest && light->tint.a >= 0.4f && dark->tint.a >= 0.4f);
	}
	Renderer r = {0};
	View root, panel, child;
	view_init(&root);
	init_box(&root, 200, 200);
	root.padding = (EdgeInset){.top = 40, .left = 50};
	init_box(&panel, 60, 30);
	panel.background_color.a = 0;
	panel.background_material = material_get(MATERIAL_HUD, true);
	panel.shadow = (Shadow){.color = {0, 0, 0, 255}, .radius = 4, .opacity = 1};
	init_box(&child, 10, 10);
	view_add_subview(&root, &panel);
	view_add_subview(&panel, &child);
	view_layout(&root);
	bool ok = view_prepare_draw(&root, &r);
	const DrawCommand *commands = r.list.commands;
	assert(ok && r.list.glass_count == 1 && r.list.command_count == 5 && commands[1].kind == DRAW_BACKDROP);
	assert(commands[2].kind == DRAW_SHADOW && commands[3].kind == DRAW_GLASS && commands[4].kind == DRAW_VIEW);
	const GlassItem *glass = &r.list.glasses[0];
	assert(rect_is(glass->region, 50, 40, 60, 30) && !glass->group && glass->saturation == 1.6f && glass->darkest == 0.08f);
	// 没有窗口时，取景的位置就是像素。
	const TextVertex *capture = &r.list.vertices[glass->first_vertex];
	assert(capture[0].uv.x == 50 && capture[0].uv.y == 40 && capture[2].uv.x == 110 && capture[2].uv.y == 70);

	// 旋转后按旋转之后的位置取景，外层的组都要等后面画好。
	panel.rotation = 90;
	root.opacity = 0.5f;
	ok = view_prepare_draw(&root, &r);
	assert(ok && r.list.glass_count == 1 && r.list.group_count == 2 && r.list.groups[0].has_glass && r.list.groups[1].has_glass);
	glass = &r.list.glasses[0];
	capture = &r.list.vertices[glass->first_vertex];
	assert(glass->group == 2 && is_close(capture[0].uv.x, 95, 0.01f) && is_close(capture[0].uv.y, 25, 0.01f));
	assert(is_close(capture[2].uv.x, 65, 0.01f) && is_close(capture[2].uv.y, 85, 0.01f));

	// 在画面以外时不需要模糊。
	root.opacity = 1;
	panel.rotation = 0;
	panel.y = child.y = -100;
	ok = view_prepare_draw(&root, &r);
	assert(ok && !r.list.glass_count);
	panel.y = 40;
	panel.background_material = NULL;
	ok = view_prepare_draw(&root, &r);
	assert(ok && !r.list.glass_count && !r.list.group_count);
	renderer_deinit(&r);
	view_destroy(&root);
	printf("PASS: %s\n", __func__);
}

static bool SDLCALL layout_stacked(View *view, LayoutStep step) {
	for (View *child = view->first_child; child; child = child->next_sibling) {
		if (step == LAYOUT_WIDTH) child->width = view->width;
		if (step == LAYOUT_HEIGHT) child->height = view->height;
		if (step == LAYOUT_POSITION) child->x = view->x, child->y = view->y;
	}
	return true;
}

static View *SDLCALL hit_only_subviews(View *view, SDL_FPoint point) {
	View *hit = view_default_hit_test(view, point);
	return hit == view ? NULL : hit;
}

static View *SDLCALL hit_no_view(View *view, SDL_FPoint point) {
	(void)view;
	(void)point;
	return NULL;
}

// 与 NSView 相同：空容器会挡住下面的视图，用 hit_test 可以让空白处或全部不响应。
static void test_overlay_events(void) {
	View root, box, panel;
	view_init(&root);
	init_box(&root, 200, 200);
	root.layout_subviews = layout_stacked;
	ScrollView scroll;
	scroll_view_init(&scroll);
	Button button;
	button_init(&button, "");
	button.on_click = count_clipped_click;
	button.base.sizing_rule_horizontal = button.base.sizing_rule_vertical = SIZING_RULE_FIXED;
	button.base.width = 200;
	button.base.height = 500;
	view_add_subview(&scroll.base, &button.base);
	view_add_subview(&root, &scroll.base);
	view_init(&box);
	box.alignment_x = box.alignment_y = 1;
	view_add_subview(&root, &box);
	init_box(&panel, 60, 40);
	panel.background_color.a = 0;
	panel.background_material = material_get(MATERIAL_HUD, false);
	view_add_subview(&box, &panel);
	view_layout(&root);
	const ScrollGesture outside = {.phase = SCROLL_PHASE_WHEEL, .x = 50, .y = 50, .dy = 20, .time = 1};
	const ScrollGesture inside = {.phase = SCROLL_PHASE_WHEEL, .x = 180, .y = 180, .dy = 20, .time = 1};
	const SDL_FPoint blank = {50, 50}, popup = {180, 180};
	clipped_clicks = 0;
	click_at(&root, 50, 50);
	assert(box.width == 200 && view_hit_test(&root, blank) == &box && view_hit_test(&root, popup) == &panel);
	assert(!clipped_clicks && !scroll_view_handle_gesture(&root, &outside));

	box.hit_test = hit_only_subviews;
	assert(view_hit_test(&root, blank) == &button.base && view_hit_test(&root, popup) == &panel && !view_hit_test(&root, (SDL_FPoint){300, 50}));
	click_at(&root, 50, 50);
	assert(clipped_clicks == 1 && scroll_view_handle_gesture(&root, &outside) && scroll.y.position == 20);
	click_at(&root, 180, 180);
	assert(clipped_clicks == 1 && !scroll_view_handle_gesture(&root, &inside));

	box.hit_test = hit_no_view;
	click_at(&root, 180, 180);
	assert(clipped_clicks == 2 && scroll_view_handle_gesture(&root, &inside) && scroll.y.position == 40);
	view_destroy(&root);
	printf("PASS: %s\n", __func__);
}

static int hidden_updates;

static bool SDLCALL count_update(View *view, Uint64 now, Uint64 *next) {
	(void)view;
	(void)now;
	(void)next;
	hidden_updates++;
	return false;
}

// 与 NSView 和 NSStackView 相同：隐藏的视图不显示、不响应，也不占位置。
static void test_hidden(void) {
	Renderer r = {0};
	View root, stack, boxes[3];
	view_init(&root);
	init_box(&root, 200, 200);
	view_init(&stack);
	stack.spacing = 10;
	view_add_subview(&root, &stack);
	for (int i = 0; i < 3; i++) {
		init_box(&boxes[i], 50, 20);
		view_add_subview(&stack, &boxes[i]);
	}
	boxes[1].update = count_update;
	view_layout(&root);
	assert(stack.height == 80 && boxes[2].y == 60);
	boxes[1].hidden = true;
	view_set_needs_layout(&boxes[1]);
	bool ok = view_layout_if_needed(&root) && view_prepare_draw(&root, &r);
	assert(ok && stack.height == 50 && boxes[2].y == 30 && r.view_count == 3);
	assert(view_hit_test(&root, (SDL_FPoint){10, 35}) == &boxes[2] && view_hit_test(&root, (SDL_FPoint){10, 25}) == &stack);
	Uint64 next;
	hidden_updates = 0;
	view_update(&root, 1, &next);
	assert(!hidden_updates);
	// 外层隐藏时，里面的也一样。全部隐藏时不留下间距。
	boxes[1].hidden = false;
	stack.hidden = true;
	ok = view_prepare_draw(&root, &r);
	view_update(&root, 1, &next);
	assert(ok && r.view_count == 1 && !hidden_updates && view_hit_test(&root, (SDL_FPoint){10, 10}) == &root);
	stack.hidden = false;
	for (int i = 0; i < 3; i++) boxes[i].hidden = true;
	view_layout(&root);
	assert(stack.height == 0);
	for (int i = 0; i < 3; i++) boxes[i].hidden = false;
	view_layout(&root);
	view_update(&root, 1, &next);
	assert(stack.height == 80 && hidden_updates == 1);

	// 子视图超出的部分显示出来，但是点不到。
	boxes[0].width = 20;
	View child;
	init_box(&child, 40, 10);
	view_add_subview(&boxes[0], &child);
	view_layout(&root);
	child.width = 40;
	assert(view_hit_test(&root, (SDL_FPoint){10, 5}) == &child && view_hit_test(&root, (SDL_FPoint){30, 5}) == &stack);
	renderer_deinit(&r);
	view_destroy(&root);

	// 隐藏之后位置改变，再次显示时直接出现在新的位置。
	AnimationStage stage;
	stage_init(&stage);
	stage.box.transition = 0;
	stage_draw(&stage, 0);
	float from = stage.shown_box.x;
	stage.box.hidden = true;
	stage_draw(&stage, 0.5);
	animation_begin(&stage.root, ANIMATION_LINEAR(1));
	stage.box.hidden = false;
	stage.root.padding.left += 60;
	animation_end();
	stage_draw(&stage, 1);
	stage_draw(&stage, 1.1);
	assert(stage.shown_box.x == stage.box.x && stage.box.x != from);
	stage_destroy(&stage);
	printf("PASS: %s\n", __func__);
}

// 参数与系统的 NSGlassEffectView 一致，数值在 macOS 27 上读取。
static void test_glass_values(void) {
	GlassEffect effect = {0};
	GlassValues v = glass_get_values(&effect, 320, 200, true);
	assert(v.refraction == 60 && v.height == 20 && v.frost == 0 && v.fill_opacity == 0 && v.black == 0.4f && v.white == 1.03f && v.saturation == 1.2f);
	assert(is_close(v.shadow_opacity, 0.12f, 1e-4f) && v.shadow_radius == 24 && v.highlight > 0);
	v = glass_get_values(&effect, 160, 44, true); // 小的更轻薄
	assert(v.refraction == 22 && v.height == 11 && v.blur_far == 0 && is_close(v.shadow_opacity, 0.012f, 1e-4f) && v.shadow_radius == 4);
	v = glass_get_values(&effect, 100, 260, true);
	assert(v.refraction == 50 && is_close(v.shadow_radius, 11.5f, 0.05f));
	effect.tint_amount = 1;
	v = glass_get_values(&effect, 320, 200, true);
	assert(v.frost == 1 && v.fill_opacity == 0.5f);
	v = glass_get_values(&effect, 320, 200, false); // 窗口没有激活
	assert(v.highlight == 0 && v.shadow_opacity == 0 && v.white == 0.96f);
	effect = (GlassEffect){.style = GLASS_STYLE_CLEAR};
	v = glass_get_values(&effect, 160, 44, true);
	assert(is_close(v.refraction, 28.6f, 0.01f) && v.black == 0.125f && v.white == 1.08f && v.saturation == 1.06f && v.shadow_opacity == 0);
	printf("PASS: %s\n", __func__);
}

static bool is_tint(SDL_FColor color, float r, float g, float b, float tolerance) {
	return is_close(color.r, r, tolerance) && is_close(color.g, g, tolerance) && is_close(color.b, b, tolerance);
}

// 数值从系统中直接读取。
static void test_glass_tint(void) {
	SDL_FColor low, high;
	glass_get_tint((SDL_Color){0, 122, 255, 128}, false, &low, &high);
	assert(is_tint(low, 0, 0.2502f, 0.6f, 0.002f) && is_tint(high, 0, 0.4784f, 1, 0.002f) && is_close(high.a, 0.502f, 0.001f));
	glass_get_tint((SDL_Color){128, 64, 32, 255}, false, &low, &high);
	assert(is_tint(low, 0.2923f, 0.124f, 0.0399f, 0.002f) && is_tint(high, 0.502f, 0.251f, 0.1255f, 0.002f));
	glass_get_tint((SDL_Color){255, 204, 0, 255}, false, &low, &high);
	assert(is_tint(low, 0.6f, 0.4659f, 0, 0.002f));
	glass_get_tint((SDL_Color){175, 82, 222, 255}, false, &low, &high);
	assert(is_tint(low, 0.4124f, 0.0209f, 0.6103f, 0.01f));
	glass_get_tint((SDL_Color){255, 255, 255, 255}, false, &low, &high);
	assert(is_tint(low, 0.9375f, 0.9375f, 0.9375f, 0.001f) && is_tint(high, 1.25f, 1.25f, 1.25f, 0.001f));
	glass_get_tint((SDL_Color){60, 120, 60, 255}, true, &low, &high);
	assert(is_tint(low, 0.2278f, 0.4604f, 0.2278f, 0.002f) && is_tint(high, 0.2778f, 0.5280f, 0.2778f, 0.002f));
	glass_get_tint((SDL_Color){0, 122, 255, 255}, true, &low, &high);
	assert(is_tint(low, -0.0306f, 0.4651f, 1.0056f, 0.03f) && is_tint(high, 0.1736f, 0.5536f, 0.9681f, 0.01f));
	printf("PASS: %s\n", __func__);
}

static void test_glass_effect_view(void) {
	Renderer r = {0};
	View root;
	view_init(&root);
	init_box(&root, 300, 200);
	root.axis = AXIS_HORIZONTAL;
	root.spacing = 10;
	GlassEffectContainerView container;
	glass_effect_container_view_init(&container);
	container.base.axis = AXIS_HORIZONTAL;
	container.base.spacing = 6;
	GlassEffectView glasses[3];
	for (int i = 0; i < 3; i++) {
		glass_effect_view_init(&glasses[i]);
		View *view = &glasses[i].base;
		view->sizing_rule_horizontal = view->sizing_rule_vertical = SIZING_RULE_FIXED;
		view->width = view->height = 40;
		view->corner_radius = (CornerRadii){20, 20, 20, 20};
		view_add_subview(i < 2 ? &container.base : &root, view);
	}
	view_add_subview(&root, &container.base);
	view_layout(&root);
	// 单独的一块，以及合并的两块。
	bool ok = view_prepare_draw(&root, &r);
	const GlassItem *items = r.list.glasses;
	assert(ok && r.list.glass_count == 2 && items[0].is_liquid && items[0].liquid.count == 1 && items[1].liquid.count == 2);
	assert(items[1].liquid.rects[1][0] == glasses[1].base.x && items[1].liquid.radii[0][0] == 20 && items[1].bounds.w == 86);
	assert(items[0].region.w > items[0].bounds.w && items[0].liquid.refraction == 20);
	// 间距越大，连接的范围也越大，需要画的范围随之扩大。
	glass_effect_container_view_set_spacing(&container, 12);
	ok = view_prepare_draw(&root, &r);
	assert(ok && r.list.glasses[1].liquid.smoothness == 24 && r.list.glasses[1].bounds.w > 86);
	// 旋转过的单独画。
	glasses[1].base.rotation = 10;
	ok = view_prepare_draw(&root, &r);
	assert(ok && r.list.glass_count == 3);
	glasses[1].base.hidden = true;
	glasses[0].base.hidden = true;
	ok = view_prepare_draw(&root, &r);
	assert(ok && r.list.glass_count == 1);
	renderer_deinit(&r);
	view_destroy(&root);
	printf("PASS: %s\n", __func__);
}
