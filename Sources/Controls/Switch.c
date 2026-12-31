#include "Switch.h"
#include "ControlDraw.h"
#include "Foundation/utils.h"
#include <stdlib.h>

// 以下从 macOS 27 的 NSSwitch 的图层读取。
typedef struct Metrics {
	float width, height;           // 轨道
	float knob_width, knob_height; // 滑块
	float inset;                   // 滑块到轨道边缘的距离
	float lifted_width, lifted_height; // 按住时变成的玻璃，比轨道还高
} Metrics;

static const Metrics metrics[CONTROL_SIZE_COUNT] = {
	[CONTROL_SIZE_REGULAR] = {54, 24, 32, 20, 2, 50, 31}, [CONTROL_SIZE_SMALL] = {44, 20, 26, 16, 2, 40, 25},
	[CONTROL_SIZE_MINI] = {36, 16, 21, 13, 1.5f, 33, 20}, [CONTROL_SIZE_LARGE] = {64, 28, 38, 24, 2, 59, 37},
	[CONTROL_SIZE_EXTRA_LARGE] = {64, 28, 38, 24, 2, 59, 37}
};

#define LIFT_ANIMATION ANIMATION_EASE_IN_OUT(0.2f)

static float get_travel(const Switch *control) {
	const Metrics *m = &metrics[control->control_size];
	return m->width - m->knob_width - m->inset * 2;
}

// 视图比开关大时放在正中。
static SDL_FRect get_track(const Switch *control) {
	const Metrics *m = &metrics[control->control_size];
	const View *view = &control->base;
	return (SDL_FRect){view->x + (view->width - m->width) / 2, view->y + (view->height - m->height) / 2, m->width, m->height};
}

// MARK: ---布局和绘制---
static Size SDLCALL fitting_size(View *view, float width, float height) {
	(void)width;
	(void)height;
	const Metrics *m = &metrics[TO_VIEW(view, Switch)->control_size];
	return (Size){m->width, m->height};
}

static float SDLCALL get_min_width(View *view) {
	return metrics[TO_VIEW(view, Switch)->control_size].width;
}

static float SDLCALL get_min_height(View *view) {
	return metrics[TO_VIEW(view, Switch)->control_size].height;
}

static bool SDLCALL draw_content(const View *view, ViewDrawContext *ctx) {
	const Switch *control = TO_VIEW(view, Switch);
	const Metrics *m = &metrics[control->control_size];
	SDL_FRect track = get_track(control);
	ControlFill fill = {.on = control->position, .pressed = control->lift, .accented = view_window_is_active(ctx), .enabled = control->enabled};
	if (!control_draw_shape(track, track.h / 2, control_get_fill_color(fill, ctx->dark), ctx)) return false;
	return control_draw_knob(&(ControlKnob){
		.center = {track.x + m->inset + control->position * get_travel(control) + m->knob_width / 2, track.y + track.h / 2},
		.size = {m->knob_width, m->knob_height}, .lifted_size = {m->lifted_width, m->lifted_height}, .lift = control->lift
	}, ctx);
}

static bool SDLCALL focus_ring_mask_bounds(const View *view, SDL_FRect *bounds, float *corner_radius) {
	*bounds = get_track(TO_VIEW(view, Switch));
	*corner_radius = bounds->h / 2;
	return true;
}

static void SDLCALL animatable(View *view, AnimatableList *list) {
	Switch *control = TO_VIEW(view, Switch);
	animatable_add_number(list, &control->position);
	animatable_add_number(list, &control->lift);
}

static void SDLCALL get_accessibility(const View *view, AccessibilityElement *element) {
	const Switch *control = TO_VIEW(view, Switch);
	element->role = ACCESSIBILITY_ROLE_SWITCH;
	element->value = control->state == CONTROL_STATE_ON;
	element->enabled = control->enabled;
}

static const ViewClass switch_class = {
	.fitting_size = fitting_size, .get_min_width = get_min_width, .get_min_height = get_min_height, .draw_content = draw_content,
	.get_drawn_bounds = view_draws_nearby, .focus_ring_mask_bounds = focus_ring_mask_bounds, .animatable = animatable, .get_accessibility = get_accessibility
};

// MARK: ---响应---
static void show(Switch *control, bool on, float lift, Animation animation) {
	control->shows_on = on;
	animation_begin(&control->base, animation);
	control->position = on;
	control->lift = lift;
	animation_end();
	view_set_needs_display(&control->base);
}

