#pragma once
#include "View/Animation.h"
#include "Controls/Image.h"
#include "Controls/Label.h"
#include "Graphics/Renderer.h"
#include "View/View.h"
#include "test_view_draw.h"
#include <assert.h>
#include <stdio.h>

// 以下数值由 SwiftUI 的 Spring、UnitCurve 和 withAnimation 实测得到。
static void test_animation_curves(void) {
	const float times[6] = {0.05f, 0.1f, 0.2f, 0.3f, 0.5f, 0.8f};
	const struct { Animation animation; float values[6]; } springs[] = {
		{ANIMATION_DEFAULT, {0.1313f, 0.3577f, 0.7154f, 0.8900f, 0.9864f, 0.9995f}},
		{ANIMATION_SNAPPY, {0.1382f, 0.3881f, 0.7864f, 0.9564f, 1.0060f, 1.0002f}},
		{ANIMATION_BOUNCY, {0.1457f, 0.4233f, 0.8737f, 1.0339f, 1.0145f, 0.9988f}},
		{ANIMATION_SPRING(0.5f, -0.3f), {0.1144f, 0.2908f, 0.5704f, 0.7426f, 0.9078f, 0.9802f}}
	};
	for (size_t i = 0; i < SDL_arraysize(springs); i++) {
		for (int j = 0; j < 6; j++) assert(SDL_fabsf(animation_get_progress(springs[i].animation, times[j]) - springs[i].values[j]) < 2e-3f);
		assert(animation_get_progress(springs[i].animation, 10) == 1);
	}
	const float positions[5] = {0.1f, 0.25f, 0.5f, 0.75f, 0.9f};
	const struct { Animation animation; float values[5]; } curves[] = {
		{ANIMATION_LINEAR(1), {0.1f, 0.25f, 0.5f, 0.75f, 0.9f}},
		{ANIMATION_EASE_IN_OUT(1), {0.0197f, 0.1292f, 0.5f, 0.8708f, 0.9803f}},
		{ANIMATION_EASE_IN(1), {0.0170f, 0.0935f, 0.3154f, 0.6219f, 0.8394f}},
		{ANIMATION_EASE_OUT(1), {0.1606f, 0.3781f, 0.6846f, 0.9065f, 0.9830f}},
		{ANIMATION_CURVE(1, 0.2f, 0.8f, 0.4f, 1), {0.3465f, 0.6741f, 0.9094f, 0.9843f, 0.9979f}}
	};
	for (size_t i = 0; i < SDL_arraysize(curves); i++) {
		for (int j = 0; j < 5; j++) assert(SDL_fabsf(animation_get_progress(curves[i].animation, positions[j]) - curves[i].values[j]) < 1e-3f);
	}
	// 延迟、加速、来回重复。
	Animation animation = ANIMATION_LINEAR(1);
	animation.delay = 0.5f;
	animation.speed = 2;
	assert(animation_get_progress(animation, 0.4) == 0 && SDL_fabsf(animation_get_progress(animation, 0.75) - 0.5f) < 1e-3f);
	animation = ANIMATION_LINEAR(1);
	animation.repeat_count = ANIMATION_FOREVER;
	assert(SDL_fabsf(animation_get_progress(animation, 100.25) - 0.25f) < 1e-3f);
	animation.autoreverses = true;
	assert(SDL_fabsf(animation_get_progress(animation, 101.25) - 0.75f) < 1e-3f);
	animation.repeat_count = 2;
	assert(animation_get_progress(animation, 2.1) == 1);
	printf("PASS: %s\n", __func__);
}

// 没有窗口也能绘制，记录每次显示的值。
typedef struct AnimationStage {
	View root, box, inner;
	Renderer *renderer;
	Uint64 start, next;
	View shown_box, shown_inner; // 绘制时看到的值
	Gradient shown_gradient;     // box 的背景渐变，没有时 stop_count 为 0
	float shown_weights[GRADIENT_TYPE_COUNT];
	float inner_x;               // 加上跟随父视图移动的距离
} AnimationStage;

static AnimationStage *drawing_stage;

static bool SDLCALL record_shown(const View *view, ViewDrawContext *ctx) {
	if (view == &drawing_stage->box) {
		drawing_stage->shown_box = *view;
		const Gradient *gradient = view->background.type == BACKGROUND_GRADIENT ? view->background.gradient : NULL;
		animation_get_gradients(view, gradient, drawing_stage->shown_weights);
		drawing_stage->shown_gradient = gradient ? *gradient : (Gradient){0};
	}
	if (view == &drawing_stage->inner) {
		drawing_stage->shown_inner = *view;
		drawing_stage->inner_x = view->x + ctx->offset_x;
	}
	return true;
}

static void stage_init(AnimationStage *stage) {
	*stage = (AnimationStage){.renderer = renderer_create(), .start = SDL_NS_PER_SECOND};
	view_init(&stage->root);
	view_init(&stage->box);
	view_init(&stage->inner);
	stage->root.sizing_rule_horizontal = stage->root.sizing_rule_vertical = SIZING_RULE_FIXED;
	stage->root.width = 800;
	stage->root.height = 600;
	stage->box.sizing_rule_horizontal = stage->box.sizing_rule_vertical = SIZING_RULE_FIXED;
	stage->box.width = stage->box.height = 100;
	override_class(&stage->box)->draw_content = record_shown;
	stage->inner = stage->box;
	stage->inner.width = stage->inner.height = 20;
	view_add_subview(&stage->root, &stage->box);
	view_add_subview(&stage->box, &stage->inner);
}

