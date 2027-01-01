#include "CalendarView.h"
#include "ControlDraw.h"
#include "Foundation/utils.h"
#include "Foundation/DateMath.h"
#include "Platform/SystemDate.h"
#include <stdlib.h>

// 以下从 macOS 27 的 NSDatePickerCell 的 _clockAndCalendarGetClockFrame:… 和月历的文字的制表位中读取。
#define WIDTH 138.5f
#define HEIGHT 148.0f
#define MARGIN 3.0f
#define TITLE_CENTER 10.0f
#define HEADER_CENTER 29.0f
#define LINE_Y 37.0f
#define FIRST_ROW 38.0f
#define ROW_HEIGHT 18.0f
#define COLUMN_LEFT 4.5f
#define COLUMN_WIDTH 18.5f
#define TEXT_RIGHT 2.5f // 文字到右边的距离
#define TITLE_SIZE 13.0f
#define DAY_SIZE 10.0f
#define SELECTION_INSET 1.0f
#define SELECTION_RADIUS 4.0f
#define DISABLED_OPACITY 0.5f

enum { PART_PREVIOUS, PART_HOME, PART_NEXT, PART_COUNT };
enum { DAY_COUNT = 42 };

static const SDL_FRect parts[PART_COUNT] = {{97.5f, 7, 6, 7}, {111.5f, 7, 7, 7}, {126.5f, 7, 6, 7}};

typedef struct DayCell {
	View base;
	Label label;
} DayCell;

static CalendarView *get_calendar(const View *day) {
	return TO_VIEW(day->parent, CalendarView);
}

// MARK: ---月份---
static SDL_DateTime get_first_day(const CalendarView *calendar) {
	return (SDL_DateTime){.year = calendar->shown_year, .month = calendar->shown_month, .day = 1};
}

// 左上角的一天。1 号总是在第一行。
static Sint64 get_first_cell(const CalendarView *calendar) {
	const SDL_DateTime first = get_first_day(calendar);
	const int offset = (SDL_GetDayOfWeek(first.year, first.month, 1) - system_date_get_format()->first_weekday + 7) % 7;
	return date_to_days(&first) - offset;
}

static bool is_allowed(const CalendarView *calendar, Sint64 days) {
	SDL_DateTime date = {0};
	date_set_days(&date, days);
	return (!calendar->min_value.year || date_compare_days(&date, &calendar->min_value) >= 0) &&
		(!calendar->max_value.year || date_compare_days(&date, &calendar->max_value) <= 0) && date.year >= 1 && date.year <= 9999;
}

// 把标题的格式换成文字，如 y年M月 或 MMM y。
static void format_title(const CalendarView *calendar, char *buffer, size_t size) {
	const SystemDateFormat *format = system_date_get_format();
	size_t length = 0;
	bool quoted = false;
	buffer[0] = '\0';
	for (const char *p = format->title; *p && length < size;) {
		int count = 1;
		while (p[count] == *p) count++;
		if (*p == '\'') {
			quoted ^= count % 2;
		} else if (!quoted && *p == 'y') {
			SDL_snprintf(buffer + length, size - length, "%d", calendar->shown_year);
		} else if (!quoted && (*p == 'M' || *p == 'L')) {
			if (count >= 3) SDL_strlcpy(buffer + length, format->months[calendar->shown_month - 1], size - length);
			else SDL_snprintf(buffer + length, size - length, "%d", calendar->shown_month);
		} else {
			SDL_strlcpy(buffer + length, p, SDL_min(size - length, (size_t)count + 1));
		}
		length += SDL_strlen(buffer + length);
		p += count;
	}
}

// 换成现在的月份的内容。
static void update_days(CalendarView *calendar) {
	char text[64];
	SDL_DateTime today;
	date_get_now(&today);
	format_title(calendar, text, sizeof text);
	label_set_text(&calendar->title, text);
	const Sint64 first = get_first_cell(calendar);
	calendar->today = date_to_days(&today);
	for (int i = 0; i < DAY_COUNT; i++) {
		Label *label = &calendar->days[i].label;
		SDL_DateTime date = {0};
		date_set_days(&date, first + i);
		SDL_snprintf(text, sizeof text, "%d", date.day);
		label_set_text(label, text);
	}
	view_set_needs_layout(&calendar->base);
}

