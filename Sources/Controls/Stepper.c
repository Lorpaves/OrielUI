#include "Stepper.h"
#include "ControlDraw.h"
#include "Foundation/utils.h"
#include <stdlib.h>

// 以下从 macOS 27 的 NSStepper 的图层读取。
typedef struct Metrics {
	float width, height, corner_radius;
	float overflow;    // 上下各超出布局多少
	float line_inset;  // 中间的线到左右边缘的距离
	float arrow_width;
} Metrics;

static const Metrics metrics[CONTROL_SIZE_COUNT] = {
	[CONTROL_SIZE_REGULAR] = {20, 24, 6, 0, 3, 11}, [CONTROL_SIZE_SMALL] = {17, 20, 5, 0, 3, 8.94f}, [CONTROL_SIZE_MINI] = {13, 16, 4, 2, 2, 7.6f},
	[CONTROL_SIZE_LARGE] = {23, 28, 7, 0, 4, 11}, [CONTROL_SIZE_EXTRA_LARGE] = {30, 36, 9, 0, 5, 11}
};

#define ARROW_RATIO (5.11f / 8.94f)
#define DISABLED_OPACITY 0.5f             // 底色，到头的一半也是
#define REPEAT_DELAY SDL_MS_TO_NS(500)    // 以下由 getPeriodicDelay:interval: 得到
#define REPEAT_INTERVAL SDL_MS_TO_NS(100)

// MARK: ---布局---
static Size SDLCALL fitting_size(View *view, float width, float height) {
	(void)width;
	(void)height;
	const Metrics *m = &metrics[TO_VIEW(view, Stepper)->control_size];
	return (Size){m->width, m->height};
}

static float SDLCALL get_min_width(View *view) {
	return metrics[TO_VIEW(view, Stepper)->control_size].width;
}

static float SDLCALL get_min_height(View *view) {
	return metrics[TO_VIEW(view, Stepper)->control_size].height;
}

// 视图比步进器大时放在正中。
static SDL_FRect get_bounds(const Stepper *stepper) {
	const Metrics *m = &metrics[stepper->control_size];
	const View *view = &stepper->base;
	return (SDL_FRect){
		view->x + (view->width - m->width) / 2, view->y + (view->height - m->height) / 2 - m->overflow, m->width, m->height + m->overflow * 2
	};
}

// MARK: ---绘制---
// 不循环时，上面或下面的一半是否已经到头。
static bool is_at_end(const Stepper *stepper, int part) {
	return !stepper->value_wraps && (part ? stepper->value <= stepper->min_value : stepper->value >= stepper->max_value);
}

static bool draw_part(const Stepper *stepper, int part, ViewDrawContext *ctx) {
	static ControlSymbol arrows[] = {
		{.data = "M.785 4.325L4.47 .785L8.155 4.325", .size = {8.94f, 5.11f}, .stroke = 1.57f}, {.data = "M.785 .785L4.47 4.325L8.155 .785", .size = {8.94f, 5.11f}, .stroke = 1.57f}
	};
	const Metrics *m = &metrics[stepper->control_size];
	const SDL_FRect bounds = get_bounds(stepper);
	const float radius = m->corner_radius, height = bounds.h / 2;
	View half = {
		.x = bounds.x, .y = bounds.y + (part ? height : 0), .width = bounds.w, .height = height, .background = background_color(COLOR_FILL),
		.opacity = stepper->enabled && !is_at_end(stepper, part) ? 1 : DISABLED_OPACITY,
		.corner_radius = part ? (CornerRadii){.bottom_left = radius, .bottom_right = radius} : (CornerRadii){.top_left = radius, .top_right = radius}
	};
	if (!view_draw_background(&half, ctx)) return false;
	if (stepper->pressed == part) {
		half.background = background_color(COLOR_QUATERNARY_LABEL);
		half.opacity = 1;
		if (!view_draw_background(&half, ctx)) return false;
	}
	const SDL_Color active = ctx->dark ? (SDL_Color){255, 255, 255, 229} : (SDL_Color){0, 0, 0, 216};
	const SDL_Color color = !stepper->enabled ? COLOR_TERTIARY_LABEL : view_window_is_active(ctx) ? active : COLOR_SECONDARY_LABEL;
	const float width = m->arrow_width, arrow_height = width * ARROW_RATIO;
	const SDL_FRect arrow = {half.x + (half.width - width) / 2, half.y + (height - arrow_height) / 2, width, arrow_height};
	return control_draw_symbol(&arrows[part], arrow, color, &((Stepper *)stepper)->arrow_caches[part], ctx);
}

