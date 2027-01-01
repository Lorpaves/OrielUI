#include "Slider.h"
#include "ControlDraw.h"
#include "Foundation/utils.h"
#include <float.h>
#include <stdlib.h>

// 以下从 macOS 27 的 NSSlider 的图层读取，竖着时宽和高互换。
typedef struct Metrics {
	float height;                  // 整个滑块
	float track_height;
	float knob_width, knob_height;
	float tick_gap;                // 刻度到轨道的距离
} Metrics;

static const Metrics metrics[2][CONTROL_SIZE_COUNT] = {
	{ // 没有刻度
		[CONTROL_SIZE_REGULAR] = {16, 6, 20, 16, 0}, [CONTROL_SIZE_SMALL] = {14, 4, 18, 14, 0},
		[CONTROL_SIZE_MINI] = {12, 4, 16, 12, 0}, [CONTROL_SIZE_LARGE] = {20, 6, 24, 20, 0},
		[CONTROL_SIZE_EXTRA_LARGE] = {20, 6, 24, 20, 0}
	},
	{
		[CONTROL_SIZE_REGULAR] = {16, 6, 20, 16, 3}, [CONTROL_SIZE_SMALL] = {18, 4, 10, 18, 3},
		[CONTROL_SIZE_MINI] = {16, 4, 8, 16, 2}, [CONTROL_SIZE_LARGE] = {20, 6, 24, 20, 3},
		[CONTROL_SIZE_EXTRA_LARGE] = {20, 6, 24, 20, 3}
	}
};

#define LIFTED_SCALE 1.25f    // 按住时变成的玻璃比滑钮大多少
#define TICK_SIZE 2.0f
#define DEFAULT_LENGTH 100.0f // 父视图的大小由内容决定时
#define KEY_STEP 0.05         // 按一次方向键改变全长的多少
#define LIFT_ANIMATION ANIMATION_SPRING(0.24f, 0.22f)
#define SLIDE_ANIMATION ANIMATION_EASE_IN_OUT(0.25f) // 点轨道时滑过去

static const Metrics *get_metrics(const Slider *slider) {
	return &metrics[slider->tick_mark_count > 0][slider->control_size];
}

// MARK: ---数值---
static double get_fraction(const Slider *slider, double value) {
	double range = slider->max_value - slider->min_value;
	return range > 0 ? SDL_clamp((value - slider->min_value) / range, 0.0, 1.0) : 0;
}

// 第 index 个刻度的位置，0–1。只有一个时在正中。
static double get_tick_fraction(const Slider *slider, int index) {
	return slider->tick_mark_count > 1 ? (double)index / (slider->tick_mark_count - 1) : 0.5;
}

static bool stops_at_ticks(const Slider *slider) {
	return slider->allows_tick_mark_values_only && slider->tick_mark_count > 0;
}

// 允许的数值中最接近的一个。
static double constrain(const Slider *slider, double value) {
	double fraction = get_fraction(slider, value);
	if (stops_at_ticks(slider)) fraction = get_tick_fraction(slider, (int)SDL_lround(fraction * (slider->tick_mark_count - 1)));
	else if (value > slider->min_value && value < slider->max_value) return value;
	return slider->min_value + (slider->max_value - slider->min_value) * fraction;
}

// MARK: ---布局---
static Size to_size(const Slider *slider, float length, float height) {
	return slider->vertical ? (Size){height, length} : (Size){length, height};
}

static Size SDLCALL fitting_size(View *view, float width, float height) {
	(void)width;
	(void)height;
	const Slider *slider = TO_VIEW(view, Slider);
	return to_size(slider, DEFAULT_LENGTH, get_metrics(slider)->height);
}

static float SDLCALL get_min_width(View *view) {
	const Slider *slider = TO_VIEW(view, Slider);
	return to_size(slider, get_metrics(slider)->knob_width, get_metrics(slider)->height).width;
}

static float SDLCALL get_min_height(View *view) {
	const Slider *slider = TO_VIEW(view, Slider);
	return to_size(slider, get_metrics(slider)->knob_width, get_metrics(slider)->height).height;
}

static float get_length(const Slider *slider) {
	return slider->vertical ? slider->base.height : slider->base.width;
}