void calendar_view_show_month(CalendarView *calendar, int year, int month) {
	SDL_DateTime date = {.year = SDL_clamp(year, 1, 9999), .month = SDL_clamp(month, 1, 12), .day = 1};
	calendar->shown_year = date.year;
	calendar->shown_month = date.month;
	update_days(calendar);
}

static void show_value(CalendarView *calendar) {
	calendar_view_show_month(calendar, calendar->value.year, calendar->value.month);
}

// MARK: ---布局---
static Size SDLCALL fitting_size(View *view, float width, float height) {
	(void)view, (void)width, (void)height;
	return (Size){WIDTH, HEIGHT};
}

static void place_column(View *view, const View *calendar, int column, float y) {
	view_layout_in(view, (SDL_FRect){calendar->x + COLUMN_LEFT + (float)column * COLUMN_WIDTH, calendar->y + y, COLUMN_WIDTH, ROW_HEIGHT});
}

static bool SDLCALL layout_subviews(View *view, LayoutStep step) {
	CalendarView *calendar = TO_VIEW(view, CalendarView);
	if (step != LAYOUT_POSITION) return true;
	View *title = &calendar->title.base;
	title->x = view->x + MARGIN;
	title->y = view->y + TITLE_CENTER - title->height / 2;
	for (int i = 0; i < 7; i++) place_column(&calendar->headers[i].base, view, i, HEADER_CENTER - ROW_HEIGHT / 2);
	for (int i = 0; i < DAY_COUNT; i++) place_column(&calendar->days[i].base, view, i % 7, FIRST_ROW + (float)(i / 7) * ROW_HEIGHT);
	return true;
}

// MARK: ---绘制---
static bool SDLCALL draw_day(const View *view, ViewDrawContext *ctx) {
	const CalendarView *calendar = get_calendar(view);
	const int index = (int)((const char *)view - (const char *)&calendar->days[0].base) / (int)sizeof calendar->days[0], column = index % 7;
	const Sint64 day = get_first_cell(calendar) + index, start = date_to_days(&calendar->value), end = start + calendar->day_count;
	SDL_DateTime date = {0};
	date_set_days(&date, day);
	// 文字的颜色在这里决定，选中时变成白色才看得清。
	const bool outside = date.month != calendar->shown_month || !is_allowed(calendar, day);
	if (outside || day == calendar->today) ctx->label_color = color_resolve(outside ? COLOR_TERTIARY_LABEL : COLOR_ACCENT, ctx->dark);
	if (day < start || day >= end) return true;
	const bool active = calendar->enabled && view_window_is_active(ctx) && (calendar->emphasized || calendar->base.is_first_responder);
	const float left = day == start || !column ? SELECTION_RADIUS : 0, right = day + 1 == end || column == 6 ? SELECTION_RADIUS : 0;
	const View shape = {
		.x = view->x, .y = view->y + SELECTION_INSET, .width = view->width, .height = view->height - SELECTION_INSET * 2, .opacity = 1,
		.corner_radius = {left, right, left, right}, .background = background_color(active ? COLOR_SELECTED_CONTENT : COLOR_UNEMPHASIZED_SELECTION)
	};
	if (!view_draw_background(&shape, ctx)) return false;
	if (active) ctx->label_color = (SDL_Color){255, 255, 255, 255};
	return true;
}

static bool SDLCALL draw_content(const View *view, ViewDrawContext *ctx) {
	static ControlSymbol symbols[PART_COUNT] = {
		{.data = "M6 0V7L0 3.5Z", .size = {6, 7}}, {.data = "M3.5 0A3.5 3.5 0 0 1 3.5 7A3.5 3.5 0 0 1 3.5 0Z", .size = {7, 7}}, {.data = "M0 0V7L6 3.5Z", .size = {6, 7}}
	};
	CalendarView *calendar = TO_VIEW(view, CalendarView);
	for (int i = 0; i < PART_COUNT; i++) {
		const SDL_FRect rect = {view->x + parts[i].x, view->y + parts[i].y, parts[i].w, parts[i].h};
		if (!control_draw_symbol(&symbols[i], rect, calendar->pressed_part == i ? COLOR_LABEL : COLOR_SECONDARY_LABEL, &calendar->arrow_caches[i], ctx)) return false;
	}
	return control_draw_shape((SDL_FRect){view->x + MARGIN, view->y + LINE_Y, view->width - MARGIN * 2, 1}, 0, COLOR_SEPARATOR, ctx);
}