// 用户改变为 on。
static void change(Switch *control, bool on) {
	bool changed = on != (control->state == CONTROL_STATE_ON);
	control->state = on ? CONTROL_STATE_ON : CONTROL_STATE_OFF;
	show(control, on, 0, SWITCH_ANIMATION);
	if (changed && control->on_change) control->on_change(control); // 里面可能释放 control
}

static bool SDLCALL touch_began(View *view, Touch *touch) {
	Switch *control = TO_VIEW(view, Switch);
	if (!control->enabled) return true; // 仍然挡住后面的视图
	control->tracking = true;
	control->crossed = false;
	control->start = touch_get_location(touch, view).x;
	show(control, control->state == CONTROL_STATE_ON, 1, LIFT_ANIMATION);
	return true;
}

static void SDLCALL touch_moved(View *view, Touch *touch) {
	Switch *control = TO_VIEW(view, Switch);
	if (!control->tracking) return;
	bool was_on = control->state == CONTROL_STATE_ON;
	float moved = touch_get_location(touch, view).x - control->start;
	bool on = (was_on ? -moved : moved) >= get_travel(control) / 2 ? !was_on : was_on;
	if (on == control->shows_on) return;
	control->crossed = true;
	show(control, on, 1, SWITCH_ANIMATION);
}

static void SDLCALL touch_ended(View *view, Touch *touch) {
	Switch *control = TO_VIEW(view, Switch);
	if (!control->tracking) return;
	touch_moved(view, touch);
	control->tracking = false;
	bool was_on = control->state == CONTROL_STATE_ON;
	change(control, control->crossed ? control->shows_on : was_on != view_contains(view, touch_get_location(touch, view)));
}

static void SDLCALL touch_cancelled(View *view, Touch *touch) {
	(void)touch;
	Switch *control = TO_VIEW(view, Switch);
	if (!control->tracking) return;
	control->tracking = false;
	show(control, control->state == CONTROL_STATE_ON, 0, SWITCH_ANIMATION);
}

// 手指竖直移动时改为滚动，横向时继续拖动滑块。
static bool SDLCALL can_cancel_tracking(View *view, const Touch *touch, bool vertical) {
	(void)view;
	(void)touch;
	return vertical;
}

static bool SDLCALL press_began(View *view, const KeyPress *press) {
	Switch *control = TO_VIEW(view, Switch);
	if (!view->is_first_responder || !control->enabled || control->tracking || press->modifiers & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI)) return false;
	bool on = control->state == CONTROL_STATE_ON;
	if (press->key == SDLK_SPACE) on = press->repeats ? on : !on; // 按住不放时只切换一次
	else if (press->key == SDLK_RIGHT) on = true;
	else if (press->key == SDLK_LEFT) on = false;
	else return false;
	if (on != (control->state == CONTROL_STATE_ON)) change(control, on);
	return true;
}

static bool SDLCALL can_become_first_responder(const View *view) {
	return TO_VIEW(view, Switch)->enabled;
}

static const ViewResponder responder = {
	.touch_began = touch_began, .touch_moved = touch_moved, .touch_ended = touch_ended, .touch_cancelled = touch_cancelled, .can_cancel_tracking = can_cancel_tracking,
	.accepts_first_mouse = view_always_accepts_first_mouse, .press_began = press_began, .can_become_first_responder = can_become_first_responder
};

// MARK: ---LifeCycle---
void switch_set_state(Switch *control, ControlState state) {
	control->state = state == CONTROL_STATE_OFF ? CONTROL_STATE_OFF : CONTROL_STATE_ON;
	control->shows_on = control->state == CONTROL_STATE_ON;
	control->position = control->shows_on;
	view_set_needs_display(&control->base);
}

void switch_set_control_size(Switch *control, ControlSize size) {
	control->control_size = size;
	view_set_needs_layout(&control->base);
}

void switch_set_enabled(Switch *control, bool enabled) {
	control->enabled = enabled;
	view_set_needs_display(&control->base);
}

void switch_init(Switch *control) {
	*control = (Switch){.enabled = true};
	view_init(&control->base);
	control->base.view_class = &switch_class;
	control->base.responder = &responder;
	control->base.focus_rule = FOCUS_SYSTEM;
}

Switch *switch_create(void) {
	Switch *control = calloc(1, sizeof *control);
	if (!control) return NULL;
	switch_init(control);
	view_manage_allocation(&control->base);
	return control;
}