// 在第 seconds 秒更新、布局并绘制一帧。返回之后是否还需要更新。
static bool stage_draw(AnimationStage *stage, double seconds) {
	drawing_stage = stage;
	view_update(&stage->root, stage->start + (Uint64)(seconds * SDL_NS_PER_SECOND), &stage->next);
	view_layout(&stage->root);
	bool ok = view_prepare_draw(&stage->root, stage->renderer);
	assert(ok);
	// 布局的变化在绘制时才知道，主循环会马上再更新一次，从那时开始计时。
	if (stage->renderer->animating) view_update(&stage->root, stage->start + (Uint64)(seconds * SDL_NS_PER_SECOND), &stage->next);
	return stage->next != VIEW_UPDATE_NEVER;
}

static void stage_destroy(AnimationStage *stage) {
	view_destroy(&stage->root);
	renderer_destory(stage->renderer);
}

static void test_animation_values(void) {
	AnimationStage stage;
	stage_init(&stage);
	View *box = &stage.box;
	box->background = background_color((SDL_Color){255, 0, 0, 255});
	assert(!stage_draw(&stage, 0) && !box->internal.animator);

	// 视图中的值立即改变，显示的值逐渐变化。
	animation_begin(&stage.inner, ANIMATION_LINEAR(1));
	box->opacity = 0.5f;
	box->transform.rotation = 90;
	box->background = background_color((SDL_Color){0, 0, 255, 255});
	animation_end();
	assert(stage_draw(&stage, 1) && stage.shown_box.opacity == 1 && stage.shown_box.transform.rotation == 0 && box->transform.rotation == 90);
	assert(stage_draw(&stage, 1.5) && is_close(stage.shown_box.opacity, 0.75f, 1e-3f) && is_close(stage.shown_box.transform.rotation, 45, 0.01f));
	SDL_Color color = stage.shown_box.background.color; // SwiftUI 中红色到蓝色的中点
	assert(color.r == 140 && color.g == 83 && color.b == 162 && color.a == 255);
	assert(box->background.color.b == 255 && box->opacity == 0.5f); // 绘制后换回来
	// 途中直接修改，立即跳过去，其余的变化不受影响。
	box->transform.rotation = 190;
	stage_draw(&stage, 1.5);
	assert(is_close(stage.shown_box.transform.rotation, 145, 0.01f) && is_close(stage.shown_box.opacity, 0.75f, 1e-3f));
	assert(!stage_draw(&stage, 2.1) && stage.shown_box.opacity == 0.5f && !box->internal.animator); // 结束后释放

	// 透明的颜色不影响色相。
	box->background = background_color((SDL_Color){255, 0, 0, 0});
	stage_draw(&stage, 3);
	animation_begin(box, ANIMATION_LINEAR(1));
	box->background = background_color((SDL_Color){0, 0, 255, 255});
	animation_end();
	stage_draw(&stage, 3);
	stage_draw(&stage, 3.5);
	color = stage.shown_box.background.color;
	assert(color.r == 0 && color.g == 0 && color.b == 255 && color.a == 128);

	// animation_begin 之前和 animation_end 之后的修改不带动画，ANIMATION_NONE 也不带。
	stage_draw(&stage, 5);
	box->transform.rotation = 0;
	animation_begin(box, ANIMATION_LINEAR(1));
	box->opacity = 1;
	animation_end();
	box->transform.scale_x = 2;
	animation_begin(box, ANIMATION_NONE);
	box->transform.scale_y = 2;
	animation_end();
	stage_draw(&stage, 5);
	assert(stage.shown_box.transform.rotation == 0 && stage.shown_box.transform.scale_x == 2 && stage.shown_box.transform.scale_y == 2 && stage.shown_box.opacity == 0.5f);
	stage_destroy(&stage);
	printf("PASS: %s\n", __func__);
}

