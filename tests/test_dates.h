#pragma once
#include "Controls/CalendarView.h"
#include "Controls/DatePicker.h"
#include "Foundation/DateMath.h"
#include "Platform/SystemDate.h"
#include "test_popover.h"

static SDL_DateTime make_date(int year, int month, int day, int hour, int minute, int second) {
	return (SDL_DateTime){.year = year, .month = month, .day = day, .hour = hour, .minute = minute, .second = second};
}

// 不受本机的语言影响。
static void set_date_format(const char *date, const char *joiner, const char *time, const char *title, int first_weekday) {
	SystemDateFormat *format = (SystemDateFormat *)system_date_get_format();
	SDL_strlcpy(format->date, date, sizeof format->date);
	SDL_strlcpy(format->joiner, joiner, sizeof format->joiner);
	SDL_strlcpy(format->time, time, sizeof format->time);
	SDL_strlcpy(format->title, title, sizeof format->title);
	SDL_strlcpy(format->am, "AM", sizeof format->am);
	SDL_strlcpy(format->pm, "PM", sizeof format->pm);
	SDL_strlcpy(format->months[11], "Dec", sizeof format->months[11]);
	format->first_weekday = first_weekday;
}

// 期望的结果由 NSDatePicker 的上下方向键得到。
static void test_date_math(void) {
	const struct { int from[6]; DateElement element; int amount, to[6]; } cases[] = {
		{{2026, 12, 31, 23, 59, 59}, DATE_DAY, 1, {2027, 1, 1, 23, 59, 59}}, {{2026, 12, 31, 23, 59, 59}, DATE_MONTH, 1, {2027, 1, 31, 23, 59, 59}},
		{{2026, 1, 31, 10, 0, 0}, DATE_MONTH, 1, {2026, 2, 28, 10, 0, 0}}, {{2026, 3, 1, 10, 0, 0}, DATE_DAY, -1, {2026, 2, 28, 10, 0, 0}},
		{{2024, 2, 29, 10, 0, 0}, DATE_YEAR, 1, {2025, 2, 28, 10, 0, 0}}, {{2026, 12, 31, 23, 59, 59}, DATE_HOUR, 1, {2027, 1, 1, 0, 59, 59}},
		{{2026, 12, 31, 23, 59, 59}, DATE_MINUTE, 1, {2027, 1, 1, 0, 0, 59}}, {{2026, 12, 31, 23, 59, 59}, DATE_SECOND, 1, {2027, 1, 1, 0, 0, 0}},
		{{2026, 12, 31, 10, 59, 59}, DATE_PERIOD, 1, {2026, 12, 31, 22, 59, 59}}, {{2024, 3, 1, 0, 0, 0}, DATE_SECOND, -1, {2024, 2, 29, 23, 59, 59}}
	};
	for (size_t i = 0; i < SDL_arraysize(cases); i++) {
		const int *a = cases[i].from, *b = cases[i].to;
		SDL_DateTime date = make_date(a[0], a[1], a[2], a[3], a[4], a[5]);
		const SDL_DateTime expected = make_date(b[0], b[1], b[2], b[3], b[4], b[5]);
		date_add(&date, cases[i].element, cases[i].amount);
		assert(date_compare(&date, &expected) == 0);
	}
	const SDL_DateTime epoch = make_date(1970, 1, 1, 0, 0, 0);
	assert(date_to_days(&epoch) == 0);
	for (Sint64 days = -200000; days < 200000; days += 137) { // 与 SDL 的算法一致
		SDL_DateTime date = {0};
		date_set_days(&date, days);
		assert(date_to_days(&date) == days && date.day_of_week == SDL_GetDayOfWeek(date.year, date.month, date.day));
	}
	printf("PASS: %s\n", __func__);
}

static bool picker_shows(const DatePicker *picker, const char *expected) {
	char text[96] = "";
	for (int i = 0; i < picker->segment_count; i++) SDL_strlcat(text, label_get_text(&picker->segments[i].label), sizeof text);
	if (SDL_strcmp(text, expected) == 0) return true;
	fprintf(stderr, "日期为 %s，应为 %s\n", text, expected);
	return false;
}