static float SDLCALL get_opacity(const View *view) {
	return TO_VIEW(view, CalendarView)->enabled ? 1 : DISABLED_OPACITY;
}

static void SDLCALL get_accessibility(const View *view, AccessibilityElement *element) {
	const CalendarView *calendar = TO_VIEW(view, CalendarView);
	element->role = ACCESSIBILITY_ROLE_CALENDAR;
	element->label = label_get_text(&calendar->title);
	element->value = (double)date_to_days(&calendar->value);
	element->enabled = calendar->enabled;
}

static void SDLCALL deinit_day(View *view) {
	label_deinit(&TO_VIEW(view, DayCell)->label);
}

static void SDLCALL deinit_view(View *view) {
	calendar_view_deinit(TO_VIEW(view, CalendarView));
}

static void SDLCALL get_day_accessibility(const View *view, AccessibilityElement *element) {
	const CalendarView *calendar = get_calendar(view);
	const int index = (int)((const char *)view - (const char *)&calendar->days[0].base) / (int)sizeof calendar->days[0];
	const Sint64 day = get_first_cell(calendar) + index, start = date_to_days(&calendar->value);
	SDL_DateTime date = {0};
	date_set_days(&date, day);
	static char label[32];
	SDL_snprintf(label, sizeof label, prefers_chinese() ? "%d月%d日" : "%d/%d", date.month, date.day);
	element->role = ACCESSIBILITY_ROLE_BUTTON;
	element->label = label;
	element->selected = day >= start && day < start + calendar->day_count;
	element->enabled = calendar->enabled;
}

static const ViewClass day_class = {.draw_content = draw_day, .get_drawn_bounds = view_draws_nearby, .get_accessibility = get_day_accessibility, .deinit = deinit_day};
static const ViewClass header_class = {.deinit = deinit_day};
static const ViewClass calendar_class = {
	.fitting_size = fitting_size, .layout_subviews = layout_subviews, .draw_content = draw_content, .get_opacity = get_opacity,
	.get_drawn_bounds = view_draws_nearby, .get_accessibility = get_accessibility, .deinit = deinit_view
};

// MARK: ---选择---
static bool set_days(CalendarView *calendar, Sint64 start, int count) {
	if (start == date_to_days(&calendar->value) && count == calendar->day_count) return false;
	date_set_days(&calendar->value, start);
	calendar->day_count = count;
	view_set_needs_display(&calendar->base);
	return true;
}

static Sint64 constrain_days(const CalendarView *calendar, Sint64 days) {
	if (calendar->max_value.year) days = SDL_min(days, date_to_days(&calendar->max_value));
	if (calendar->min_value.year) days = SDL_max(days, date_to_days(&calendar->min_value));
	return days;
}

// 之后不能再使用 calendar，on_change 中可能已经释放。
static void choose(CalendarView *calendar, Sint64 start, int count) {
	if (set_days(calendar, start, count) && calendar->on_change) calendar->on_change(calendar);
}

static void select_to(CalendarView *calendar, Sint64 day) {
	day = constrain_days(calendar, day);
	if (!calendar->allows_range) choose(calendar, day, 1);
	else choose(calendar, SDL_min(day, calendar->anchor), (int)(SDL_max(day, calendar->anchor) - SDL_min(day, calendar->anchor)) + 1);
}

// location 处的日期，在外面时返回 false。
static bool find_day(const CalendarView *calendar, SDL_FPoint location, bool nearest, Sint64 *day) {
	const View *view = &calendar->base;
	int column = (int)SDL_floorf((location.x - view->x - COLUMN_LEFT) / COLUMN_WIDTH), row = (int)SDL_floorf((location.y - view->y - FIRST_ROW) / ROW_HEIGHT);
	const bool inside = column >= 0 && column < 7 && row >= 0 && row < 6;
	if (!inside && !nearest) return false;
	column = SDL_clamp(column, 0, 6);
	row = SDL_clamp(row, 0, 5);
	*day = get_first_cell(calendar) + row * 7 + column;
	return true;
}

static int find_part(const CalendarView *calendar, SDL_FPoint location) {
	const View *view = &calendar->base;
	for (int i = 0; i < PART_COUNT; i++) {
		const SDL_FRect area = {view->x + parts[i].x - 4, view->y + 1, parts[i].w + 8, 18};
		if (SDL_PointInRectFloat(&location, &area)) return i;
	}
	return -1;
}