static void test_animation_layout(void) {
	AnimationStage stage;
	stage_init(&stage);
	View *box = &stage.box, *inner = &stage.inner, before;
	view_init(&before);
	before.sizing_rule_horizontal = before.sizing_rule_vertical = SIZING_RULE_FIXED;
	stage.root.axis = AXIS_HORIZONTAL;
	box->alignment_x = 0.5f;
	stage_draw(&stage, 0);
	assert(inner->x == 40);

	// 新的布局只计算一次。大小和位置一起变化，子视图始终居中，并跟随父视图移动。
	animation_begin(box, ANIMATION_LINEAR(1));
	before.width = 200;
	view_insert_subview_left(&stage.root, &before, box);
	box->width = 200;
	animation_end();
	stage_draw(&stage, 1);
	assert(stage.shown_box.x == 0 && stage.shown_box.width == 100 && stage.inner_x == 40);
	stage_draw(&stage, 1.5);
	assert(box->x == 200 && inner->x == 290);
	assert(is_close(stage.shown_box.x, 100, 0.01f) && is_close(stage.shown_box.width, 150, 0.01f) && is_close(stage.inner_x, 165, 0.01f));
	// 点击以看到的位置为准，得到的是视图中的坐标。
	SDL_FPoint point = view_to_local(box, (SDL_FPoint){110, 10});
	assert(is_close(point.x, 210, 0.01f) && view_contains(box, point));
	assert(!view_contains(box, view_to_local(box, (SDL_FPoint){260, 10})) && !view_contains(box, view_to_local(box, (SDL_FPoint){90, 10})));
	stage_draw(&stage, 2.1);
	assert(stage.shown_box.x == 200 && stage.inner_x == 290);

	// 移到另一个父视图后，从原来的位置开始。
	animation_begin(box, ANIMATION_LINEAR(1));
	view_add_subview(&stage.root, inner);
	animation_end();
	stage_draw(&stage, 3);
	assert(inner->x == 400 && is_close(stage.inner_x, 290, 0.01f));
	stage_draw(&stage, 5);

	// 没有动画时，窗口大小改变直接跟随。
	stage.root.alignment_x = 0.5f;
	stage_draw(&stage, 6);
	assert(stage.shown_box.x == box->x);
	stage_destroy(&stage);
	printf("PASS: %s\n", __func__);
}

static void test_animation_retarget(void) {
	AnimationStage stage;
	stage_init(&stage);
	View *box = &stage.box;
	stage_draw(&stage, 0);
	// 与 SwiftUI 的实测数值比较：0.5 秒时把目标从 200 改回 0。
	animation_begin(box, ANIMATION_LINEAR(1));
	box->transform.rotation = 200;
	animation_end();
	stage_draw(&stage, 1);
	stage_draw(&stage, 1.5);
	animation_begin(box, ANIMATION_LINEAR(1));
	box->transform.rotation = 0;
	animation_end();
	stage_draw(&stage, 1.5);
	assert(is_close(stage.shown_box.transform.rotation, 100, 0.01f));
	stage_draw(&stage, 1.758);
	assert(is_close(stage.shown_box.transform.rotation, 112.5f, 0.5f));
	stage_draw(&stage, 2.11);
	assert(is_close(stage.shown_box.transform.rotation, 78, 1));
	stage_draw(&stage, 3);
	assert(stage.shown_box.transform.rotation == 0);

	// 弹簧保留速度：0.3 秒时改回 0，仍会继续向前一段。
	animation_begin(box, ANIMATION_SPRING(1, 0));
	box->transform.rotation = 200;
	animation_end();
	stage_draw(&stage, 4);
	stage_draw(&stage, 4.303);
	animation_begin(box, ANIMATION_SPRING(1, 0));
	box->transform.rotation = 0;
	animation_end();
	stage_draw(&stage, 4.303);
	float start = stage.shown_box.transform.rotation;
	stage_draw(&stage, 4.354);
	assert(is_close(start, 113.4f, 3) && is_close(stage.shown_box.transform.rotation, 121.2f, 3));
	stage_draw(&stage, 4.556);
	assert(is_close(stage.shown_box.transform.rotation, 76.8f, 3));
	stage_draw(&stage, 7);
	assert(stage.shown_box.transform.rotation == 0 && !box->internal.animator);

	// 一直重复的动画，由下一次修改结束。
	Animation forever = ANIMATION_LINEAR(1);
	forever.repeat_count = ANIMATION_FOREVER;
	animation_begin(box, forever);
	box->transform.rotation = 360;
	animation_end();
	stage_draw(&stage, 10);
	assert(stage_draw(&stage, 1000.25) && is_close(stage.shown_box.transform.rotation, 90, 0.5f));
	animation_begin(box, ANIMATION_LINEAR(1));
	box->transform.rotation = 0;
	animation_end();
	stage_draw(&stage, 1000.25);
	assert(!stage_draw(&stage, 1001.3) && stage.shown_box.transform.rotation == 0);

	// 等待期间不需要每帧更新。
	Animation delayed = ANIMATION_LINEAR(1);
	delayed.delay = 2;
	animation_begin(box, delayed);
	box->opacity = 0;
	animation_end();
	stage_draw(&stage, 1002);
	stage_draw(&stage, 1002.5);
	assert(stage.shown_box.opacity == 1 && stage.next == stage.start + SDL_SECONDS_TO_NS(1004));
	stage_destroy(&stage);
	printf("PASS: %s\n", __func__);
}

static void SDLCALL count_complete(void *userdata) {
	++*(int *)userdata;
}