static void test_date_formats(void) {
	const DatePickerElements both = DATE_PICKER_YEAR_MONTH_DAY | DATE_PICKER_HOUR_MINUTE;
	const struct { const char *date, *joiner, *time; DatePickerElements elements; const char *shown; } cases[] = {
		{"y/M/d", " ", "HH:mm:ss", both | DATE_PICKER_HOUR_MINUTE_SECOND, "2026/3/7 09:05:30"}, {"y/M/d", " ", "HH:mm:ss", both, "2026/3/7 09:05"},
		{"M/d/y", ", ", "h:mm:ss\u202fa", both, "3/7/2026, 9:05\u202fAM"}, {"M/d/y", ", ", "h:mm:ss a", DATE_PICKER_YEAR_MONTH, "3/2026"},
		{"dd.MM.y", ", ", "HH:mm:ss", DATE_PICKER_YEAR_MONTH_DAY, "07.03.2026"}, {"dd.MM.y", ", ", "HH:mm:ss", DATE_PICKER_YEAR_MONTH, "03.2026"},
		{"y年M月d日", " ", "HH:mm:ss", DATE_PICKER_YEAR_MONTH, "2026年3月"}, {"y年M月d日", " ", "ah:mm:ss", both, "2026年3月7日 AM9:05"},
		{"yyyy'-'MM-dd", " ", "HH:mm:ss", DATE_PICKER_HOUR_MINUTE, "09:05"}
	};
	for (size_t i = 0; i < SDL_arraysize(cases); i++) {
		set_date_format(cases[i].date, cases[i].joiner, cases[i].time, "MMM y", 0);
		DatePicker *picker = date_picker_create(cases[i].elements);
		date_picker_set_value(picker, make_date(2026, 3, 7, 9, 5, 30));
		assert(picker_shows(picker, cases[i].shown));
		view_layout(&picker->base);
		const float width = picker->field.width;
		date_picker_set_value(picker, make_date(2028, 12, 28, 20, 48, 48)); // 宽度不随数字改变
		view_layout(&picker->base);
		assert(picker->field.width == width && picker->field.height == 24);
		view_release(&picker->base);
	}
	printf("PASS: %s\n", __func__);
}

static int date_changes;

static void SDLCALL note_date(DatePicker *picker) {
	(void)picker;
	date_changes++;
}

static void select_element(DatePicker *picker, DateElement element) {
	for (int i = 0; i < picker->segment_count; i++) {
		if (picker->segments[i].element == (int)element) picker->selected = i;
	}
}

// 期望的结果由 NSDatePicker 得到：依次按键之后，以及再过 0.5 秒之后。
static void test_date_typing(void) {
	const struct { DateElement element; const char *keys; int typed[5], settled[5]; } cases[] = {
		{DATE_MONTH, "3", {2026, 3, 20, 22, 30}, {2026, 3, 20, 22, 30}}, {DATE_MONTH, "1", {2026, 5, 20, 22, 30}, {2026, 1, 20, 22, 30}},
		{DATE_MONTH, "12", {2026, 12, 20, 22, 30}, {2026, 12, 20, 22, 30}}, {DATE_MONTH, "13", {2026, 5, 20, 22, 30}, {2026, 1, 20, 22, 30}},
		{DATE_MONTH, "02", {2026, 2, 20, 22, 30}, {2026, 2, 20, 22, 30}}, {DATE_DAY, "4", {2026, 5, 4, 22, 30}, {2026, 5, 4, 22, 30}},
		{DATE_DAY, "31", {2026, 5, 31, 22, 30}, {2026, 5, 31, 22, 30}}, {DATE_DAY, "32", {2026, 5, 20, 22, 30}, {2026, 5, 3, 22, 30}},
		{DATE_YEAR, "1999", {1999, 5, 20, 22, 30}, {1999, 5, 20, 22, 30}}, {DATE_YEAR, "99", {2026, 5, 20, 22, 30}, {99, 5, 20, 22, 30}},
		{DATE_HOUR, "5", {2026, 5, 20, 17, 30}, {2026, 5, 20, 17, 30}}, {DATE_HOUR, "13", {2026, 5, 20, 22, 30}, {2026, 5, 20, 13, 30}},
		{DATE_MINUTE, "7", {2026, 5, 20, 22, 7}, {2026, 5, 20, 22, 7}}, {DATE_PERIOD, "a", {2026, 5, 20, 10, 30}, {2026, 5, 20, 10, 30}},
		{DATE_DAY, "00", {2026, 5, 20, 22, 30}, {2026, 5, 20, 22, 30}}
	};
	set_date_format("M/d/y", ", ", "h:mm:ss a", "MMM y", 0);
	View root;
	init_box(&root, 300, 60);
	DatePicker *picker = date_picker_create(DATE_PICKER_YEAR_MONTH_DAY | DATE_PICKER_HOUR_MINUTE_SECOND);
	picker->on_change = note_date;
	view_add_subview(&root, &picker->base);
	view_release(&picker->base);
	view_layout(&root);
	view_become_first_responder(&picker->base);
	assert(picker->selected == 0);
	Uint64 now = SDL_NS_PER_SECOND * 50, next = 0;
	for (size_t i = 0; i < SDL_arraysize(cases); i++) {
		date_picker_set_value(picker, make_date(2026, 5, 20, 22, 30, 40));
		select_element(picker, cases[i].element);
		for (const char *key = cases[i].keys; *key; key++) send_key(&root, (SDL_Keycode)*key, 0, false);
		for (int k = 0; k < 2; k++) {
			const int *t = k ? cases[i].settled : cases[i].typed;
			const SDL_DateTime expected = make_date(t[0], t[1], t[2], t[3], t[4], 40);
			assert(date_compare(&picker->value, &expected) == 0);
			view_update(&root, now += SDL_NS_PER_SECOND, &next);
			view_update(&root, now += SDL_NS_PER_SECOND, &next);
		}
	}
	// 上下键和步进器会进位，左右键到头后从另一头开始，Tab 到最后一段之后离开。
	date_picker_set_value(picker, make_date(2026, 12, 31, 10, 0, 0));
	select_element(picker, DATE_DAY);
	date_changes = 0;
	send_key(&root, SDLK_UP, 0, false);
	assert(picker_shows(picker, "1/1/2027, 10:00:00 AM") && date_changes == 1);
	view_layout(&root);
	const View *stepper = &picker->stepper.base;
	click_toggle(&root, stepper->x + 10, stepper->y + 18);
	assert(picker_shows(picker, "12/31/2026, 10:00:00 AM") && date_changes == 2);
	select_element(picker, DATE_MONTH);
	send_key(&root, SDLK_LEFT, 0, false);
	assert(picker->segments[picker->selected].element == DATE_PERIOD);
	assert(!picker->base.responder->press_began(&picker->base, &(KeyPress){.key = SDLK_TAB}));
	send_key(&root, SDLK_RIGHT, 0, false);
	send_key(&root, SDLK_TAB, 0, false);
	assert(picker->segments[picker->selected].element == DATE_DAY);
	const View *year = &picker->segments[4].base;
	click_toggle(&root, year->x + 5, year->y + 5);
	assert(picker->segments[picker->selected].element == DATE_YEAR);
	date_picker_set_limits(picker, make_date(2026, 6, 1, 0, 0, 0), make_date(2027, 1, 15, 0, 0, 0));
	send_key(&root, SDLK_UP, 0, false);
	assert(picker->value.year == 2027 && picker->value.month == 1 && picker->value.day == 15);
	view_destroy(&root);
	printf("PASS: %s\n", __func__);
}

