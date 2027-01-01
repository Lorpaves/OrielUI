#pragma once
#include "Label.h"
#include "View/View.h"

typedef struct CalendarView CalendarView;

// 月历，与 NSDatePicker 的 datePickerStyle 为 clockAndCalendar、只选择年月日时相同，三个平台都一样。
//
//	static void SDLCALL pick(CalendarView *calendar) { due = calendar->value; }
//
//	CalendarView *calendar = calendar_view_create();
//	calendar->on_change = pick;
//
// 点一天选中，按住可以滑到其他天。标题右边依次为上一个月、回到选中的月份、下一个月。为第一响应者时，用方向键移动。
// 月份和星期的名称、一周从哪一天开始，由系统设置决定。大小固定为 138.5 × 148。
struct CalendarView {
	View base;
	SDL_DateTime value;   // 只读，选中的日期，用 calendar_view_set_value 修改。只有年、月、日会改变，默认为今天
	int day_count;        // 只读，从 value 开始选中了几天，allows_range 关闭时总是 1
	bool allows_range;    // 可以拖动选择一段日期，按住 Shift 点击时延长，默认关闭，与 datePickerMode 为 range 相同
	SDL_DateTime min_value, max_value; // 能选择的范围，year 为 0 时不限制，用 calendar_view_set_limits 修改
	bool enabled;         // 用 calendar_view_set_enabled 修改，默认开启
	bool bordered;        // 是否有背景和边框，默认开启，用 calendar_view_set_bordered 修改
	int shown_year, shown_month; // 只读，正在显示的月份，用 calendar_view_show_month 修改
	void (SDLCALL *on_change)(CalendarView *calendar); // 用户每次改变之后调用。里面可以增删视图，也可以释放自己

	// 以下由 CalendarView 管理。
	Label title;
	struct { View base; Label label; } headers[7]; // 星期的名称
	struct { View base; Label label; } days[42];
	bool emphasized;   // 不是第一响应者时也使用强调色，如 DatePicker 弹出的月历
	bool selecting;    // 正在按住选择
	int pressed_part;  // 正在按住的箭头，没有时为 -1
	Sint64 anchor;     // 开始选择的日期
	Sint64 today;
	struct PathCache *arrow_caches[3];
};

CalendarView *calendar_view_create(void);
static inline View *calendar_view_as_view(CalendarView *calendar) { return calendar ? &calendar->base : NULL; }
void calendar_view_init(CalendarView *calendar);
void calendar_view_deinit(CalendarView *calendar);

// 以下都不调用 on_change。超出范围时为最近的一天，并显示它所在的月份。
void calendar_view_set_value(CalendarView *calendar, SDL_DateTime value);
void calendar_view_set_range(CalendarView *calendar, SDL_DateTime start, int day_count); // 需要先打开 allows_range
void calendar_view_set_limits(CalendarView *calendar, SDL_DateTime min_value, SDL_DateTime max_value);
void calendar_view_show_month(CalendarView *calendar, int year, int month); // month 为 1–12，不改变选中的日期
void calendar_view_set_enabled(CalendarView *calendar, bool enabled);
void calendar_view_set_bordered(CalendarView *calendar, bool bordered);
