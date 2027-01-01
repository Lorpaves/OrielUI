#include "ClockView.h"
#include "Foundation/DateMath.h"
#include "Platform/SystemDate.h"
#include <stdlib.h>

// 以下从 macOS 27 的 NSDatePickerCell 的 _drawAnalogClockWithFrame:inView: 和 _analogClockTrackAtPoint:inRect:forState: 中读取，
// 表盘和指针的形状按系统图片的尺寸自己画。
#define WIDTH 122.0f
#define HEIGHT 123.0f
#define FACE_SIZE 120.0f
#define RIM_WIDTH 5.5f
#define FONT_SIZE 13.0f
#define NUMBER_RADIUS_X 45.0f // 数字的中心离表盘中心的距离
#define NUMBER_RADIUS_Y 43.3f
#define PERIOD_CENTER 79.0f   // 上午和下午的中心离顶部的距离
#define DISABLED_OPACITY 0.5f

enum { HAND_HOUR, HAND_MINUTE, HAND_SECOND, HAND_COUNT };

static const struct {
	float width, length, tail; // 从中心向外的长度，以及另一边的长度
	float reach;               // 离中心这么近才能拖动
	float tolerance;           // 左右多少度以内
	DateElement element;
	float degrees;             // 转多少度为 1
} hands[HAND_COUNT] = {
	{3, 34, 0, 37, 10, DATE_HOUR, 30}, {3, 52, 0, 53, 5, DATE_MINUTE, 6}, {1, 52, 7, 53, 5, DATE_SECOND, 6}
};

static ClockView *to_clock(const View *view) {
	return TO_VIEW(view, ClockView);
}

// MARK: ---时间---
// 从 12 点开始顺时针的角度，时针和分针随着更小的单位移动。
static float get_angle(const ClockView *clock, int hand) {
	const SDL_DateTime *value = &clock->value;
	switch (hand) {
		case HAND_HOUR: return (float)(value->hour % 12) * 30 + (float)value->minute * 0.5f;
		case HAND_MINUTE: return (float)value->minute * 6 + (clock->shows_seconds ? (float)value->second * 0.1f : 0);
		default: return (float)value->second * 6;
	}
}

static void update_hands(ClockView *clock) {
	const SystemDateFormat *format = system_date_get_format();
	for (int i = 0; i < HAND_COUNT; i++) clock->hands[i].transform.rotation = get_angle(clock, i);
	clock->hands[HAND_SECOND].hidden = clock->pins[1].hidden = !clock->shows_seconds;
	label_set_text(&clock->period, clock->value.hour < 12 ? format->am : format->pm);
	view_set_needs_display(&clock->base);
}

void clock_view_set_value(ClockView *clock, SDL_DateTime value) {
	date_constrain(&value, &clock->min_value, &clock->max_value);
	clock->value = value;
	update_hands(clock);
}

// 用户改变之后调用，之后不能再使用 clock。
static void change_value(ClockView *clock, SDL_DateTime value) {
	const SDL_DateTime old = clock->value;
	clock_view_set_value(clock, value);
	if (date_compare(&old, &clock->value) != 0 && clock->on_change) clock->on_change(clock);
}

// MARK: ---布局---
static Size SDLCALL fitting_size(View *view, float width, float height) {
	(void)view, (void)width, (void)height;
	return (Size){WIDTH, HEIGHT};
}

static SDL_FPoint get_center(const View *view) {
	return (SDL_FPoint){view->x + WIDTH / 2, view->y + HEIGHT / 2};
}

static void center_view(View *view, float x, float y) {
	view_layout_in(view, (SDL_FRect){x - view->width / 2, y - view->height / 2, view->width, view->height});
}