static void perform_part(CalendarView *calendar, int part) {
	if (part == PART_HOME) {
		show_value(calendar);
		return;
	}
	SDL_DateTime date = get_first_day(calendar);
	date_add(&date, DATE_MONTH, part == PART_NEXT ? 1 : -1);
	calendar_view_show_month(calendar, date.year, date.month);
}

// MARK: ---响应---
static bool SDLCALL touch_began(View *view, Touch *touch) {
	CalendarView *calendar = TO_VIEW(view, CalendarView);
	const SDL_FPoint location = touch_get_location(touch, view);
	Sint64 day;
	if (!calendar->enabled) return true; // 仍然挡住后面的视图
	if (view->focus_rule != FOCUS_NONE) view_become_first_responder(view);
	calendar->pressed_part = find_part(calendar, location);
	view_set_needs_display(view);
	if (calendar->pressed_part >= 0 || !find_day(calendar, location, false, &day)) return true;
	calendar->selecting = true;
	const bool extends = calendar->allows_range && touch->modifiers & SDL_KMOD_SHIFT;
	if (!extends) calendar->anchor = constrain_days(calendar, day);
	select_to(calendar, day);
	return true;
}

static void SDLCALL touch_moved(View *view, Touch *touch) {
	CalendarView *calendar = TO_VIEW(view, CalendarView);
	Sint64 day;
	if (calendar->selecting && find_day(calendar, touch_get_location(touch, view), true, &day)) select_to(calendar, day);
}

static void SDLCALL touch_cancelled(View *view, Touch *touch) {
	(void)touch;
	CalendarView *calendar = TO_VIEW(view, CalendarView);
	calendar->selecting = false;
	calendar->pressed_part = -1;
	view_set_needs_display(view);
}

static void SDLCALL touch_ended(View *view, Touch *touch) {
	CalendarView *calendar = TO_VIEW(view, CalendarView);
	const int part = calendar->pressed_part;
	const bool selecting = calendar->selecting;
	touch_cancelled(view, touch);
	if (part >= 0 && part == find_part(calendar, touch_get_location(touch, view))) perform_part(calendar, part);
	// 选中了上一个月或下一个月的日期，松开后再换过去，途中不会跳动。
	if (selecting && (calendar->value.month != calendar->shown_month || calendar->value.year != calendar->shown_year)) show_value(calendar);
}

static bool SDLCALL can_cancel_tracking(View *view, const Touch *touch, bool vertical) {
	(void)touch, (void)vertical;
	return !TO_VIEW(view, CalendarView)->selecting;
}

static bool SDLCALL press_began(View *view, const KeyPress *press) {
	CalendarView *calendar = TO_VIEW(view, CalendarView);
	int step = 0;
	if (!view->is_first_responder || !calendar->enabled || press->modifiers & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI)) return false;
	switch (press->key) {
		case SDLK_UP: step = -7; break;
		case SDLK_DOWN: step = 7; break;
		case SDLK_LEFT: step = -1; break;
		case SDLK_RIGHT: step = 1; break;
		default: return false;
	}
	const Sint64 start = date_to_days(&calendar->value);
	if (calendar->allows_range && press->modifiers & SDL_KMOD_SHIFT) { // 延长或缩短远离 anchor 的一头
		const Sint64 end = start + calendar->day_count - 1, lead = calendar->anchor == start ? end : start;
		select_to(calendar, lead + step);
		return true;
	}
	calendar->anchor = constrain_days(calendar, start + step);
	SDL_DateTime date = {0};
	date_set_days(&date, calendar->anchor);
	calendar_view_show_month(calendar, date.year, date.month);
	choose(calendar, calendar->anchor, 1);
	return true;
}

static bool SDLCALL can_become_first_responder(const View *view) {
	return TO_VIEW(view, CalendarView)->enabled;
}

static void SDLCALL first_responder_changed(View *view) {
	view_set_needs_display(view);
}

// 窗口没有激活时，第一次点击只激活窗口，与 NSDatePicker 相同。
static const ViewResponder responder = {
	.touch_began = touch_began, .touch_moved = touch_moved, .touch_ended = touch_ended, .touch_cancelled = touch_cancelled, .can_cancel_tracking = can_cancel_tracking,
	.press_began = press_began, .can_become_first_responder = can_become_first_responder,
	.first_responder_changed = first_responder_changed
};