static bool SDLCALL draw_content(const View *view, ViewDrawContext *ctx) {
	const Stepper *stepper = TO_VIEW(view, Stepper);
	if (!draw_part(stepper, 0, ctx) || !draw_part(stepper, 1, ctx)) return false;
	if (stepper->pressed >= 0) return true;
	const SDL_FRect bounds = get_bounds(stepper);
	const float inset = metrics[stepper->control_size].line_inset;
	const Uint8 level = ctx->dark ? 255 : 0;
	return control_draw_shape((SDL_FRect){bounds.x + inset, bounds.y + bounds.h / 2 - 0.5f, bounds.w - inset * 2, 1}, 0.5f, (SDL_Color){level, level, level, 32}, ctx);
}

static bool SDLCALL focus_ring_mask_bounds(const View *view, SDL_FRect *bounds, float *corner_radius) {
	const Stepper *stepper = TO_VIEW(view, Stepper);
	*bounds = get_bounds(stepper);
	*corner_radius = metrics[stepper->control_size].corner_radius;
	return true;
}

static void SDLCALL get_accessibility(const View *view, AccessibilityElement *element) {
	const Stepper *stepper = TO_VIEW(view, Stepper);
	element->role = ACCESSIBILITY_ROLE_STEPPER;
	element->value = stepper->value;
	element->min_value = stepper->min_value;
	element->max_value = stepper->max_value;
	element->enabled = stepper->enabled;
}

// MARK: ---响应---
// 之后不能再使用 stepper，on_change 中可能已经释放。
static void step(Stepper *stepper, bool down) {
	double value = stepper->value + (down ? -stepper->increment : stepper->increment);
	if (stepper->value_wraps && value > stepper->max_value) value = stepper->min_value;
	else if (stepper->value_wraps && value < stepper->min_value) value = stepper->max_value;
	stepper_set_value(stepper, value);
	if (stepper->on_change) stepper->on_change(stepper);
}

static void set_pressed(Stepper *stepper, const Touch *touch) {
	const View *view = &stepper->base;
	int pressed = -1;
	if (touch) {
		SDL_FPoint location = touch_get_location(touch, view);
		if (view_contains(view, location)) pressed = location.y >= view->y + view->height / 2;
	}
	if (pressed != stepper->pressed) view_set_needs_display(&stepper->base);
	stepper->pressed = pressed;
}

static bool SDLCALL touch_began(View *view, Touch *touch) {
	Stepper *stepper = TO_VIEW(view, Stepper);
	if (!stepper->enabled) return true; // 仍然挡住后面的视图
	stepper->tracking = true;
	stepper->waits = touch->type == TOUCH_DIRECT;
	stepper->repeat_time = 0;
	set_pressed(stepper, touch);
	if (stepper->autorepeat && !stepper->waits && stepper->pressed >= 0) step(stepper, stepper->pressed);
	return true;
}

static void SDLCALL touch_moved(View *view, Touch *touch) {
	Stepper *stepper = TO_VIEW(view, Stepper);
	if (stepper->tracking) set_pressed(stepper, touch);
}

static void SDLCALL touch_cancelled(View *view, Touch *touch) {
	(void)touch;
	Stepper *stepper = TO_VIEW(view, Stepper);
	stepper->tracking = stepper->waits = false;
	set_pressed(stepper, NULL);
}

static void SDLCALL touch_ended(View *view, Touch *touch) {
	Stepper *stepper = TO_VIEW(view, Stepper);
	if (!stepper->tracking) return;
	touch_moved(view, touch);
	int pressed = stepper->pressed;
	bool changes = !stepper->autorepeat || stepper->waits;
	touch_cancelled(view, touch);
	if (changes && pressed >= 0) step(stepper, pressed);
}

// 手指已经开始连续改变时，不再滚动外面的列表。
static bool SDLCALL can_cancel_tracking(View *view, const Touch *touch, bool vertical) {
	(void)touch;
	(void)vertical;
	const Stepper *stepper = TO_VIEW(view, Stepper);
	return !stepper->autorepeat || stepper->waits;
}

static void SDLCALL repeat_step(View *view) {
	Stepper *stepper = TO_VIEW(view, Stepper);
	if (!stepper->tracking || stepper->pressed < 0) return; // 移到外面时暂停
	stepper->waits = false;
	step(stepper, stepper->pressed);
}