// 滑钮的中心到最小值一端的距离，位置为 0–1。两端各留出滑钮的一半。
static float get_center(const Slider *slider, float position) {
	float knob = get_metrics(slider)->knob_width;
	return knob / 2 + position * SDL_max(0, get_length(slider) - knob);
}

// 换算到视图中的范围：start 从最小值的一端开始，top 从上边开始，竖着时从左边开始。高度比滑块大时放在正中。
static SDL_FRect to_rect(const Slider *slider, float start, float top, float length, float height) {
	const View *view = &slider->base;
	float extra = ((slider->vertical ? view->width : view->height) - get_metrics(slider)->height) / 2;
	if (slider->vertical) return (SDL_FRect){view->x + extra + top, view->y + view->height - start - length, height, length};
	return (SDL_FRect){view->x + start, view->y + extra + top, length, height};
}

static SDL_FRect get_knob_rect(const Slider *slider) {
	const Metrics *m = get_metrics(slider);
	return to_rect(slider, get_center(slider, slider->position) - m->knob_width / 2, (m->height - m->knob_height) / 2, m->knob_width, m->knob_height);
}

// MARK: ---绘制---
static void SDLCALL prepare_draw(View *view) {
	Slider *slider = TO_VIEW(view, Slider);
	slider->position = (float)get_fraction(slider, slider->value);
}

static void SDLCALL animatable(View *view, AnimatableList *list) {
	Slider *slider = TO_VIEW(view, Slider);
	prepare_draw(view);
	animatable_add_number(list, &slider->position);
	animatable_add_number(list, &slider->lift);
}

// 填充的一端。到头时填满轨道的圆角。
static float get_fill_edge(const Slider *slider, float position) {
	return position <= 0 ? 0 : position >= 1 ? get_length(slider) : get_center(slider, position);
}

static bool SDLCALL draw_content(const View *view, ViewDrawContext *ctx) {
	const Slider *slider = TO_VIEW(view, Slider);
	const Metrics *m = get_metrics(slider);
	const float top = (m->height - m->track_height) / 2, radius = m->track_height / 2;
	const SDL_Color base_color = control_get_fill_color((ControlFill){.enabled = true}, ctx->dark);
	if (!control_draw_shape(to_rect(slider, 0, top, get_length(slider), m->track_height), radius, base_color, ctx)) return false;

	float from = get_fill_edge(slider, (float)get_fraction(slider, slider->neutral_value)), to = get_fill_edge(slider, slider->position);
	if (from != to) {
		// 填充画在轨道上面，关闭之后只有一层很淡的灰色。
		const ControlFill fill = {
			.on = slider->enabled, .pressed = slider->lift, .accented = view_window_is_active(ctx), .enabled = slider->enabled, .tint_color = slider->track_fill_color
		};
		SDL_FRect rect = to_rect(slider, SDL_min(from, to), top, SDL_fabsf(to - from), m->track_height);
		if (!control_draw_shape(rect, radius, control_get_fill_color(fill, ctx->dark), ctx)) return false;
	}
	for (int i = 0; i < slider->tick_mark_count; i++) {
		SDL_FRect rect = to_rect(slider, get_center(slider, (float)get_tick_fraction(slider, i)) - TICK_SIZE / 2, top + m->track_height + m->tick_gap, TICK_SIZE, TICK_SIZE);
		if (!control_draw_shape(rect, TICK_SIZE / 2, COLOR_TERTIARY_LABEL, ctx)) return false;
	}
	SDL_FRect rect = get_knob_rect(slider);
	return control_draw_knob(&(ControlKnob){
		.center = {rect.x + rect.w / 2, rect.y + rect.h / 2}, .size = {rect.w, rect.h},
		.lifted_size = {rect.w * LIFTED_SCALE, rect.h * LIFTED_SCALE}, .lift = slider->lift
	}, ctx);
}

static bool SDLCALL focus_ring_mask_bounds(const View *view, SDL_FRect *bounds, float *corner_radius) {
	*bounds = get_knob_rect(TO_VIEW(view, Slider));
	*corner_radius = SDL_min(bounds->w, bounds->h) / 2;
	return true;
}