static bool SDLCALL layout_subviews(View *view, LayoutStep step) {
	ClockView *clock = to_clock(view);
	if (step != LAYOUT_POSITION) return true;
	const SDL_FPoint center = get_center(view);
	center_view(&clock->face, center.x, center.y);
	for (int i = 0; i < 12; i++) {
		const float angle = (float)(i + 1) * 30 * SDL_PI_F / 180;
		center_view(&clock->numbers[i].base, center.x + SDL_sinf(angle) * NUMBER_RADIUS_X, center.y - SDL_cosf(angle) * NUMBER_RADIUS_Y);
	}
	center_view(&clock->period.base, center.x, view->y + PERIOD_CENTER);
	for (int i = 0; i < HAND_COUNT; i++) {
		View *hand = &clock->hands[i];
		view_layout_in(hand, (SDL_FRect){center.x - hands[i].width / 2, center.y - hands[i].length, hands[i].width, hands[i].length + hands[i].tail});
	}
	for (int i = 0; i < 2; i++) center_view(&clock->pins[i], center.x, center.y);
	return true;
}

static void SDLCALL get_accessibility(const View *view, AccessibilityElement *element) {
	element->role = ACCESSIBILITY_ROLE_DATE_FIELD;
	element->enabled = to_clock(view)->enabled;
}

static const ViewClass clock_class = {.fitting_size = fitting_size, .layout_subviews = layout_subviews, .get_accessibility = get_accessibility};

// MARK: ---响应---
static float normalize_angle(float angle) {
	angle = SDL_fmodf(angle, 360);
	return angle > 180 ? angle - 360 : angle <= -180 ? angle + 360 : angle;
}

// 指针相对于中心的角度和距离。
static float get_pointer_angle(const View *view, SDL_FPoint point, float *distance) {
	const SDL_FPoint center = get_center(view);
	const float x = point.x - center.x, y = center.y - point.y;
	*distance = SDL_sqrtf(x * x + y * y);
	return SDL_atan2f(x, y) * 180 / SDL_PI_F;
}

static bool SDLCALL touch_began(View *view, Touch *touch) {
	ClockView *clock = to_clock(view);
	const SDL_FPoint point = touch_get_location(touch, view);
	float distance;
	const float angle = get_pointer_angle(view, point, &distance);
	clock->dragged = -1;
	if (!clock->enabled || distance < 1) return true;
	for (int i = HAND_SECOND; i >= 0 && clock->dragged < 0; i--) { // 重叠时先是上面的
		if (i == HAND_SECOND && !clock->shows_seconds) continue;
		if (distance < hands[i].reach && SDL_fabsf(normalize_angle(angle - get_angle(clock, i))) <= hands[i].tolerance) clock->dragged = i;
	}
	if (clock->dragged >= 0 || !view_contains(&clock->period.base, point)) return true;
	SDL_DateTime value = clock->value;
	date_add(&value, DATE_PERIOD, 1);
	change_value(clock, value);
	return true;
}

static void SDLCALL touch_moved(View *view, Touch *touch) {
	ClockView *clock = to_clock(view);
	float distance;
	const float angle = get_pointer_angle(view, touch_get_location(touch, view), &distance);
	if (clock->dragged < 0 || distance < 1) return;
	const int amount = (int)SDL_lroundf(normalize_angle(angle - get_angle(clock, clock->dragged)) / hands[clock->dragged].degrees);
	if (!amount) return;
	SDL_DateTime value = clock->value;
	date_add(&value, hands[clock->dragged].element, amount);
	change_value(clock, value);
}

static void SDLCALL touch_ended(View *view, Touch *touch) {
	(void)touch;
	to_clock(view)->dragged = -1;
}

// 拖动指针时不滚动。
static bool SDLCALL can_cancel_tracking(View *view, const Touch *touch, bool vertical) {
	(void)touch, (void)vertical;
	return to_clock(view)->dragged < 0;
}

// 窗口没有激活时，第一次点击只激活窗口，与 NSDatePicker 相同。
static const ViewResponder clock_responder = {
	.touch_began = touch_began, .touch_moved = touch_moved, .touch_ended = touch_ended, .touch_cancelled = touch_ended, .can_cancel_tracking = can_cancel_tracking
};