static void test_animation_transition(void) {
	AnimationStage stage;
	stage_init(&stage);
	View *root = &stage.root, *box = &stage.box;
	root->alignment_x = root->alignment_y = 0;
	view_remove_from_superview(box);
	assert(!box->parent && !root->internal.animator); // 没有动画时立即移除
	stage_draw(&stage, 0);

	// 出现：只有最外层的一个淡入，子视图随它一起出现。
	int completed = 0;
	animation_begin(root, ANIMATION_LINEAR(1));
	animation_on_complete(count_complete, &completed, NULL);
	view_add_subview(root, box);
	animation_end();
	stage_draw(&stage, 1);
	stage_draw(&stage, 1.5);
	assert(is_close(stage.shown_box.opacity, 0.5f, 1e-3f) && stage.shown_inner.opacity == 1 && box->opacity == 1 && !completed);
	stage_draw(&stage, 2.1);
	assert(stage.shown_box.opacity == 1 && completed == 1);

	// 消失：已经不在视图树中，继续显示到动画结束。
	box->transition = TRANSITION_MOVE_BOTTOM | TRANSITION_OPACITY;
	animation_begin(root, ANIMATION_LINEAR(1));
	animation_on_complete(count_complete, &completed, NULL);
	view_remove_from_superview(box);
	animation_end();
	assert(!box->parent && !root->first_child && animation_first_leaving(root) == box);
	stage_draw(&stage, 3);
	assert(stage_draw(&stage, 3.75) && is_close(stage.shown_box.opacity, 0.25f, 1e-3f) && is_close(stage.shown_box.y, 75, 0.01f));
	// 途中又添加回来，从当前的样子恢复，并且子视图不会重新淡入。
	animation_begin(root, ANIMATION_LINEAR(1));
	view_add_subview(root, box);
	animation_end();
	assert(box->parent == root && !animation_first_leaving(root));
	stage_draw(&stage, 3.75);
	assert(is_close(stage.shown_box.opacity, 0.25f, 1e-3f) && is_close(stage.shown_box.y, 75, 0.01f));
	stage_draw(&stage, 4.25);
	assert(is_close(stage.shown_box.opacity, 0.625f, 1e-3f) && stage.shown_inner.opacity == 1);
	stage_draw(&stage, 5);
	assert(stage.shown_box.y == 0 && stage.shown_box.opacity == 1);

	// 播放完毕后释放。途中销毁父视图时一起释放。
	int released = 0;
	View *temporary[2];
	for (int i = 0; i < 2; i++) {
		temporary[i] = view_create();
		temporary[i]->sizing_rule_horizontal = temporary[i]->sizing_rule_vertical = SIZING_RULE_FIXED;
		temporary[i]->width = temporary[i]->height = 10;
		view_set_context(temporary[i], &released, count_complete);
		view_add_subview(root, temporary[i]);
		view_release(temporary[i]);
	}
	stage_draw(&stage, 6);
	completed = 0;
	animation_begin(root, ANIMATION_LINEAR(1));
	animation_on_complete(count_complete, &completed, NULL);
	view_remove_from_superview(temporary[0]);
	animation_end();
	stage_draw(&stage, 6);
	assert(stage_draw(&stage, 6.9) && animation_first_leaving(root) == temporary[0] && !released);
	assert(!stage_draw(&stage, 7.1) && !animation_first_leaving(root) && completed == 1 && released == 1);
	animation_begin(root, ANIMATION_LINEAR(1));
	view_destroy_animated(temporary[1]);
	animation_end();
	stage_draw(&stage, 8);
	stage_destroy(&stage);
	assert(released == 2);
	printf("PASS: %s\n", __func__);
}

// 第一次显示时直接到位，但旋转等变化仍然有效，适合一直转动的加载图标。
static void test_animation_first_display(void) {
	AnimationStage stage;
	stage_init(&stage);
	View *box = &stage.box;
	stage.root.alignment_x = 0.5f;
	animation_begin(box, ANIMATION_LINEAR(1));
	box->transform.rotation = 360;
	animation_end();
	stage_draw(&stage, 1);
	stage_draw(&stage, 1.25);
	assert(stage.shown_box.x == 350 && stage.shown_box.width == 100 && stage.shown_box.opacity == 1);
	assert(is_close(stage.shown_box.transform.rotation, 90, 0.5f) && stage.shown_inner.opacity == 1);
	stage_destroy(&stage);
	printf("PASS: %s\n", __func__);
}

static void test_implicit_animation(void) {
	AnimationStage stage;
	stage_init(&stage);
	View *root = &stage.root, *box = &stage.box;
	root->alignment_x = 0.5f;
	root->axis = AXIS_VERTICAL;
	box->animation = ANIMATION_LINEAR(1);
	assert(!stage_draw(&stage, 0) && stage.shown_box.opacity == 1); // 第一次显示时没有动画
	box->opacity = 0;
	box->width = 200;
	stage.inner.transform.rotation = 90; // 子视图也有效
	stage_draw(&stage, 1);
	assert(stage.shown_box.opacity == 1 && stage.shown_box.width == 100);
	stage_draw(&stage, 1.5);
	assert(is_close(stage.shown_box.opacity, 0.5f, 1e-3f) && is_close(stage.shown_box.width, 150, 0.01f));
	assert(is_close(stage.shown_inner.transform.rotation, 45, 0.01f));
	stage_draw(&stage, 3);
	// 窗口大小改变时直接跟随。
	box->opacity = 1;
	stage_draw(&stage, 4);
	stage_draw(&stage, 6);
	root->width = 1000;
	stage_draw(&stage, 6);
	assert(stage.shown_box.x == 400 && box->x == 400);
	stage_destroy(&stage);
	printf("PASS: %s\n", __func__);
}