static void SDLCALL get_accessibility(const View *view, AccessibilityElement *element) {
	const Slider *slider = TO_VIEW(view, Slider);
	element->role = ACCESSIBILITY_ROLE_SLIDER;
	element->value = slider->value;
	element->min_value = slider->min_value;
	element->max_value = slider->max_value;
	element->enabled = slider->enabled;
}

static bool SDLCALL perform_accessibility_action(View *view, AccessibilityAction action);

static const ViewClass slider_class = {
	.perform_accessibility_action = perform_accessibility_action,
	.fitting_size = fitting_size, .get_min_width = get_min_width, .get_min_height = get_min_height, .prepare_draw = prepare_draw,
	.draw_content = draw_content, .get_drawn_bounds = view_draws_nearby, .focus_ring_mask_bounds = focus_ring_mask_bounds, .animatable = animatable,
	.get_accessibility = get_accessibility
};

// MARK: ---响应---
static void set_lift(Slider *slider, float lift) {
	animation_begin(&slider->base, LIFT_ANIMATION);
	slider->lift = lift;
	animation_end();
	view_set_needs_display(&slider->base);
}

// 用户改变数值，返回是否有变化。
static bool change(Slider *slider, double value, Animation animation) {
	double old = slider->value;
	animation_begin(&slider->base, animation);
	slider_set_value(slider, value);
	animation_end();
	return slider->value != old;
}

static void send_change(Slider *slider) {
	if (slider->on_change) slider->on_change(slider); // 里面可能释放 slider
}

static float get_distance(const Slider *slider, const Touch *touch) {
	const View *view = &slider->base;
	SDL_FPoint location = touch_get_location(touch, view);
	return slider->vertical ? view->y + view->height - location.y : location.x - view->x;
}

// 滑钮的中心在 distance 处时的数值。
static double get_value_at(const Slider *slider, float distance) {
	float knob = get_metrics(slider)->knob_width, travel = get_length(slider) - knob;
	double fraction = travel > 0 ? SDL_clamp((double)(distance - knob / 2) / travel, 0.0, 1.0) : 0;
	return slider->min_value + (slider->max_value - slider->min_value) * fraction;
}

static bool SDLCALL touch_began(View *view, Touch *touch) {
	Slider *slider = TO_VIEW(view, Slider);
	if (!slider->enabled) return true; // 仍然挡住后面的视图
	float distance = get_distance(slider, touch), offset = distance - get_center(slider, (float)get_fraction(slider, slider->value));
	bool on_knob = SDL_fabsf(offset) <= get_metrics(slider)->knob_width / 2;
	slider->tracking = true;
	slider->start_value = slider->value;
	slider->grab = on_knob ? offset : 0;
	set_lift(slider, 1);
	if (!on_knob) change(slider, get_value_at(slider, distance), SLIDE_ANIMATION);
	if (slider->continuous) send_change(slider);
	return true;
}

static void SDLCALL touch_moved(View *view, Touch *touch) {
	Slider *slider = TO_VIEW(view, Slider);
	if (!slider->tracking) return;
	if (change(slider, get_value_at(slider, get_distance(slider, touch) - slider->grab), ANIMATION_NONE) && slider->continuous) send_change(slider);
}

static void SDLCALL touch_ended(View *view, Touch *touch) {
	Slider *slider = TO_VIEW(view, Slider);
	if (!slider->tracking) return;
	change(slider, get_value_at(slider, get_distance(slider, touch) - slider->grab), ANIMATION_NONE);
	slider->tracking = false;
	set_lift(slider, 0);
	send_change(slider);
}

static void SDLCALL touch_cancelled(View *view, Touch *touch) {
	(void)touch;
	Slider *slider = TO_VIEW(view, Slider);
	if (!slider->tracking) return;
	slider->tracking = false;
	set_lift(slider, 0);
	if (change(slider, slider->start_value, SLIDE_ANIMATION) && slider->continuous) send_change(slider);
}

// 手指沿着滑块移动时继续拖动，垂直于它时改为滚动。
static bool SDLCALL can_cancel_tracking(View *view, const Touch *touch, bool vertical) {
	(void)touch;
	return vertical != TO_VIEW(view, Slider)->vertical;
}

