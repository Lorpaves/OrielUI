#pragma once
#include "Controls/Button.h"
#include "Controls/GlassEffectView.h"
#include "Controls/Image.h"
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
	root.background.color.a = box.background.color.a = 0;
	child.background = background_color((SDL_Color){255, 0, 0, 255});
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
	assert(ok && r.view_count == 1 && box.internal.drawn_bounds.y + box.internal.drawn_bounds.h > 25);
	// 外层的组包含阴影，否则会被截掉。
	box.y = child.y = 10;
	root.opacity = 0.5f;
	root.background = background_color((SDL_Color){255, 255, 255, 255});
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

static void SDLCALL count_clipped_click(Button *button, void *context) {
	(void)button;
	(void)context;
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
	button_set_action(&button, count_clipped_click, NULL, NULL);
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
	override_class(&label.base)->draw_content = record_text;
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
	panel.background = background_material(material_get(MATERIAL_HUD, true));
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
	panel.transform.rotation = 90;
	root.opacity = 0.5f;
	ok = view_prepare_draw(&root, &r);
	assert(ok && r.list.glass_count == 1 && r.list.group_count == 2 && r.list.groups[0].has_glass && r.list.groups[1].has_glass);
	glass = &r.list.glasses[0];
	capture = &r.list.vertices[glass->first_vertex];
	assert(glass->group == 2 && is_close(capture[0].uv.x, 95, 0.01f) && is_close(capture[0].uv.y, 25, 0.01f));
	assert(is_close(capture[2].uv.x, 65, 0.01f) && is_close(capture[2].uv.y, 85, 0.01f));

	// 在画面以外时不需要模糊。
	root.opacity = 1;
	panel.transform.rotation = 0;
	panel.y = child.y = -100;
	ok = view_prepare_draw(&root, &r);
	assert(ok && !r.list.glass_count);
	panel.y = 40;
	panel.background = (Background){0};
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

// 与 NSView 相同：空容器会挡住下面的视图，用 hit_test 可以让空白处或全部不响应。
static void test_overlay_events(void) {
	View root, box, panel;
	view_init(&root);
	init_box(&root, 200, 200);
	override_class(&root)->layout_subviews = layout_stacked;
	ScrollView scroll;
	scroll_view_init(&scroll);
	Button button;
	button_init(&button, "");
	button_set_action(&button, count_clipped_click, NULL, NULL);
	button.base.sizing_rule_horizontal = button.base.sizing_rule_vertical = SIZING_RULE_FIXED;
	button.base.width = 200;
	button.base.height = 500;
	view_add_subview(&scroll.base, &button.base);
	view_add_subview(&root, &scroll.base);
	view_init(&box);
	box.alignment_x = box.alignment_y = 1;
	view_add_subview(&root, &box);
	init_box(&panel, 60, 40);
	panel.background = background_material(material_get(MATERIAL_HUD, false));
	view_add_subview(&box, &panel);
	view_layout(&root);
	const ScrollGesture outside = {.phase = SCROLL_PHASE_WHEEL, .x = 50, .y = 50, .dy = 20, .time = 1};
	const ScrollGesture inside = {.phase = SCROLL_PHASE_WHEEL, .x = 180, .y = 180, .dy = 20, .time = 1};
	const SDL_FPoint blank = {50, 50}, popup = {180, 180};
	clipped_clicks = 0;
	click_at(&root, 50, 50);
	assert(box.width == 200 && view_hit_test(&root, blank) == &box && view_hit_test(&root, popup) == &panel);
	assert(!clipped_clicks && !view_send_scroll(&root, &outside));

	static const ViewResponder passes_blank = {.hit_test = hit_only_subviews};
	box.responder = &passes_blank;
	assert(view_hit_test(&root, blank) == &button.base && view_hit_test(&root, popup) == &panel && !view_hit_test(&root, (SDL_FPoint){300, 50}));
	click_at(&root, 50, 50);
	assert(clipped_clicks == 1 && view_send_scroll(&root, &outside) && scroll.y.position == 20);
	click_at(&root, 180, 180);
	assert(clipped_clicks == 1 && !view_send_scroll(&root, &inside));

	box.user_interaction_enabled = false;
	click_at(&root, 180, 180);
	assert(clipped_clicks == 2 && view_send_scroll(&root, &inside) && scroll.y.position == 40);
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
	override_class(&boxes[1])->update = count_update;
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
	assert(v.rim_width == 0.5f && is_close(v.rim_threshold, -0.5f, 1e-3f) && v.rim_curve == 0 && v.rim_shade == 0.1875f); // 暗边连成一圈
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

// 红、绿、蓝、黄等颜色在亮度的分界处两侧，来自系统的玻璃按钮。
static void test_glass_content_color(void) {
	const struct { SDL_Color tint; Uint8 level; } samples[] = {
		{{175, 175, 175, 255}, 255}, {{191, 191, 191, 255}, 0}, {{0, 207, 0, 255}, 255}, {{0, 223, 0, 255}, 0}, {{191, 191, 0, 255}, 255}, {{207, 207, 0, 255}, 0},
		{{255, 159, 159, 255}, 255}, {{255, 175, 175, 255}, 0}, {{175, 175, 255, 255}, 255}, {{191, 191, 255, 255}, 0}, {{255, 143, 255, 255}, 255}, {{255, 159, 255, 255}, 0},
		{{0, 122, 255, 255}, 255}, {{255, 204, 0, 255}, 0}, {{0, 122, 255, 128}, 255}
	};
	for (size_t i = 0; i < SDL_arraysize(samples); i++) {
		for (int dark = 0; dark < 2; dark++) assert(glass_get_content_color(&(GlassEffect){.tint_color = samples[i].tint, .dark = dark}).r == samples[i].level);
	}
	assert(glass_get_content_color(&(GlassEffect){0}).r == 0 && glass_get_content_color(&(GlassEffect){.dark = true}).r == 255);
	// 放大的比例。
	assert(is_close(glass_get_press_scale(44, 44), 0.0569f, 2e-4f) && is_close(glass_get_press_scale(100, 50), 0.025f, 2e-4f));
	assert(is_close(glass_get_press_scale(400, 44), 0.0056f, 2e-4f) && is_close(glass_get_press_scale(200, 200), 0.0099f, 2e-4f) && glass_get_press_scale(0, 0) == 0);
	// 跟随系统时换成 0–1 的数值，自己指定的不变。
	float amount = glass_resolve((GlassEffect){.tint_amount = GLASS_TINT_SYSTEM}).tint_amount;
	assert(amount >= 0 && amount <= 1 && glass_resolve((GlassEffect){.tint_amount = 0.3f}).tint_amount == 0.3f);
	printf("PASS: %s\n", __func__);
}

static void send_button(View *root, float x, float y, bool down) {
	SDL_Event event = {.type = down ? SDL_EVENT_MOUSE_BUTTON_DOWN : SDL_EVENT_MOUSE_BUTTON_UP};
	event.button.button = SDL_BUTTON_LEFT;
	event.button.x = x;
	event.button.y = y;
	view_handle_event(root, &event);
}

static void SDLCALL count_glass_click(Button *button, void *context) {
	(void)button;
	(*(int *)context)++;
}

// 按住时放大并变暗，松开后恢复。文字颜色跟随染色和深浅，并带动画。
static void test_glass_button(void) {
	Renderer r = {0};
	View root;
	view_init(&root);
	init_box(&root, 300, 200);
	Button button;
	int clicks = 0;
	button_init(&button, ""); // 没有窗口时不能画文字
	button_set_bezel_style(&button, BEZEL_STYLE_GLASS);
	button.glass.tint_amount = 0;
	button_set_action(&button, count_glass_click, &clicks, NULL);
	View *view = &button.base;
	view->sizing_rule_horizontal = view->sizing_rule_vertical = SIZING_RULE_FIXED;
	view->width = 100;
	view->height = 40;
	view_add_subview(&root, view);
	view_layout(&root);
	Uint64 now = SDL_NS_PER_SECOND, next;
	view_update(&root, now, &next);
	bool ok = view_prepare_draw(&root, &r);
	const LiquidUniform *liquid = &r.list.glasses[0].liquid;
	assert(ok && r.list.glass_count == 1 && r.list.group_count == 0 && liquid->pressed == 0 && liquid->rects[0][2] == 100);
	assert(button.label.text_color.r == 0 && button.label.text_color.a == 255);
	send_button(&root, view->x + 30, view->y + 20, true);
	for (int i = 0; i < 90; i++) { // 每次绘制后才开始计时
		view_update(&root, now += SDL_NS_PER_SECOND / 60, &next);
		ok = ok && view_prepare_draw(&root, &r);
	}
	liquid = &r.list.glasses[0].liquid;
	assert(ok && liquid->pressed == 1 && is_close(liquid->rects[0][2], 102.5f, 0.02f) && is_close(liquid->press[0][3], -GLASS_PRESS_SHADE, 1e-3f));
	assert(is_close(liquid->press[0][0], view->x + 30, 0.01f) && r.list.group_count == 1 && r.list.groups[0].transformed); // 文字一起放大
	assert(view->transform.scale_x == 1 && view->width == 100);
	send_button(&root, view->x + 30, view->y + 20, false);
	for (int i = 0; i < 120; i++) {
		view_update(&root, now += SDL_NS_PER_SECOND / 60, &next);
		ok = ok && view_prepare_draw(&root, &r);
	}
	liquid = &r.list.glasses[0].liquid;
	assert(ok && clicks == 1 && liquid->rects[0][2] == 100 && liquid->press[0][3] == 0 && r.list.group_count == 0);
	// 染色时文字从黑色变为白色，途中为灰色。颜色按看起来的明暗过渡，一半时略低于 128。
	animation_begin(&root, ANIMATION_LINEAR(1));
	button.glass.tint_color = (SDL_Color){0, 122, 255, 255};
	animation_end();
	ok = view_prepare_draw(&root, &r);
	view_update(&root, now += SDL_NS_PER_SECOND / 60, &next);
	view_update(&root, now += SDL_NS_PER_SECOND / 2, &next);
	animation_commit(&root, true);
	animation_present(&root, true);
	Uint8 middle = button.label.text_color.r, tint = button.shown_glass.tint_color.a;
	animation_restore(&root, true);
	assert(ok && middle > 60 && middle < 150 && tint > 100 && tint < 155 && button.label.text_color.r == 255);
	button.content_tint_color = (SDL_Color){1, 2, 3, 255}; // 自己指定
	ok = view_prepare_draw(&root, &r);
	assert(ok && button.label.text_color.g == 2);
	renderer_deinit(&r);
	view_destroy(&root);
	printf("PASS: %s\n", __func__);
}

// 画出来的第 index 个像素取自图片的什么位置，单位为像素，0 为第一个像素的中心。
static float sample_axis(const ImageAxis *axis, float length, int index, int size, float scale) {
	ImageSpan spans[64];
	assert(image_axis_split(axis, length, NULL) <= 64);
	int count = image_axis_split(axis, length, spans);
	float at = ((float)index + 0.5f) / scale;
	for (int i = 0; i < count; i++) {
		if (at < spans[i].start || at >= spans[i].end) continue;
		return (spans[i].from + (spans[i].to - spans[i].from) * (at - spans[i].start) / (spans[i].end - spans[i].start)) * (float)size - 0.5f;
	}
	return -1;
}

// 第 x 列的颜色为 x。
static SDL_Surface *create_numbered(int size) {
	SDL_Surface *surface = SDL_CreateSurface(size, size, SDL_PIXELFORMAT_RGBA32);
	for (int y = 0; y < size; y++) {
		for (int x = 0; x < size; x++) SDL_WriteSurfacePixel(surface, x, y, (Uint8)x, (Uint8)y, 0, 255);
	}
	return surface;
}

// 结果来自 NSImage：每个像素取自原图的第几列。
static void test_dynamic_color(void) {
	// 数值与 NSColor 相同，普通颜色不变。
	SDL_Color light = color_resolve(COLOR_SECONDARY_LABEL, false), dark = color_resolve(COLOR_SECONDARY_LABEL, true);
	assert(light.r == 0 && light.a == 127 && dark.r == 255 && dark.a == 140);
	assert(color_resolve((SDL_Color){1, 2, 3, 4}, true).b == 3 && COLOR_LABEL.a);
	SDL_Color off = COLOR_LABEL, faint = color_with_alpha(COLOR_LABEL, 0.2f);
	off.a = 0; // 设为 0 后不再显示
	assert(!color_is_dynamic(off) && color_resolve(off, true).a == 0);
	assert(color_is_dynamic(faint) && color_resolve(faint, false).a == 51 && color_resolve(faint, true).r == 255 && color_resolve(faint, true).a == 51);
	SDL_Color own = color_create_dynamic((SDL_Color){10, 20, 30, 255}, COLOR_LINK), same = color_create_dynamic((SDL_Color){10, 20, 30, 255}, COLOR_LINK);
	assert(color_is_dynamic(own) && SDL_memcmp(&own, &same, sizeof own) == 0 && color_resolve(own, false).g == 20 && color_resolve(own, true).r == 65);
	assert(color_resolve(COLOR_ACCENT, false).a == 255);
	const Gradient fixed = {.stop_count = 2, .stops = {{.color = {1, 1, 1, 255}}, {.color = {2, 2, 2, 255}}}};
	Gradient dynamic = fixed, copy;
	dynamic.stops[1].color = own;
	assert(gradient_resolve(&fixed, true, &copy) == &fixed && gradient_resolve(&dynamic, true, &copy) == &copy && copy.stops[1].color.r == 65 && copy.stops[0].color.r == 1);
	assert(material_resolve(material_get_dynamic(MATERIAL_HUD), true) == material_get(MATERIAL_HUD, true) && material_resolve(material_get(MATERIAL_HUD, false), true) == material_get(MATERIAL_HUD, false));
	printf("PASS: %s\n", __func__);
}

// 外观由最近的一个设置了的视图决定，包括渐变、边框和阴影。
static void test_appearance(void) {
	Renderer r = {0};
	View root, panel, child;
	view_init(&root);
	init_box(&root, 200, 200);
	init_box(&panel, 100, 100);
	init_box(&child, 50, 50);
	root.background = child.background = background_color(COLOR_WINDOW_BACKGROUND);
	const Gradient gradient = {.end = {1, 0}, .stop_count = 2, .stops = {{.color = COLOR_WINDOW_BACKGROUND}, {.color = {9, 9, 9, 255}}}};
	panel.background = background_gradient(&gradient);
	panel.appearance = APPEARANCE_DARK;
	child.border = (Border){.width = 1, .color = COLOR_TEXT};
	child.shadow = (Shadow){.color = COLOR_TEXT, .radius = 2, .opacity = 1};
	view_add_subview(&root, &panel);
	view_add_subview(&panel, &child);
	view_layout(&root);
	bool ok = view_prepare_draw(&root, &r);
	const float black = 30 / 255.0f;
	assert(ok && !view_is_dark(&root) && view_is_dark(&child) && r.view_count == 3 && r.shadow_count == 1);
	assert(r.views[0].color[0] == 1 && is_close(r.views[2].color[0], black, 1e-4f) && r.views[2].border_color[0] == 1 && r.shadows[0].color[0] == 1);
	assert(is_close(r.list.gradients[0].colors[0][0], black, 1e-4f));
	child.appearance = APPEARANCE_LIGHT;
	ok = view_prepare_draw(&root, &r);
	assert(ok && r.views[2].color[0] == 1 && r.views[2].border_color[0] == 0);
	// 改变外观可以带动画，视图中的颜色保持为动态颜色。
	Uint64 now = SDL_NS_PER_SECOND, next;
	animation_begin(&root, ANIMATION_LINEAR(1));
	root.appearance = APPEARANCE_DARK;
	animation_end();
	ok = view_prepare_draw(&root, &r);
	view_update(&root, now, &next);
	view_update(&root, now += SDL_NS_PER_SECOND / 2, &next);
	ok = ok && view_prepare_draw(&root, &r);
	assert(ok && r.views[0].color[0] > 0.3f && r.views[0].color[0] < 0.8f && color_is_dynamic(root.background.color));
	view_update(&root, now += SDL_NS_PER_SECOND, &next);
	ok = view_prepare_draw(&root, &r);
	assert(ok && is_close(r.views[0].color[0], black, 1e-4f));
	SDL_Event event = {.type = SDL_EVENT_SYSTEM_THEME_CHANGED};
	assert(view_handle_event(&root, &event)); // 系统切换后需要重新绘制
	renderer_deinit(&r);
	view_destroy(&root);
	printf("PASS: %s\n", __func__);
}

static void test_image_slices(void) {
	SDL_Surface *source = create_numbered(12), *large = create_numbered(24);
	const struct { SDL_Surface *surface; float low, high, length, scale; int expected[33]; } cases[] = {
		{source, 0, 0, 30, 1, {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 0, 1, 2, 3, 4, 5, -1}},
		{source, 0, 0, 8, 1, {0, 1, 2, 3, 4, 5, 6, 7, -1}},
		{source, 3, 5, 23, 1, {0, 1, 2, 3, 4, 5, 6, 3, 4, 5, 6, 3, 4, 5, 6, 3, 4, 5, 7, 8, 9, 10, 11, -1}},
		{source, 3, 5, 8, 1, {0, 1, 2, 7, 8, 9, 10, 11, -1}},
		{source, 3, 5, 6, 1, {0, 7, 8, 9, 10, 11, -1}}, // 放不下时裁掉左边
		{large, 3, 5, 16, 2, {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, -1}}
	};
	for (size_t i = 0; i < SDL_arraysize(cases); i++) {
		ImageAxis axis = image_axis_create(cases[i].surface->w, 12, cases[i].low, cases[i].high, true);
		SDL_Surface *tiles = image_create_tiles(cases[i].surface, &axis, &axis);
		assert(tiles);
		for (int k = 0; cases[i].expected[k] >= 0; k++) {
			float at = sample_axis(&axis, cases[i].length, k, tiles->w, cases[i].scale);
			Uint8 x, y;
			assert(is_close(at, SDL_roundf(at), 0.01f) && SDL_ReadSurfacePixel(tiles, (int)SDL_lroundf(at), (int)SDL_lroundf(at), &x, &y, NULL, NULL));
			assert(x == cases[i].expected[k] && y == x);
		}
		// 每一段的旁边是相邻的一块，放大后接缝平滑。
		int start = axis.low + axis.padding * 2;
		Uint8 before, first, last;
		assert(axis.padding && SDL_ReadSurfacePixel(tiles, start - 1, 0, &before, NULL, NULL, NULL) && SDL_ReadSurfacePixel(tiles, start, 0, &first, NULL, NULL, NULL) &&
			SDL_ReadSurfacePixel(tiles, start + axis.count - 1, 0, &last, NULL, NULL, NULL));
		assert(first == axis.start && last == axis.start + axis.count - 1 && before == last);
		SDL_DestroySurface(tiles);
	}
	// 拉伸：两端不变，中间不会取到两端的颜色。
	ImageAxis axis = image_axis_create(12, 12, 3, 5, false);
	for (int i = 0; i < 24; i++) {
		float at = sample_axis(&axis, 24, i, 12, 1), expected = i < 3 ? (float)i : i >= 19 ? (float)(i - 12) : SDL_clamp(3 + ((float)(i - 3) + 0.5f) / 4 - 0.5f, 3, 6);
		assert(is_close(at, expected, 0.01f));
	}
	// 两端占满整张图片时，用交界处的像素填充中间。
	axis = image_axis_create(12, 12, 6, 6, false);
	assert(axis.count == 1 && is_close(sample_axis(&axis, 18, 9, 12, 1), 6, 0.01f) && is_close(sample_axis(&axis, 18, 17, 12, 1), 11, 0.01f));
	SDL_DestroySurface(source);
	SDL_DestroySurface(large);
	printf("PASS: %s\n", __func__);
}

// 有子视图的九宫格图片，大小由子视图决定。
static void test_image_bubble(void) {
	View root, content;
	view_init(&root);
	init_box(&root, 300, 200);
	Image image;
	image_init(&image, NULL);
	image.surface = create_numbered(12);
	view_add_subview(&root, &image.base);
	view_layout(&root);
	assert(image.base.width == 12 && image.base.height == 12);
	image.cap_insets = (EdgeInset){.top = 2, .bottom = 4, .left = 3, .right = 5};
	image.base.sizing_rule_horizontal = SIZING_RULE_GROW; // 只变宽，不保持比例
	view_layout(&root);
	assert(image.base.width == 300 && image.base.height == 12);
	image.base.sizing_rule_horizontal = SIZING_RULE_FIT;
	image.base.padding = (EdgeInset){.top = 5, .bottom = 6, .left = 7, .right = 8};
	init_box(&content, 80, 30);
	view_add_subview(&image.base, &content);
	view_layout(&root);
	assert(image.base.width == 95 && image.base.height == 41 && content.x == image.base.x + 7 && content.y == image.base.y + 5);
	image.cap_insets = (EdgeInset){0}; // 普通图片仍然使用自己的大小
	view_layout(&root);
	assert(image.base.width == 27 && image.base.height == 23);
	view_destroy(&root);
	printf("PASS: %s\n", __func__);
}

static void test_inner_shadow(void) {
	Renderer r = {0};
	View root;
	view_init(&root);
	init_box(&root, 100, 80);
	root.border = (Border){.width = 2, .color = {0, 0, 0, 255}};
	root.inner_shadow = (Shadow){.color = {0, 0, 255, 255}, .radius = 6, .offset_x = 1, .offset_y = 3, .opacity = 0.5f};
	view_layout(&root);
	bool ok = view_prepare_draw(&root, &r);
	assert(ok && r.list.command_count == 2 && r.list.commands[0].kind == DRAW_VIEW && r.list.commands[1].kind == DRAW_INNER_SHADOW);
	const ViewInstance *item = &r.list.views[1];
	assert(item->border_color[0] == 1 && item->border_color[1] == 3 && item->border_color[2] == 6 && item->border_width == 2);
	assert(item->opacity == 0.5f && item->color[2] == 1 && item->gradient == 0);
	root.inner_shadow.opacity = 0;
	ok = view_prepare_draw(&root, &r);
	assert(ok && r.list.command_count == 1);
	renderer_deinit(&r);
	view_destroy(&root);
	printf("PASS: %s\n", __func__);
}

static void test_blend_mode(void) {
	Renderer r = {0};
	View root, box, child;
	view_init(&root);
	init_box(&root, 200, 200);
	init_box(&box, 40, 30);
	init_box(&child, 20, 20);
	view_add_subview(&root, &box);
	view_add_subview(&box, &child);
	box.blend_mode = BLEND_MODE_MULTIPLY;
	view_layout(&root);
	bool ok = view_prepare_draw(&root, &r);
	// 子视图和自己作为一个整体混合，只取后面需要的部分。
	assert(ok && r.list.group_count == 1 && r.list.glass_count == 1);
	const RenderGroup *group = &r.list.groups[0];
	const GlassItem *behind = &r.list.glasses[0];
	assert(group->blend_mode == BLEND_MODE_MULTIPLY && group->backdrop == 1 && !group->has_glass && group->end - group->begin >= 1);
	assert(behind->is_blend && behind->region.w == 40 && behind->region.h == 30 && SDL_RectsEqual(&behind->region, &group->bounds));
	// 外层半透明时，外层的组需要等后面的画面画好。
	root.opacity = 0.5f;
	box.transform.rotation = 30;
	ok = view_prepare_draw(&root, &r);
	assert(ok && r.list.group_count == 3 && r.list.groups[0].has_glass && r.list.groups[1].blend_mode && r.list.groups[2].transformed);
	box.blend_mode = BLEND_MODE_NORMAL;
	ok = view_prepare_draw(&root, &r);
	assert(ok && r.list.glass_count == 0 && !r.list.groups[0].has_glass);
	renderer_deinit(&r);
	view_destroy(&root);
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
	assert(items[1].liquid.rects[1][0] == glasses[1].base.x && items[1].liquid.radii[0][0] == 20 && items[1].bounds.w == 88);
	assert(items[0].region.w > items[0].bounds.w && items[0].liquid.refraction == 20);
	// 合并的几块玻璃，阴影都在整块玻璃的下面。
	Uint32 last_shadow = 0, last_glass = 0;
	for (Uint32 i = 0; i < r.list.command_count; i++) {
		if (r.list.commands[i].kind == DRAW_SHADOW) last_shadow = i;
		if (r.list.commands[i].kind == DRAW_GLASS) last_glass = i;
	}
	assert(r.list.shadow_count == 3 && last_shadow < last_glass);
	// 间距越大，连接的范围也越大，需要画的范围随之扩大。
	glass_effect_container_view_set_spacing(&container, 12);
	ok = view_prepare_draw(&root, &r);
	assert(ok && r.list.glasses[1].liquid.smoothness == 12 && r.list.glasses[1].bounds.w > 88);
	// 旋转过的单独画。
	glasses[1].base.transform.rotation = 10;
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
