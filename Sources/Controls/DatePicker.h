#pragma once
#include "Control.h"
#include "Label.h"
#include "Stepper.h"
#include "View/View.h"

typedef struct DatePicker DatePicker;

// 选择哪些部分，与 NSDatePicker.ElementFlags 相同，日期和时间可以组合。
typedef Uint32 DatePickerElements;
enum {
	DATE_PICKER_HOUR_MINUTE = 1 << 0,
	DATE_PICKER_HOUR_MINUTE_SECOND = 1 << 1,
	DATE_PICKER_YEAR_MONTH = 1 << 2,
	DATE_PICKER_YEAR_MONTH_DAY = 1 << 3
};

enum { DATE_PICKER_MAX_SEGMENTS = 20 };

// 日期选择，用法与 NSDatePicker 的 textFieldAndStepper 和 textField 样式相同，三个平台都一样。月历见 CalendarView。
//
//	static void SDLCALL change_start(DatePicker *picker) { start = picker->value; }
//
//	DatePicker *picker = date_picker_create(DATE_PICKER_YEAR_MONTH_DAY | DATE_PICKER_HOUR_MINUTE);
//	date_picker_set_value(picker, start);
//	picker->on_change = change_start;
//
// 年、月、日等各为一段，点击选中一段后，直接输入数字，或者用上下方向键和步进器改变，会进位。左右方向键和 Tab 换到另一段。
// 输入的数字确定之后立即改变，还可能有下一位时等 0.5 秒。顺序、分隔符和 12 或 24 小时制由系统设置决定。
struct DatePicker {
	View base;
	SDL_DateTime value; // 只读，用 date_picker_set_value 修改，默认为现在。使用本地时间，不处理 utc_offset
	DatePickerElements elements;       // 用 date_picker_set_elements 修改
	SDL_DateTime min_value, max_value; // 能选择的范围，year 为 0 时不限制，用 date_picker_set_limits 修改
	bool enabled;                      // 用 date_picker_set_enabled 修改，默认开启
	bool shows_stepper;                // 用 date_picker_set_shows_stepper 修改，默认开启。关闭后与 textField 样式相同
	bool presents_calendar;            // 点年、月、日时在下面弹出月历，与 presentsCalendarOverlay 相同，默认关闭
	ControlSize control_size;          // 用 date_picker_set_control_size 修改
	void (SDLCALL *on_change)(DatePicker *picker); // 用户每次改变之后调用。里面可以增删视图，也可以释放自己

	// 以下由 DatePicker 管理。
	View field;
	Stepper stepper;
	struct { View base; Label label; int element, digits; } segments[DATE_PICKER_MAX_SEGMENTS]; // element 为 DateElement，分隔符为 -1
	int segment_count, selected; // 选中的一段，没有时为 -1
	bool uses_12_hours;
	int typed, typed_count; // 正在输入、还没有确定的数字
	Uint64 commit_time;     // 到这时确定，0 表示刚刚输入
	double stepped;         // 步进器上一次的数值
	struct Popover *popover;
	struct CalendarView *calendar; // 由 popover 持有
};

DatePicker *date_picker_create(DatePickerElements elements);
static inline View *date_picker_as_view(DatePicker *picker) { return picker ? &picker->base : NULL; }
void date_picker_init(DatePicker *picker, DatePickerElements elements);
void date_picker_deinit(DatePicker *picker);

// 以下都不调用 on_change。超出范围时为最近的一端。
void date_picker_set_value(DatePicker *picker, SDL_DateTime value);
void date_picker_set_elements(DatePicker *picker, DatePickerElements elements);
void date_picker_set_limits(DatePicker *picker, SDL_DateTime min_value, SDL_DateTime max_value);
void date_picker_set_enabled(DatePicker *picker, bool enabled);
void date_picker_set_shows_stepper(DatePicker *picker, bool shows_stepper);
void date_picker_set_control_size(DatePicker *picker, ControlSize size);