// MARK: ---设置---
void clock_view_set_limits(ClockView *clock, SDL_DateTime min_value, SDL_DateTime max_value) {
	clock->min_value = min_value;
	clock->max_value = max_value;
	clock_view_set_value(clock, clock->value);
}

void clock_view_set_shows_seconds(ClockView *clock, bool shows_seconds) {
	clock->shows_seconds = shows_seconds;
	update_hands(clock);
}

void clock_view_set_enabled(ClockView *clock, bool enabled) {
	clock->enabled = enabled;
	clock->base.opacity = enabled ? 1 : DISABLED_OPACITY;
	if (!enabled) clock->dragged = -1;
	view_set_needs_display(&clock->base);
}

// MARK: ---LifeCycle---
static void add_shape(View *parent, View *view, float width, float height, float radius, SDL_Color color) {
	view_init(view);
	view->sizing_rule_horizontal = view->sizing_rule_vertical = SIZING_RULE_FIXED;
	view->width = width;
	view->height = height;
	view->corner_radius = (CornerRadii){radius, radius, radius, radius};
	view->background = background_color(color);
	view_add_subview(parent, view);
}

static void add_label(View *parent, Label *label, const char *text, SDL_Color color) {
	label_init(label, text);
	label_set_font(label, FONT_SIZE, FONT_WEIGHT_REGULAR);
	label->text_color = color;
	label->max_lines = 1;
	view_add_subview(parent, &label->base);
}

void clock_view_init(ClockView *clock) {
	static const SDL_Color black = {0, 0, 0, 255}, red = {255, 59, 48, 255};
	// 边框从上到下由亮变暗。
	static const Gradient rim = {.end = {0, 1}, .stop_count = 3, .stops = {{{209, 231, 237, 255}, 0.02f}, {{163, 173, 175, 255}, 0.5f}, {{117, 117, 116, 255}, 0.98f}}};
	*clock = (ClockView){.shows_seconds = true, .enabled = true, .dragged = -1};
	View *base = &clock->base, *face = &clock->face;
	view_init(base);
	base->view_class = &clock_class;
	base->responder = &clock_responder;
	base->appearance = APPEARANCE_LIGHT; // 与系统相同，深色外观时也是白色的表盘
	const float inner = FACE_SIZE - RIM_WIDTH * 2;
	add_shape(base, face, FACE_SIZE, FACE_SIZE, FACE_SIZE / 2, black);
	face->background = background_gradient(&rim);
	face->padding = (EdgeInset){RIM_WIDTH, RIM_WIDTH, RIM_WIDTH, RIM_WIDTH};
	add_shape(face, &clock->plate, inner, inner, inner / 2, (SDL_Color){252, 253, 254, 255});
	clock->plate.inner_shadow = (Shadow){.color = black, .radius = 2, .offset_y = 1, .opacity = 0.5f};
	for (int i = 0; i < 12; i++) {
		char text[4];
		SDL_snprintf(text, sizeof text, "%d", i + 1);
		add_label(base, &clock->numbers[i], text, black);
	}
	add_label(base, &clock->period, "", (SDL_Color){170, 170, 170, 255});
	for (int i = 0; i < HAND_COUNT; i++) {
		View *hand = &clock->hands[i];
		const float length = hands[i].length + hands[i].tail;
		if (i == HAND_SECOND) add_shape(base, &clock->pins[0], 6, 6, 3, black); // 在秒针下面
		add_shape(base, hand, hands[i].width, length, hands[i].width / 2, i == HAND_SECOND ? red : black);
		hand->anchor_point = (SDL_FPoint){0.5f, hands[i].length / length};
	}
	add_shape(base, &clock->pins[1], 3, 3, 1.5f, red);
	SDL_DateTime now;
	date_get_now(&now);
	clock_view_set_value(clock, now);
}

ClockView *clock_view_create(void) {
	ClockView *clock = calloc(1, sizeof *clock);
	if (!clock) return NULL;
	clock_view_init(clock);
	view_manage_allocation(&clock->base);
	return clock;
}
