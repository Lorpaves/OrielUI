#pragma once
#include "Graphics/Transform.h"
#include "test_filter.h"

static bool point_is(SDL_FPoint point, float x, float y) {
	return is_close(point.x, x, 2e-3f) && is_close(point.y, y, 2e-3f);
}

static void test_transform_matrix(void) {
	// 数值由 CALayer 的 transform.transform.rotation.x、rotation.y、rotation.z 设为 0.3、0.5、0.7 弧度得到，m34 为 -1/500。
	const float degrees = 180 / SDL_PI_F;
	Transform parts = {.scale_x = 1, .scale_y = 1, .rotation_x = 0.3f * degrees, .rotation_y = 0.5f * degrees, .rotation = 0.7f * degrees, .perspective = 500};
	TransformMatrix t = transform_get_matrix(&parts);
	assert(is_close(t.x.x, 0.67121f, 1e-4f) && is_close(t.x.y, 0.56535f, 1e-4f) && is_close(t.y.x, -0.50708f, 1e-4f) && is_close(t.y.y, 0.82195f, 1e-4f));
	assert(is_close(t.tilt_x, 0.47943f / 500, 1e-6f) && is_close(t.tilt_y, -0.25934f / 500, 1e-6f));
	// 先缩放，再旋转，最后平移。
	parts = (Transform){.scale_x = 2, .scale_y = 1, .rotation = 0.7f * degrees, .translation = {10, 0}};
	t = transform_get_matrix(&parts);
	assert(is_close(t.x.x, 1.52968f, 1e-4f) && is_close(t.x.y, 1.28844f, 1e-4f) && is_close(t.y.x, -0.64422f, 1e-4f) && t.translation.x == 10);

	// 近大远小：绕竖轴转 60 度，左边离观看者近 86.6。
	SDL_FPoint point;
	parts = (Transform){.scale_x = 1, .scale_y = 1, .rotation_y = 60, .perspective = 400};
	t = transform_get_matrix(&parts);
	bool ok = transform_apply(&t, (SDL_FPoint){-100, 50}, &point);
	assert(ok && point_is(point, -50 / (1 - 0.2165064f), 50 / (1 - 0.2165064f)));
	ok = transform_apply(&t, (SDL_FPoint){100, 50}, &point);
	assert(ok && point_is(point, 50 / 1.2165064f, 50 / 1.2165064f));
	parts.perspective = 0; // 没有透视时只是变窄
	t = transform_get_matrix(&parts);
	transform_apply(&t, (SDL_FPoint){-100, 50}, &point);
	assert(point_is(point, -50, 50));

	// 正着算再反着算，回到原来的点。合在一起与依次变换相同。
	Uint64 seed = 5;
	for (int i = 0; i < 2000; i++) {
		Transform random[2];
		TransformMatrix made[2];
		for (int k = 0; k < 2; k++) {
			random[k] = (Transform){
				.scale_x = 0.5f + SDL_randf_r(&seed), .scale_y = 0.5f + SDL_randf_r(&seed), .rotation_x = SDL_randf_r(&seed) * 100 - 50,
				.rotation_y = SDL_randf_r(&seed) * 100 - 50, .rotation = SDL_randf_r(&seed) * 360,
				.translation = {SDL_randf_r(&seed) * 60 - 30, SDL_randf_r(&seed) * 60 - 30}, .perspective = i % 3 ? 400 + SDL_randf_r(&seed) * 600 : 0
			};
			made[k] = transform_get_matrix(&random[k]);
		}
		SDL_FPoint from = {SDL_randf_r(&seed) * 100 - 50, SDL_randf_r(&seed) * 100 - 50}, once, back, twice, together, anchor = {30, -20};
		ok = transform_apply(&made[0], from, &once) && transform_invert(&made[0], once, &back);
		assert(ok && is_close(back.x, from.x, 0.02f) && is_close(back.y, from.y, 0.02f));
		ok = transform_apply(&made[1], (SDL_FPoint){anchor.x + once.x, anchor.y + once.y}, &twice);
		TransformMatrix both = transform_concat(&made[1], &made[0], anchor);
		transform_apply(&both, (SDL_FPoint){anchor.x + from.x, anchor.y + from.y}, &together);
		assert(!ok || (is_close(twice.x, together.x, 0.02f) && is_close(twice.y, together.y, 0.02f)));
	}

	// 侧对着时没有对应的点，在身后时看不见。
	parts = (Transform){.scale_x = 1, .scale_y = 1, .rotation_y = 90};
	t = transform_get_matrix(&parts);
	assert(!transform_invert(&t, (SDL_FPoint){0, 0}, &point));
	parts.perspective = 100;
	t = transform_get_matrix(&parts);
	assert(!transform_apply(&t, (SDL_FPoint){-150, 0}, &point) && transform_apply(&t, (SDL_FPoint){150, 0}, &point));

	// 正反面。镜像不算背面。
	const struct { float x, y, z, scale; bool away; } faces[] = {
		{0, 0, 180, 1, false}, {0, 80, 0, 1, false}, {0, 100, 0, 1, true}, {180, 0, 0, 1, true}, {180, 180, 0, 1, false}, {0, 0, 0, -1, false}, {0, 180, 0, -1, true}
	};
	for (size_t i = 0; i < SDL_arraysize(faces); i++) {
		parts = (Transform){.scale_x = faces[i].scale, .scale_y = 1, .rotation_x = faces[i].x, .rotation_y = faces[i].y, .rotation = faces[i].z, .perspective = i % 2 ? 500 : 0};
		assert(transform_faces_away(&parts) == faces[i].away);
	}
	printf("PASS: %s\n", __func__);
}

