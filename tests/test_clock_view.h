#pragma once
#include "Controls/CalendarView.h"
#include "Controls/ClockView.h"
#include "Controls/DatePicker.h"
#include "test_text_drag.h"

static int clock_changes;

static void SDLCALL count_clock_change(ClockView *clock) {
	(void)clock;
	clock_changes++;
}

// 从中心向 angle 度的方向 distance 处的点，12 点为 0，顺时针。
static SDL_FPoint get_clock_point(const ClockView *clock, float angle, float distance) {
	const View *base = &clock->base;
	angle *= SDL_PI_F / 180;
	return (SDL_FPoint){base->x + 61 + SDL_sinf(angle) * distance, base->y + 61.5f - SDL_cosf(angle) * distance};
}

static void drag_hand(View *root, const ClockView *clock, float from, float distance, const float *angles, int count) {
	SDL_FPoint point = get_clock_point(clock, from, distance);
	press_times(root, point.x, point.y, 1);
	for (int i = 0; i < count; i++) {
		point = get_clock_point(clock, angles[i], distance);
		drag_held(root, point.x, point.y);
	}
	release_held(root, point.x, point.y);
}

static bool time_is(const ClockView *clock, int day, int hour, int minute, int second) {
	const SDL_DateTime *value = &clock->value;
	const bool same = value->day == day && value->hour == hour && value->minute == minute && value->second == second;
	if (!same) fprintf(stderr, "  %d 日 %02d:%02d:%02d\n", value->day, value->hour, value->minute, value->second);
	return same;
}

static void test_clock_view(void) {
	View root;
	init_box(&root, 200, 200);
	ClockView *clock = clock_view_create();
	view_add_subview(&root, &clock->base);
	view_release(&clock->base);
	const SDL_DateTime start = {.year = 2027, .month = 1, .day = 31, .hour = 2, .minute = 30, .second = 20};
	clock_view_set_value(clock, start);
	clock->on_change = count_clock_change;
	clock_changes = 0;
	view_layout(&root);
	assert(clock->base.width == 122 && clock->base.height == 123);
	assert(clock->hands[0].transform.rotation == 75 && clock->hands[1].transform.rotation == 182 && clock->hands[2].transform.rotation == 120);
	// 三根指针，按住的位置不会让时间改变。
	drag_hand(&root, clock, 78, 30, NULL, 0);
	assert(time_is(clock, 31, 2, 30, 20) && clock_changes == 0);
	drag_hand(&root, clock, 75, 30, (float[]){100, 105}, 2);
	assert(time_is(clock, 31, 3, 30, 20) && clock_changes == 1);
	drag_hand(&root, clock, 182, 45, (float[]){240}, 1);
	assert(time_is(clock, 31, 3, 40, 20));
	drag_hand(&root, clock, 120, 40, (float[]){90}, 1);
	assert(time_is(clock, 31, 3, 40, 15));
	// 转过 12 点时进位，从晚上转到第二天，也可以转回来。
	clock_view_set_value(clock, (SDL_DateTime){.year = 2027, .month = 1, .day = 31, .hour = 23, .minute = 50});
	drag_hand(&root, clock, 300, 45, (float[]){330, 0, 30}, 3);
	assert(time_is(clock, 1, 0, 5, 0) && clock->value.month == 2);
	drag_hand(&root, clock, 30, 45, (float[]){0, 330}, 2);
	assert(time_is(clock, 31, 23, 55, 0));
	// 太远时点不到，长的指针够得到更远的地方。
	clock_changes = 0;
	drag_hand(&root, clock, 350, 40, (float[]){90}, 1); // 时针在 357.5 度，长 37
	assert(clock_changes == 0);
	drag_hand(&root, clock, 200, 30, (float[]){90}, 1);
	assert(clock_changes == 0);
	// 点上午或下午切换。
	const SDL_FPoint period = {clock->base.x + 61, clock->base.y + 79};
	press_times(&root, period.x, period.y, 1);
	release_held(&root, period.x, period.y);
	assert(time_is(clock, 31, 11, 55, 0) && clock_changes == 1);
	// 没有秒针时点不到它，范围以外停在一端。
	clock_view_set_shows_seconds(clock, false);
	drag_hand(&root, clock, 0, 20, (float[]){90}, 1);
	assert(clock->value.second == 0);
	clock_view_set_limits(clock, (SDL_DateTime){.year = 2027, .month = 1, .day = 31, .hour = 9}, (SDL_DateTime){.year = 2027, .month = 1, .day = 31, .hour = 12});
	drag_hand(&root, clock, 330, 50, (float[]){0, 60}, 2);
	assert(time_is(clock, 31, 12, 0, 0));
	clock_view_set_enabled(clock, false);
	clock_changes = 0;
	drag_hand(&root, clock, 0, 50, (float[]){90}, 1);
	assert(clock_changes == 0 && clock->base.opacity < 1);
	view_destroy(&root);
	printf("PASS: %s\n", __func__);
}

// 窗口没有激活时，点日期只激活窗口，步进器也一样，与 NSDatePicker 相同。
static void test_date_first_mouse(void) {
	View root;
	init_box(&root, 400, 400);
	root.axis = AXIS_VERTICAL;
	DatePicker *picker = date_picker_create(DATE_PICKER_YEAR_MONTH_DAY | DATE_PICKER_HOUR_MINUTE);
	View *const views[] = {clock_view_as_view(clock_view_create()), calendar_view_as_view(calendar_view_create()), date_picker_as_view(picker)};
	for (int i = 0; i < 3; i++) view_add_subview(&root, views[i]), view_release(views[i]);
	view_layout(&root);
	for (int i = 0; i < 3; i++) assert(!view_accepts_first_mouse(&root, (SDL_FPoint){views[i]->x + 20, views[i]->y + views[i]->height / 2}));
	const View *stepper = &picker->stepper.base;
	assert(stepper->width > 0 && !view_accepts_first_mouse(&root, (SDL_FPoint){stepper->x + 4, stepper->y + 4}));
	view_destroy(&root);
	printf("PASS: %s\n", __func__);
}