static bool is_color(SDL_Color color, int r, int g, int b, int a) {
	return SDL_abs(color.r - r) <= 1 && SDL_abs(color.g - g) <= 1 && SDL_abs(color.b - b) <= 1 && SDL_abs(color.a - a) <= 1;
}

static void test_animation_gradient(void) {
	AnimationStage stage;
	stage_init(&stage);
	View *box = &stage.box;
	const Gradient *shown = &stage.shown_gradient;
	const SDL_Color red = {255, 0, 0, 255}, blue = {0, 0, 255, 255};
	Gradient two = {.end = {1, 0}, .stop_count = 2, .stops = {{.color = red}, {.color = red}}};
	const Gradient three = {
		.start = {0, 1}, .end = {1, 1}, .stop_count = 3, .stops = {{blue, 0}, {blue, 0.2f}, {.color = blue, .position = 0.8f}}
	};
	box->background = background_gradient(&two);
	stage_draw(&stage, 0);

	// 方向、位置和颜色都变化，颜色个数可以不同。绘制后换回原来的指针。
	animation_begin(box, ANIMATION_LINEAR(1));
	box->background = background_gradient(&three);
	animation_end();
	stage_draw(&stage, 1);
	assert(shown->start.y == 0 && is_color(shown->stops[0].color, 255, 0, 0, 255));
	stage_draw(&stage, 1.5);
	assert(shown->stop_count == GRADIENT_MAX_STOPS && is_close(shown->start.y, 0.5f, 1e-3f) && is_close(shown->end.y, 0.5f, 1e-3f));
	assert(is_close(shown->stops[1].position, 0.6f, 1e-3f) && is_close(shown->stops[2].position, 0.9f, 1e-3f));
	for (int i = 0; i < GRADIENT_MAX_STOPS; i++) assert(is_color(shown->stops[i].color, 140, 83, 162, 255));
	assert(box->background.gradient == &three);
	assert(!stage_draw(&stage, 2.1) && shown->stop_count == 3 && !box->internal.animator);

	// 渐变变为纯色，方向保持不变。途中改回来，从当前的颜色开始。
	animation_begin(box, ANIMATION_LINEAR(1));
	box->background = background_color(red);
	animation_end();
	stage_draw(&stage, 3);
	stage_draw(&stage, 3.5);
	assert(shown->start.y == 1 && shown->end.y == 1 && is_color(shown->stops[0].color, 140, 83, 162, 255));
	animation_begin(box, ANIMATION_LINEAR(1));
	box->background = background_gradient(&three);
	animation_end();
	stage_draw(&stage, 3.5);
	assert(shown->start.y == 1 && is_color(shown->stops[0].color, 140, 83, 162, 255));
	stage_draw(&stage, 5);
	assert(shown->stop_count == 3);
	box->background = background_color(red);
	stage_draw(&stage, 5);
	assert(!shown->stop_count);

	// 纯色变为渐变，方向直接到位。纯色之间不需要渐变。
	animation_begin(box, ANIMATION_LINEAR(1));
	box->background = background_gradient(&three);
	animation_end();
	stage_draw(&stage, 6);
	assert(shown->start.y == 1 && is_close(shown->stops[1].position, 0.2f, 1e-3f) && is_color(shown->stops[1].color, 255, 0, 0, 255));
	stage_draw(&stage, 8);
	box->background = background_color(red);
	stage_draw(&stage, 8);
	animation_begin(box, ANIMATION_LINEAR(1));
	box->background = background_color(blue);
	animation_end();
	stage_draw(&stage, 8);
	stage_draw(&stage, 8.5);
	assert(!shown->stop_count && is_color(stage.shown_box.background.color, 140, 83, 162, 255));
	stage_draw(&stage, 10);

	// 直接修改同一个渐变也有效。
	box->background = background_gradient(&two);
	stage_draw(&stage, 10);
	animation_begin(box, ANIMATION_LINEAR(1));
	two.stops[0].color = blue;
	animation_end();
	stage_draw(&stage, 10);
	stage_draw(&stage, 10.5);
	assert(is_color(shown->stops[0].color, 140, 83, 162, 255) && is_color(shown->stops[1].color, 255, 0, 0, 255));
	animation_begin(box, ANIMATION_LINEAR(1));
	two.type = GRADIENT_RADIAL;
	two.start = (SDL_FPoint){0.5f, 0.5f};
	two.end = (SDL_FPoint){0, 1};
	animation_end();
	stage_draw(&stage, 10.5);
	assert(stage.shown_weights[GRADIENT_RADIAL] == 0 && is_color(shown->stops[0].color, 140, 83, 162, 255));
	// 线性变为径向的途中，两种按比例相加，合成一个组。
	stage_draw(&stage, 10.75);
	assert(is_close(stage.shown_weights[GRADIENT_RADIAL], 0.25f, 1e-3f));
	const RenderList *list = &stage.renderer->list;
	int mixed = 0;
	for (Uint32 i = 0; i < list->command_count; i++) {
		if (list->commands[i].kind == DRAW_VIEW_ADD) mixed += (int)list->commands[i].count;
	}
	assert(mixed == 2 && list->group_count == 1 && list->gradient_count == 2);
	assert(!list->gradients[0].radial && list->gradients[1].radial && is_close(list->views[0].opacity + list->views[1].opacity, 1, 1e-3f));
	// 两种的形状各自保持不变，否则途中半径会经过 0，被压成一条线。
	const GradientData *linear = &list->gradients[0], *radial = &list->gradients[1];
	assert(linear->start[0] == 0 && linear->end[0] == 1 && linear->end[1] == 0);
	assert(radial->start[0] == 0.5f && radial->end[0] == 1 && radial->end[1] == 1);
	stage_draw(&stage, 13);
	assert(stage.shown_weights[GRADIENT_RADIAL] == 1 && box->background.gradient == &two && !stage.renderer->list.group_count);

	// 换成毛玻璃时直接切换。背景消失时颜色淡出。
	box->background = background_color(red);
	stage_draw(&stage, 13);
	animation_begin(box, ANIMATION_LINEAR(1));
	box->background = background_material(material_get(MATERIAL_MENU, false));
	animation_end();
	stage_draw(&stage, 14);
	stage_draw(&stage, 14.5);
	assert(stage.shown_box.background.type == BACKGROUND_MATERIAL && stage.shown_box.background.material == box->background.material);
	box->background = background_gradient(&three);
	stage_draw(&stage, 16);
	animation_begin(box, ANIMATION_LINEAR(1));
	box->background = (Background){0};
	animation_end();
	stage_draw(&stage, 16);
	stage_draw(&stage, 16.5);
	assert(is_color(shown->stops[0].color, 0, 0, 255, 128) && box->background.type == BACKGROUND_COLOR && !box->background.color.a);
	stage_draw(&stage, 18);
	assert(!shown->stop_count);
	stage_destroy(&stage);
	printf("PASS: %s\n", __func__);
}