static bool SDLCALL press_began(View *view, const KeyPress *press) {
	Slider *slider = TO_VIEW(view, Slider);
	if (!view->is_first_responder || !slider->enabled || slider->tracking || press->modifiers & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI)) return false;
	double range = slider->max_value - slider->min_value, step = range * KEY_STEP, value;
	if (stops_at_ticks(slider)) step = slider->tick_mark_count > 1 ? range / (slider->tick_mark_count - 1) : 0;
	switch (press->key) {
		case SDLK_RIGHT: case SDLK_UP: value = slider->value + step; break;
		case SDLK_LEFT: case SDLK_DOWN: value = slider->value - step; break;
		case SDLK_PAGEUP: case SDLK_END: value = slider->max_value; break;
		case SDLK_PAGEDOWN: case SDLK_HOME: value = slider->min_value; break;
		default: return false;
	}
	if (change(slider, value, ANIMATION_NONE)) send_change(slider);
	return true;
}

static bool SDLCALL perform_accessibility_action(View *view, AccessibilityAction action) {
	Slider *slider = TO_VIEW(view, Slider);
	if (action == ACCESSIBILITY_ACTION_SHOW_MENU) return false;
	if (action == ACCESSIBILITY_ACTION_PRESS || !slider->enabled || slider->tracking) return true; // 点正中间会改变数值
	const double range = slider->max_value - slider->min_value, step = stops_at_ticks(slider) ? slider->tick_mark_count > 1 ? range / (slider->tick_mark_count - 1) : 0 : range * KEY_STEP;
	if (change(slider, slider->value + (action == ACCESSIBILITY_ACTION_INCREMENT ? step : -step), ANIMATION_NONE)) send_change(slider);
	return true;
}

static bool SDLCALL can_become_first_responder(const View *view) {
	return TO_VIEW(view, Slider)->enabled;
}

static const ViewResponder responder = {
	.touch_began = touch_began, .touch_moved = touch_moved, .touch_ended = touch_ended, .touch_cancelled = touch_cancelled, .can_cancel_tracking = can_cancel_tracking,
	.accepts_first_mouse = view_always_accepts_first_mouse, .press_began = press_began, .can_become_first_responder = can_become_first_responder
};

// MARK: ---LifeCycle---
void slider_set_value(Slider *slider, double value) {
	slider->value = constrain(slider, value);
	view_set_needs_display(&slider->base);
}

void slider_set_vertical(Slider *slider, bool vertical) {
	slider->vertical = vertical;
	slider->base.sizing_rule_horizontal = vertical ? SIZING_RULE_FIT : SIZING_RULE_GROW;
	slider->base.sizing_rule_vertical = vertical ? SIZING_RULE_GROW : SIZING_RULE_FIT;
	view_set_needs_layout(&slider->base);
}

void slider_set_control_size(Slider *slider, ControlSize size) {
	slider->control_size = size;
	view_set_needs_layout(&slider->base);
}

void slider_set_min_value(Slider *slider, double min_value) {
	slider->min_value = min_value;
	view_set_needs_display(&slider->base);
}

void slider_set_max_value(Slider *slider, double max_value) {
	slider->max_value = max_value;
	view_set_needs_display(&slider->base);
}

void slider_set_neutral_value(Slider *slider, double neutral_value) {
	slider->neutral_value = neutral_value;
	view_set_needs_display(&slider->base);
}

void slider_set_track_fill_color(Slider *slider, SDL_Color track_fill_color) {
	slider->track_fill_color = track_fill_color;
	view_set_needs_display(&slider->base);
}

void slider_set_enabled(Slider *slider, bool enabled) {
	slider->enabled = enabled;
	view_set_needs_display(&slider->base);
}

void slider_set_tick_mark_count(Slider *slider, int tick_mark_count) {
	slider->tick_mark_count = tick_mark_count;
	view_set_needs_layout(&slider->base);
}

void slider_init(Slider *slider) {
	*slider = (Slider){.max_value = 1, .neutral_value = -DBL_MAX, .continuous = true, .enabled = true};
	view_init(&slider->base);
	slider->base.view_class = &slider_class;
	slider->base.responder = &responder;
	slider->base.focus_rule = FOCUS_SYSTEM;
	slider_set_vertical(slider, false);
}

Slider *slider_create(void) {
	Slider *slider = calloc(1, sizeof *slider);
	if (!slider) return NULL;
	slider_init(slider);
	view_manage_allocation(&slider->base);
	return slider;
}