// MARK: ---属性---
void calendar_view_set_range(CalendarView *calendar, SDL_DateTime start, int day_count) {
	const Sint64 first = constrain_days(calendar, date_to_days(&start)), last = constrain_days(calendar, date_to_days(&start) + SDL_max(day_count, 1) - 1);
	calendar->value = start;
	date_set_days(&calendar->value, first);
	calendar->day_count = calendar->allows_range ? (int)(last - first) + 1 : 1;
	calendar->anchor = first;
	show_value(calendar);
}

void calendar_view_set_value(CalendarView *calendar, SDL_DateTime value) {
	calendar_view_set_range(calendar, value, 1);
}

void calendar_view_set_limits(CalendarView *calendar, SDL_DateTime min_value, SDL_DateTime max_value) {
	calendar->min_value = min_value;
	calendar->max_value = max_value;
	calendar_view_set_range(calendar, calendar->value, calendar->day_count);
}

void calendar_view_set_enabled(CalendarView *calendar, bool enabled) {
	calendar->enabled = enabled;
	if (!enabled) calendar->selecting = false, calendar->pressed_part = -1;
	view_set_needs_display(&calendar->base);
}

void calendar_view_set_bordered(CalendarView *calendar, bool bordered) {
	calendar->bordered = bordered;
	calendar->base.background = background_color(bordered ? color_create_dynamic((SDL_Color){255, 255, 255, 255}, (SDL_Color){255, 255, 255, 15}) : (SDL_Color){0});
	calendar->base.border = (Border){.width = bordered ? 0.5f : 0, .color = COLOR_SEPARATOR};
	view_set_needs_display(&calendar->base);
}

// MARK: ---LifeCycle---
void calendar_view_deinit(CalendarView *calendar) {
	if (!calendar) return;
	label_deinit(&calendar->title);
	for (int i = 0; i < PART_COUNT; i++) control_clear_symbol(&calendar->arrow_caches[i]);
}

static void init_cell(CalendarView *calendar, View *cell, Label *label, const char *text, const ViewClass *view_class) {
	view_init(cell);
	cell->view_class = view_class;
	cell->axis = AXIS_HORIZONTAL;
	cell->alignment_x = 1;
	cell->alignment_y = 0.5f;
	cell->padding.right = TEXT_RIGHT;
	cell->user_interaction_enabled = false;
	label_init(label, text);
	label_set_font(label, DAY_SIZE, view_class == &header_class ? FONT_WEIGHT_BOLD : FONT_WEIGHT_REGULAR);
	label->text_color = view_class == &header_class ? COLOR_SECONDARY_LABEL : COLOR_LABEL;
	label->max_lines = 1;
	view_add_subview(cell, &label->base);
	view_add_subview(&calendar->base, cell);
}

void calendar_view_init(CalendarView *calendar) {
	const SystemDateFormat *format = system_date_get_format();
	*calendar = (CalendarView){.enabled = true, .day_count = 1, .pressed_part = -1};
	View *base = &calendar->base;
	view_init(base);
	base->view_class = &calendar_class;
	base->responder = &responder;
	base->focus_rule = FOCUS_ALWAYS;
	base->shows_focus_ring = false; // 选中的日期变成强调色
	label_init(&calendar->title, NULL);
	label_set_font(&calendar->title, TITLE_SIZE, FONT_WEIGHT_BOLD);
	calendar->title.text_color = COLOR_LABEL;
	calendar->title.max_lines = 1;
	view_add_subview(base, &calendar->title.base);
	for (int i = 0; i < 7; i++) init_cell(calendar, &calendar->headers[i].base, &calendar->headers[i].label, format->weekdays[(format->first_weekday + i) % 7], &header_class);
	for (int i = 0; i < DAY_COUNT; i++) init_cell(calendar, &calendar->days[i].base, &calendar->days[i].label, NULL, &day_class);
	calendar_view_set_bordered(calendar, true);
	SDL_DateTime now;
	date_get_now(&now);
	calendar_view_set_value(calendar, now);
}

CalendarView *calendar_view_create(void) {
	CalendarView *calendar = calloc(1, sizeof *calendar);
	if (!calendar) return NULL;
	calendar_view_init(calendar);
	view_manage_allocation(&calendar->base);
	return calendar;
}