static float shown_font_size, shown_font_weight;

static bool SDLCALL record_font_size(const View *view, ViewDrawContext *ctx) {
	(void)ctx;
	shown_font_size = TO_VIEW(view, Label)->shown_size;
	shown_font_weight = TO_VIEW(view, Label)->shown_weight;
	return true;
}

static void test_animation_font_size(void) {
	AnimationStage stage;
	stage_init(&stage);
	Label label;
	label_init(&label, "Hello");
	override_class(&label.base)->draw_content = record_font_size;
	view_insert_subview_left(&stage.root, &label.base, &stage.box);
	stage.root.axis = AXIS_HORIZONTAL;
	stage_draw(&stage, 0);
	float small = label.base.width;
	animation_begin(&label.base, ANIMATION_LINEAR(1));
	label_set_font(&label, 32, FONT_WEIGHT_REGULAR);
	animation_end();
	stage_draw(&stage, 1);
	assert(shown_font_size == 16 && label.base.width > small * 1.5f);
	assert(is_close(stage.shown_box.x, small, 0.01f)); // 旁边的视图一起移动
	stage_draw(&stage, 1.5);
	assert(is_close(shown_font_size, 24, 0.01f) && is_close(stage.shown_box.x, (small + label.base.width) / 2, 0.01f));
	stage_draw(&stage, 2.1);
	assert(!label.base.internal.animator);

	// 同时有其他动画时，字号仍与自己的大小同步，文字不会偏离。
	float large = label.base.width;
	animation_begin(&label.base, ANIMATION_LINEAR(0.5f));
	label_set_font(&label, 16, FONT_WEIGHT_REGULAR);
	animation_end();
	animation_begin(&label.base, ANIMATION_LINEAR(1));
	stage.box.opacity = 0;
	animation_end();
	stage_draw(&stage, 3);
	assert(shown_font_size == 32);
	stage_draw(&stage, 3.4);
	assert(is_close((shown_font_size - 16) / 16, (stage.shown_box.x - small) / (large - small), 1e-3f));
	stage_draw(&stage, 4.1);
	assert(shown_font_size == 16);

	// 粗细也逐渐变化，由相近的两档按比例合成，不再使用后关闭。
	Renderer *r = stage.renderer;
	TTF_Font *regular = label.font;
	stage_draw(&stage, 5);
	animation_begin(&label.base, ANIMATION_LINEAR(1));
	label_set_font(&label, 16, FONT_WEIGHT_BOLD);
	animation_end();
	stage_draw(&stage, 5);
	stage_draw(&stage, 5.5);
	assert(is_close(shown_font_weight, 550, 0.1f) && shown_font_size == 16);
	stage_draw(&stage, 6.1);
	BlendedFont blend, near;
	bool ok = renderer_get_blended_font(r, label.font, 2, 560, &blend) && renderer_get_blended_font(r, regular, 2, 590, &near);
	assert(ok && is_close(blend.ratio, 160 / 300.0f, 1e-3f));
	assert(blend.ends[0] == renderer_get_font(r, regular, 2) && blend.ends[1] == renderer_get_font(r, label.font, 2));
	assert(blend.steps[0] == near.steps[0] && blend.steps[1] == near.steps[1]); // 途中不必反复打开字体
	if (HAS_MAC_FONTS) {
		assert(is_close(blend.step_ratio, 0.2f, 1e-3f) && is_close(near.step_ratio, 0.8f, 1e-3f));
		TTF_Font *fonts[4] = {blend.ends[0], blend.steps[0], blend.steps[1], blend.ends[1]};
		int widths[4];
		for (int i = 0; i < 4; i++) {
			ok = TTF_GetStringSize(fonts[i], "The quick brown fox jumps over", 0, &widths[i], NULL);
			assert(ok && (i == 0 || widths[i] > widths[i - 1]));
		}
	}
	// 回弹时超出最粗的一种，仍使用最粗的位置。
	ok = renderer_get_blended_font(r, regular, 2, 720, &blend);
	assert(ok && blend.ends[0] == blend.ends[1] && blend.ends[0] == near.ends[1]);
	stage_draw(&stage, 7);
	stage_draw(&stage, 7);
	assert(!r->fonts);
	stage_destroy(&stage);
	printf("PASS: %s\n", __func__);
}

