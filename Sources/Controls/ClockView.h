#pragma once
#include "Label.h"
#include "View/View.h"

typedef struct ClockView ClockView;

// 时钟，与 NSDatePicker 的 datePickerStyle 为 clockAndCalendar、只选择时间时相同，三个平台都一样。与 CalendarView 并排放在一起，
// 中间相隔 16，就是同时选择日期和时间的样子。
//
//	static void SDLCALL pick(ClockView *clock) { alarm = clock->value; }
//
//	ClockView *clock = clock_view_create();
//	clock->on_change = pick;
//
// 拖动时针、分针和秒针改变时间，转过 12 点时会进位，包括日期。点“上午”或“下午”切换。大小固定为 122 × 123，深浅外观相同。
struct ClockView {
	View base;
	SDL_DateTime value;  // 只读，用 clock_view_set_value 修改，默认为现在。使用本地时间，不处理 utc_offset
	bool shows_seconds;  // 是否有秒针，用 clock_view_set_shows_seconds 修改，默认开启
	SDL_DateTime min_value, max_value; // 能选择的范围，year 为 0 时不限制，用 clock_view_set_limits 修改
	bool enabled;        // 用 clock_view_set_enabled 修改，默认开启
	void (SDLCALL *on_change)(ClockView *clock); // 用户每次改变之后调用。里面可以增删视图，也可以释放自己

	// 以下由 ClockView 管理。
	View face, plate; // 边框和里面的表盘
	Label numbers[12], period; // 从 1 点开始，以及上午或下午
	View hands[3], pins[2];    // 时针、分针和秒针，以及中间黑色和红色的圆点
	int dragged;               // 正在拖动哪一根，没有时为 -1
};

ClockView *clock_view_create(void);
static inline View *clock_view_as_view(ClockView *clock) { return clock ? &clock->base : NULL; }
void clock_view_init(ClockView *clock);

// 以下都不调用 on_change。超出范围时为最近的一端。
void clock_view_set_value(ClockView *clock, SDL_DateTime value);
void clock_view_set_limits(ClockView *clock, SDL_DateTime min_value, SDL_DateTime max_value);
void clock_view_set_shows_seconds(ClockView *clock, bool shows_seconds);
void clock_view_set_enabled(ClockView *clock, bool enabled);