static void test_view_translation(void) {
	Renderer r = {0};
	View root, box, child;
	init_box(&root, 200, 200);
	init_box(&box, 40, 40);
	init_box(&child, 10, 10);
	view_add_subview(&root, &box);
	view_add_subview(&box, &child);
	view_layout(&root);
	// 只有平移时不需要离屏纹理，也不影响布局。
	box.transform.translation = (SDL_FPoint){100, 50};
	bool ok = view_prepare_draw(&root, &r);
	assert(ok && !r.list.group_count && r.views[1].rect[0] == 100 && r.views[1].rect[1] == 50 && r.views[2].rect[0] == child.x + 100 && box.x == 0);
	assert(view_hit_test(&root, (SDL_FPoint){120, 85}) == &box && view_hit_test(&root, (SDL_FPoint){20, 35}) == &root);
	assert(point_is(view_convert_to_root(&child, (SDL_FPoint){child.x, child.y}), child.x + 100, child.y + 50));
	// 移到屏幕以外时跳过，移回来时重新画。
	box.x = child.x = -300;
	box.transform.translation.x = 0;
	ok = view_prepare_draw(&root, &r);
	assert(ok && box.internal.drawn_bounds.x == -300);
	box.transform.translation.x = 310;
	ok = view_prepare_draw(&root, &r);
	assert(ok && r.view_count == 3 && box.internal.drawn_bounds.x == 10);
	renderer_deinit(&r);
	view_destroy(&root);
	printf("PASS: %s\n", __func__);
}

static void test_view_anchor(void) {
	Renderer r = {0};
	View root, box;
	init_box(&root, 300, 300);
	init_box(&box, 100, 60);
	view_add_subview(&root, &box);
	view_layout(&root);
	box.x = 100;
	box.y = 100;
	// 改变锚点不会移动视图，旋转和缩放时锚点不动。
	const SDL_FPoint anchors[] = {{0.5f, 0.5f}, {0, 0}, {1, 1}, {0.5f, 1}, {-0.5f, 2}};
	for (size_t i = 0; i < SDL_arraysize(anchors); i++) {
		box.anchor_point = anchors[i];
		SDL_FPoint fixed = {100 + 100 * anchors[i].x, 100 + 60 * anchors[i].y};
		box.transform.rotation = 0;
		box.transform.scale_x = 1;
		assert(point_is(view_convert_to_root(&box, (SDL_FPoint){120, 130}), 120, 130));
		box.transform.rotation = 37;
		box.transform.scale_x = 1.5f;
		assert(point_is(view_convert_to_root(&box, fixed), fixed.x, fixed.y));
		SDL_FPoint shown = view_convert_to_root(&box, (SDL_FPoint){130, 110});
		assert(point_is(view_convert_from_root(&box, shown), 130, 110) && view_hit_test(&root, shown) == &box);
	}
	// 绕左上角转 90 度，占据它左边的 60 × 100。
	box.anchor_point = (SDL_FPoint){0, 0};
	box.transform.rotation = 90;
	box.transform.scale_x = 1;
	bool ok = view_prepare_draw(&root, &r);
	const SDL_FRect bounds = box.internal.drawn_bounds;
	assert(ok && r.list.group_count == 1 && r.list.groups[0].vertex_count == 6);
	assert(is_close(bounds.x, 40, 1e-3f) && is_close(bounds.y, 100, 1e-3f) && is_close(bounds.w, 60, 1e-3f) && is_close(bounds.h, 100, 1e-3f));
	renderer_deinit(&r);
	view_destroy(&root);
	printf("PASS: %s\n", __func__);
}