// 附件跟随文字移动，没有显示过的附件在动画中淡入。
static bool (SDLCALL *draw_label)(const View *view, ViewDrawContext *ctx);
static float shown_attachment_x, shown_attachment_width, shown_attachment_opacity;

static bool SDLCALL draw_label_without_gpu(const View *view, ViewDrawContext *ctx) {
	draw_label(view, ctx);
	return true;
}

static bool SDLCALL record_attachment(const View *view, ViewDrawContext *ctx) {
	shown_attachment_x = view->x + ctx->offset_x;
	shown_attachment_width = view->width;
	shown_attachment_opacity = view->opacity;
	return true;
}

static void test_animation_attachment(void) {
	AnimationStage stage;
	stage_init(&stage);
	AttributedLabel label;
	View item = stage.inner;
	item.parent = item.prev_sibling = item.next_sibling = NULL;
	override_class(&item)->draw_content = record_attachment;
	attributed_label_init(&label, NULL);
	draw_label = label.base.view_class->draw_content;
	override_class(&label.base)->draw_content = draw_label_without_gpu;
	label.base.sizing_rule_horizontal = SIZING_RULE_FIXED;
	label.base.width = 100;
	label.base.alignment_x = 0.5f;
	AttributedText *text = label.text = attributed_text_create("");
	attributed_text_append_attachment(text, (TextAttachment){.view = &item}, (TextStyle){0});
	view_insert_subview_left(&stage.root, &label.base, &stage.box);
	stage.root.axis = AXIS_VERTICAL;
	stage_draw(&stage, 0);
	assert(shown_attachment_x == 40 && shown_attachment_width == 20);

	// 文字始终在变化途中的宽度内居中。附件的位置随文字，大小自己变化。
	animation_begin(&label.base, ANIMATION_LINEAR(1));
	label.base.width = 300;
	item.width = 60;
	animation_end();
	stage_draw(&stage, 1);
	assert(item.x == 120 && shown_attachment_width == 20 && shown_attachment_x == 20); // 文字已经按 60 宽排好
	stage_draw(&stage, 1.5);
	assert(shown_attachment_width == 40 && is_close(shown_attachment_x, 70, 0.01f));
	// 点击以看到的位置为准。
	SDL_Event press = {.button = {.type = SDL_EVENT_MOUSE_BUTTON_DOWN, .button = SDL_BUTTON_LEFT, .x = 72, .y = 5}};
	Button button;
	button_init(&button, NULL);
	button.base.min_height = 0;
	button.base.padding = (EdgeInset){0};
	button.base.sizing_rule_horizontal = button.base.sizing_rule_vertical = SIZING_RULE_FIXED;
	button.base.width = button.base.height = 20;
	view_add_subview(&item, &button.base);
	stage_draw(&stage, 1.5);
	view_handle_event(&stage.root, &press);
	assert(button.pressed);
	stage_draw(&stage, 2.1);
	assert(shown_attachment_x == 120 && shown_attachment_width == 60 && item.shift.x == 0 && !item.internal.animator);

	// 换行后直接到新的位置，与文字一致。
	animation_begin(&label.base, ANIMATION_LINEAR(1));
	attributed_text_append(text, "\n字", (TextStyle){0});
	attributed_text_set_paragraph(text, STRING_RANGE_ALL, (ParagraphStyle){.alignment = TEXT_ALIGN_RIGHT});
	animation_end();
	stage_draw(&stage, 3);
	assert(item.x == 240 && shown_attachment_x == 240);
	stage_draw(&stage, 4.1);

	// 省略后立即消失，动画中展开时淡入。
	bool ok = attributed_text_remove(text, attributed_text_find_view(text, &item));
	attributed_text_append(text, "\n", (TextStyle){0});
	attributed_text_append_attachment(text, (TextAttachment){.view = &item}, (TextStyle){0});
	label.max_lines = 1;
	shown_attachment_x = -1;
	stage_draw(&stage, 5);
	stage_draw(&stage, 5);
	assert(ok && item.omitted && !item.internal.displayed && shown_attachment_x == -1);
	animation_begin(&label.base, ANIMATION_LINEAR(1));
	label.max_lines = 0;
	animation_end();
	stage_draw(&stage, 6);
	stage_draw(&stage, 6.5);
	assert(!item.omitted && is_close(shown_attachment_opacity, 0.5f, 1e-3f) && shown_attachment_x == item.x);
	stage_draw(&stage, 7.1);
	assert(shown_attachment_opacity == 1);

	// 设置了 animation 的 Label，去掉的附件淡出，跟随 Label，结束后才离开。
	label.base.animation = ANIMATION_LINEAR(1);
	stage_draw(&stage, 8);
	ok = attributed_text_remove(text, attributed_text_find_view(text, &item));
	stage_draw(&stage, 9);
	assert(ok && !item.parent && animation_is_leaving(&item));
	stage_draw(&stage, 9.5);
	assert(is_close(shown_attachment_opacity, 0.5f, 1e-3f));
	stage_draw(&stage, 10.1);
	assert(!animation_is_leaving(&item));

	view_destroy(&item);
	stage_destroy(&stage);
	attributed_text_destroy(text);
	printf("PASS: %s\n", __func__);
}