static bool SDLCALL update(View *view, Uint64 now, Uint64 *next) {
	Stepper *stepper = TO_VIEW(view, Stepper);
	if (!stepper->tracking || !stepper->autorepeat) return false;
	if (!stepper->repeat_time) stepper->repeat_time = now + REPEAT_DELAY;
	if (now >= stepper->repeat_time) {
		stepper->repeat_time = SDL_max(stepper->repeat_time + REPEAT_INTERVAL, now);
		view_perform_after_update(view, repeat_step);
	}
	view_request_update(next, stepper->repeat_time);
	return false;
}

static bool SDLCALL press_began(View *view, const KeyPress *press) {
	Stepper *stepper = TO_VIEW(view, Stepper);
	if (!view->is_first_responder || !stepper->enabled || stepper->tracking || press->modifiers & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI)) return false;
	if (press->key != SDLK_UP && press->key != SDLK_DOWN) return false;
	step(stepper, press->key == SDLK_DOWN);
	return true;
}

static bool SDLCALL can_become_first_responder(const View *view) {
	return TO_VIEW(view, Stepper)->enabled;
}

static const ViewResponder responder = {
	.touch_began = touch_began, .touch_moved = touch_moved, .touch_ended = touch_ended, .touch_cancelled = touch_cancelled, .can_cancel_tracking = can_cancel_tracking,
	.accepts_first_mouse = view_always_accepts_first_mouse, .press_began = press_began, .can_become_first_responder = can_become_first_responder
};

// MARK: ---LifeCycle---
void stepper_set_value(Stepper *stepper, double value) {
	stepper->value = SDL_max(stepper->min_value, SDL_min(value, stepper->max_value));
	view_set_needs_display(&stepper->base);
}

void stepper_set_control_size(Stepper *stepper, ControlSize size) {
	stepper->control_size = size;
	view_set_needs_layout(&stepper->base);
}

void stepper_set_min_value(Stepper *stepper, double min_value) {
	stepper->min_value = min_value;
	view_set_needs_display(&stepper->base);
}

void stepper_set_max_value(Stepper *stepper, double max_value) {
	stepper->max_value = max_value;
	view_set_needs_display(&stepper->base);
}

void stepper_set_value_wraps(Stepper *stepper, bool value_wraps) {
	stepper->value_wraps = value_wraps;
	view_set_needs_display(&stepper->base);
}

void stepper_set_enabled(Stepper *stepper, bool enabled) {
	stepper->enabled = enabled;
	view_set_needs_display(&stepper->base);
}

void stepper_deinit(Stepper *stepper) {
	if (!stepper) return;
	for (int i = 0; i < 2; i++) control_clear_symbol(&stepper->arrow_caches[i]);
}

static void SDLCALL deinit_view(View *view) {
	stepper_deinit(TO_VIEW(view, Stepper));
}

static bool SDLCALL perform_accessibility_action(View *view, AccessibilityAction action) {
	Stepper *stepper = TO_VIEW(view, Stepper);
	if (action == ACCESSIBILITY_ACTION_SHOW_MENU) return false;
	if (action != ACCESSIBILITY_ACTION_PRESS && stepper->enabled) step(stepper, action == ACCESSIBILITY_ACTION_DECREMENT);
	return true;
}

static const ViewClass stepper_class = {
	.perform_accessibility_action = perform_accessibility_action,
	.fitting_size = fitting_size, .get_min_width = get_min_width, .get_min_height = get_min_height, .draw_content = draw_content, .update = update,
	.get_drawn_bounds = view_draws_nearby, .focus_ring_mask_bounds = focus_ring_mask_bounds, .get_accessibility = get_accessibility, .deinit = deinit_view
};

void stepper_init(Stepper *stepper) {
	*stepper = (Stepper){.max_value = 59, .increment = 1, .value_wraps = true, .autorepeat = true, .enabled = true, .pressed = -1};
	view_init(&stepper->base);
	stepper->base.view_class = &stepper_class;
	stepper->base.responder = &responder;
	stepper->base.focus_rule = FOCUS_SYSTEM;
}

Stepper *stepper_create(void) {
	Stepper *stepper = calloc(1, sizeof *stepper);
	if (!stepper) return NULL;
	stepper_init(stepper);
	view_manage_allocation(&stepper->base);
	return stepper;
}