static int calendar_changes;

static void SDLCALL note_calendar(CalendarView *calendar) {
	(void)calendar;
	calendar_changes++;
}

static SDL_FPoint get_day_center(const CalendarView *calendar, int row, int column) {
	const View *view = &calendar->days[row * 7 + column].base;
	return (SDL_FPoint){view->x + view->width / 2, view->y + view->height / 2};
}

static bool calendar_is(const CalendarView *calendar, int year, int month, int day, int count) {
	const SDL_DateTime *value = &calendar->value;
	return value->year == year && value->month == month && value->day == day && calendar->day_count == count;
}

static void test_calendar(void) {
	set_date_format("y/M/d", " ", "HH:mm:ss", "MMM y", 0);
	View root;
	init_box(&root, 200, 200);
	CalendarView *calendar = calendar_view_create();
	calendar->on_change = note_calendar;
	view_add_subview(&root, &calendar->base);
	view_release(&calendar->base);
	calendar_view_set_value(calendar, make_date(2026, 12, 17, 0, 0, 0));
	view_layout(&root);
	// 2026 年 12 月 1 日为星期二，前面为 11 月 29 日和 30 日。
	assert(calendar->base.width == 138.5f && calendar->base.height == 148 && SDL_strcmp(label_get_text(&calendar->title), "Dec 2026") == 0);
	assert(SDL_strcmp(label_get_text(&calendar->days[0].label), "29") == 0 && SDL_strcmp(label_get_text(&calendar->days[41].label), "9") == 0);
	assert(calendar->days[18].base.x == 4.5f + 18.5f * 4 && calendar->days[18].base.y == 38 + 18 * 2);
	calendar_changes = 0;
	SDL_FPoint at = get_day_center(calendar, 1, 3);
	click_toggle(&root, at.x, at.y);
	assert(calendar_is(calendar, 2026, 12, 9, 1) && calendar_changes == 1 && calendar->base.is_first_responder);
	const struct { SDL_Keycode key; int month, day; } keys[] = {{SDLK_UP, 12, 2}, {SDLK_LEFT, 12, 1}, {SDLK_LEFT, 11, 30}, {SDLK_DOWN, 12, 7}, {SDLK_RIGHT, 12, 8}};
	for (size_t i = 0; i < SDL_arraysize(keys); i++) {
		send_key(&root, keys[i].key, 0, false);
		assert(calendar_is(calendar, 2026, keys[i].month, keys[i].day, 1) && calendar->shown_month == keys[i].month);
	}
	// 换月份不改变选中的日期，圆点回到它所在的月份。
	view_layout(&root);
	click_toggle(&root, 129, 10);
	assert(calendar->shown_year == 2027 && calendar->shown_month == 1 && calendar_is(calendar, 2026, 12, 8, 1));
	click_toggle(&root, 115, 10);
	assert(calendar->shown_year == 2026 && calendar->shown_month == 12);
	// 点上一个月的日期，松开后换过去。
	view_layout(&root);
	at = get_day_center(calendar, 0, 1);
	send_mouse(&root, SDL_EVENT_MOUSE_BUTTON_DOWN, at.x, at.y);
	assert(calendar_is(calendar, 2026, 11, 30, 1) && calendar->shown_month == 12);
	send_mouse(&root, SDL_EVENT_MOUSE_BUTTON_UP, at.x, at.y);
	assert(calendar->shown_month == 11);

	// 选择一段，向前和向后都可以。
	calendar->allows_range = true;
	calendar_view_set_value(calendar, make_date(2026, 12, 17, 0, 0, 0));
	view_layout(&root);
	at = get_day_center(calendar, 2, 4);
	send_mouse(&root, SDL_EVENT_MOUSE_BUTTON_DOWN, at.x, at.y);
	at = get_day_center(calendar, 3, 2);
	drag_mouse(&root, at.x, at.y);
	assert(calendar_is(calendar, 2026, 12, 17, 6));
	at = get_day_center(calendar, 2, 1);
	drag_mouse(&root, at.x, at.y);
	send_mouse(&root, SDL_EVENT_MOUSE_BUTTON_UP, at.x, at.y);
	assert(calendar_is(calendar, 2026, 12, 14, 4));
	calendar_view_set_limits(calendar, make_date(2026, 12, 15, 0, 0, 0), make_date(2026, 12, 16, 0, 0, 0));
	assert(calendar_is(calendar, 2026, 12, 15, 2));
	view_destroy(&root);
	set_date_format("y/M/d", " ", "HH:mm:ss", "y年M月", 1); // 从星期一开始
	calendar = calendar_view_create();
	calendar_view_show_month(calendar, 2026, 12);
	assert(SDL_strcmp(label_get_text(&calendar->title), "2026年12月") == 0 && SDL_strcmp(label_get_text(&calendar->days[0].label), "30") == 0);
	view_release(&calendar->base);
	printf("PASS: %s\n", __func__);
}