// 图片在裁剪范围以外，不需要 GPU 也能检查切换的过程。
static void test_animation_image(void) {
	AnimationStage stage;
	stage_init(&stage);
	View *box = &stage.box;
	box->axis = AXIS_HORIZONTAL;
	box->width = 20; // 被 inner 占满
	box->clip_to_bounds = true;
	Image image;
	image_init(&image, NULL);
	image.base.sizing_rule_horizontal = image.base.sizing_rule_vertical = SIZING_RULE_FIXED;
	image.base.width = image.base.height = 10;
	image.base.clip_to_bounds = false; // 否则完全在外面时不会绘制
	view_add_subview(box, &image.base);
	SDL_Surface *surfaces[3];
	for (int i = 0; i < 3; i++) {
		surfaces[i] = SDL_CreateSurface(4, 4, SDL_PIXELFORMAT_RGBA32);
		surfaces[i]->refcount++; // image 和测试各持有一份
	}
	const ImageFade *fade = &image.fade;
	image.surface = surfaces[0];
	stage_draw(&stage, 0);
	assert(image.base.x >= 20 && !fade->tracked && surfaces[0]->refcount == 2);

	// 旧的画面可以立即销毁，动画会保留到不再需要为止。
	animation_begin(box, ANIMATION_LINEAR(1));
	SDL_DestroySurface(image.surface);
	image.surface = surfaces[1];
	animation_end();
	stage_draw(&stage, 1);
	assert(fade->progress == 0 && fade->old_count == 1 && fade->old[0].surface == surfaces[0] && fade->old[0].weight == 1);
	stage_draw(&stage, 1.5);
	assert(is_close(fade->progress, 0.5f, 1e-3f));
	// 途中又切换，从两张各占一半的样子开始。
	animation_begin(box, ANIMATION_BOUNCY);
	SDL_DestroySurface(image.surface);
	image.surface = surfaces[2];
	animation_end();
	stage_draw(&stage, 1.5);
	assert(fade->progress == 0 && fade->old_count == 2);
	assert(is_close(fade->old[0].weight, 0.5f, 1e-3f) && is_close(fade->old[1].weight, 0.5f, 1e-3f));
	// 回弹时不会再次变淡。
	bool finished = false;
	for (int i = 0; i < 60; i++) {
		stage_draw(&stage, 1.5 + i / 60.0);
		bool done = !fade->tracked || fade->progress == 1; // 动画结束后不再记录
		assert(done || !finished);
		finished |= done;
	}
	assert(finished && !fade->old_count && surfaces[0]->refcount == 1 && surfaces[1]->refcount == 1);
	stage_draw(&stage, 10);
	assert(!image.base.internal.animator && !fade->tracked && surfaces[2]->refcount == 2);

	// 没有动画时直接替换。动图播放到下一帧不算切换。
	SDL_DestroySurface(image.surface);
	image.surface = NULL;
	stage_draw(&stage, 10);
	image.base.animation = ANIMATION_LINEAR(1);
	SDL_IOStream *stream = create_animation("GIF");
	if (stream) {
		const void *data = SDL_GetPointerProperty(SDL_GetIOProperties(stream), SDL_PROP_IOSTREAM_DYNAMIC_MEMORY_POINTER, NULL);
		LoadedImage loaded;
		bool ok = image_load_memory(data, (size_t)SDL_TellIO(stream), 0, &loaded);
		SDL_CloseIO(stream);
		assert(ok && loaded.animation);
		image.surface = loaded.surface;
		image.animation = loaded.animation;
		image.frame_duration = loaded.duration;
		stage_draw(&stage, 11);
		stage_draw(&stage, 13);
		assert(fade->tracked && fade->progress == 1);
		int changes = fade->changes;
		SDL_Surface *frame = image.surface;
		stage_draw(&stage, 14);
		assert(image.surface != frame && fade->current == image.surface && fade->changes == changes && fade->progress == 1);
	}
	image_deinit(&image);
	for (int i = 0; i < 3; i++) {
		assert(surfaces[i]->refcount == 1);
		SDL_DestroySurface(surfaces[i]);
	}
	stage_destroy(&stage);
	printf("PASS: %s\n", __func__);
}