static void test_view_perspective(void) {
	Renderer r = {0};
	View root, box, front, back;
	init_box(&root, 600, 600);
	init_box(&box, 200, 200);
	view_add_subview(&root, &box);
	view_layout(&root);
	box.x = box.y = 200;
	box.transform.rotation_y = 50;
	box.transform.perspective = 400;
	bool ok = view_prepare_draw(&root, &r);
	const RenderGroup *group = &r.list.groups[0];
	assert(ok && r.list.group_count == 1 && group->vertex_count > 6 && group->vertex_count % 6 == 0);
	// 每个小格的顶点都在准确的位置，格子中间与准确的位置相差很小。
	TransformMatrix transform = view_get_matrix(&box);
	float worst = 0;
	for (Uint32 i = 0; i < group->vertex_count; i += 3) {
		const TextVertex *v = &r.list.vertices[group->first_vertex + i];
		SDL_FPoint middle = {0}, uv = {0}, exact;
		for (int k = 0; k < 3; k++) {
			middle = (SDL_FPoint){middle.x + v[k].pos.x / 3, middle.y + v[k].pos.y / 3};
			uv = (SDL_FPoint){uv.x + v[k].uv.x / 3, uv.y + v[k].uv.y / 3};
		}
		transform_apply(&transform, (SDL_FPoint){
			((float)group->bounds.x + uv.x * (float)group->bounds.w) / group->scale - 300, ((float)group->bounds.y + uv.y * (float)group->bounds.h) / group->scale - 300
		}, &exact);
		worst = SDL_max(worst, SDL_max(SDL_fabsf(exact.x + 300 - middle.x), SDL_fabsf(exact.y + 300 - middle.y)));
	}
	assert(worst < 0.25f);
	// 点击按看到的位置。左边更近，所以更高。
	assert(view_hit_test(&root, view_convert_to_root(&box, (SDL_FPoint){203, 203})) == &box && view_convert_to_root(&box, (SDL_FPoint){200, 200}).y < 200);
	assert(view_hit_test(&root, (SDL_FPoint){205, 300}) == &root && view_convert_to_root(&box, (SDL_FPoint){400, 200}).y > 200);
	// 正好侧对着时看不见，也点不到。
	box.transform.rotation_y = 90;
	box.transform.perspective = 0;
	ok = view_prepare_draw(&root, &r);
	assert(ok && !r.list.group_count && view_hit_test(&root, (SDL_FPoint){300, 300}) == &root);

	// 有两面的卡片：背对着的一面不显示，也不挡住另一面。
	init_box(&front, 200, 200);
	init_box(&back, 200, 200);
	view_add_subview(&root, &back);
	view_add_subview(&root, &front);
	box.hidden = true;
	front.x = front.y = back.x = back.y = 200;
	front.double_sided = back.double_sided = false;
	for (int angle = 0; angle < 360; angle += 30) {
		front.transform.rotation_y = (float)angle;
		back.transform.rotation_y = (float)angle + 180;
		ok = view_prepare_draw(&root, &r);
		bool edge = angle == 90 || angle == 270, turned = angle > 90 && angle < 270;
		assert(ok && r.view_count == (edge ? 1u : 2u));
		assert(view_hit_test(&root, (SDL_FPoint){300, 300}) == (edge ? &root : turned ? &back : &front));
	}
	renderer_deinit(&r);
	view_destroy(&root);
	printf("PASS: %s\n", __func__);
}

static struct { float rotation_y, perspective; SDL_FPoint translation, anchor; } shown_transform;

static bool SDLCALL record_transform(const View *view, ViewDrawContext *ctx) {
	(void)ctx;
	shown_transform.rotation_y = view->transform.rotation_y;
	shown_transform.perspective = view->transform.perspective;
	shown_transform.translation = view->transform.translation;
	shown_transform.anchor = view->anchor_point;
	return true;
}

static void test_transform_animation(void) {
	Renderer *r = renderer_create();
	View root, box;
	init_box(&root, 400, 400);
	init_box(&box, 100, 100);
	override_class(&box)->draw_content = record_transform;
	view_add_subview(&root, &box);
	view_layout(&root);
	mask_draw(&root, r, 0);
	animation_begin(&root, ANIMATION_LINEAR(1));
	box.transform.rotation_y = 60;
	box.transform.perspective = 500;
	box.transform.translation = (SDL_FPoint){200, 100};
	box.anchor_point = (SDL_FPoint){0, 1};
	animation_end();
	mask_draw(&root, r, 1);
	assert(shown_transform.perspective == 0 && shown_transform.rotation_y == 0);
	mask_draw(&root, r, 1.5);
	// 透视按距离的倒数变化，从很远开始，不会经过眼前。
	assert(is_close(shown_transform.perspective, 1000, 0.5f) && is_close(shown_transform.rotation_y, 30, 1e-2f));
	assert(point_is(shown_transform.translation, 100, 50) && point_is(shown_transform.anchor, 0.25f, 0.75f) && box.transform.perspective == 500);
	// 途中以看到的位置为准。
	SDL_FPoint center = {25 + 100, 75 + 50};
	assert(view_hit_test(&root, center) == &box && view_hit_test(&root, (SDL_FPoint){20, 20}) == &root);
	mask_draw(&root, r, 2.1);
	assert(shown_transform.perspective == 500 && shown_transform.rotation_y == 60 && !box.internal.animator);
	view_destroy(&root);
	renderer_destory(r);
	printf("PASS: %s\n", __func__);
}