// 点日期时弹出月历，键盘仍然由输入框接收。
static void test_date_calendar(void) {
	set_date_format("y/M/d", " ", "HH:mm:ss", "MMM y", 0);
	View root;
	init_box(&root, 300, 260);
	DatePicker *picker = date_picker_create(DATE_PICKER_YEAR_MONTH_DAY | DATE_PICKER_HOUR_MINUTE);
	picker->presents_calendar = true;
	picker->on_change = note_date;
	view_add_subview(&root, &picker->base);
	view_release(&picker->base);
	date_picker_set_value(picker, make_date(2026, 12, 17, 8, 30, 0));
	view_layout(&root);
	const View *day = &picker->segments[4].base, *hour = &picker->segments[6].base;
	click_toggle(&root, hour->x + 3, hour->y + 5);
	assert(!popover_is_shown(picker->popover));
	click_toggle(&root, day->x + 3, day->y + 5);
	view_layout(&root);
	assert(popover_is_shown(picker->popover) && picker->base.is_first_responder && picker->calendar->base.y > picker->field.y + picker->field.height);
	date_changes = 0;
	const SDL_FPoint at = get_day_center(picker->calendar, 1, 0);
	click_toggle(&root, at.x, at.y);
	assert(picker_shows(picker, "2026/12/6 08:30") && date_changes == 1 && picker->base.is_first_responder);
	send_key(&root, SDLK_UP, 0, false);
	assert(picker->value.day == 7 && picker->calendar->value.day == 7);
	send_key(&root, SDLK_ESCAPE, 0, false);
	assert(!popover_is_shown(picker->popover));
	click_toggle(&root, day->x + 3, day->y + 5);
	assert(popover_is_shown(picker->popover));
	view_destroy(&root); // 打开时销毁
	printf("PASS: %s\n", __func__);
}
