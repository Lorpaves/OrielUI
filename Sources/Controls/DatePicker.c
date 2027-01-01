#include "DatePicker.h"
#include "CalendarView.h"
#include "ControlDraw.h"
#include "Foundation/DateMath.h"
#include "Platform/SystemDate.h"
#include "Popover.h"
#include <stdlib.h>

// 以下从 macOS 27 的 NSDatePickerCell 的 _subfields 和 _getTextAreaFrame:… 中读取，高度和圆角与输入框相同。
#define FIELD_PADDING 2.5f
#define STEPPER_GAP 4.0f
#define SELECTION_OUTSET 1.0f
#define SELECTION_RADIUS 4.0f
#define TYPING_DELAY SDL_MS_TO_NS(500) // 由输入一位数字之后多久改变得到
#define DISABLED_OPACITY 0.5f
#define CALENDAR_PADDING 8.0f

typedef struct DateSegment {
	View base;
	Label label;
	int element, digits;
} DateSegment;

static DateSegment *get_segment(const DatePicker *picker, int index) {
	return (DateSegment *)&picker->segments[index];
}

static DatePicker *get_picker(const View *field) {
	return (DatePicker *)((char *)field - offsetof(DatePicker, field));
}

// MARK: ---格式---
typedef struct Token {
	int element, digits; // element 为 -1 时是文字
	char text[24];
} Token;

typedef struct TokenList {
	Token tokens[DATE_PICKER_MAX_SEGMENTS];
	int count;
	bool uses_12_hours;
} TokenList;

static int find_element(char letter) {
	switch (letter) {
		case 'y': case 'u': return DATE_YEAR;
		case 'M': case 'L': return DATE_MONTH;
		case 'd': return DATE_DAY;
		case 'H': case 'h': case 'K': case 'k': return DATE_HOUR;
		case 'm': return DATE_MINUTE;
		case 's': return DATE_SECOND;
		case 'a': case 'b': case 'B': return DATE_PERIOD;
		default: return -1;
	}
}

static Token *add_token(TokenList *list, int element) {
	if (list->count >= DATE_PICKER_MAX_SEGMENTS) return NULL;
	Token *token = &list->tokens[list->count++];
	*token = (Token){.element = element};
	return token;
}

static void add_text(TokenList *list, const char *text, size_t length) {
	Token *last = list->count && list->tokens[list->count - 1].element < 0 ? &list->tokens[list->count - 1] : add_token(list, -1);
	if (!last) return;
	const size_t used = SDL_strlen(last->text);
	SDL_strlcpy(last->text + used, text, SDL_min(sizeof last->text - used, length + 1));
}

static void add_pattern(TokenList *list, const char *pattern) {
	bool quoted = false;
	for (const char *p = pattern; *p;) {
		int count = 1;
		while (p[count] == *p) count++;
		const int element = quoted ? -1 : find_element(*p);
		if (*p == '\'') {
			if (count > 1) add_text(list, "'", 1);
			quoted ^= count % 2;
		} else if (element >= 0) {
			Token *token = add_token(list, element);
			if (token) token->digits = element == DATE_YEAR ? 1 : SDL_min(count, 2);
			list->uses_12_hours |= *p == 'h' || *p == 'K';
		} else {
			add_text(list, p, (size_t)count);
		}
		p += count;
	}
}

// “年”“月”等跟在数字后面，其他的文字为分隔符。
static bool is_suffix(const char *text) {
	return SDL_StepUTF8(&text, NULL) >= 0x3000;
}

static bool includes(DatePickerElements elements, int element) {
	const bool date = elements & (DATE_PICKER_YEAR_MONTH | DATE_PICKER_YEAR_MONTH_DAY), time = elements & (DATE_PICKER_HOUR_MINUTE | DATE_PICKER_HOUR_MINUTE_SECOND);
	switch (element) {
		case DATE_YEAR: case DATE_MONTH: return date;
		case DATE_DAY: return elements & DATE_PICKER_YEAR_MONTH_DAY;
		case DATE_HOUR: case DATE_MINUTE: case DATE_PERIOD: return time;
		default: return elements & DATE_PICKER_HOUR_MINUTE_SECOND;
	}
}

// 去掉不需要的部分：后缀跟着前面的数字，分隔符只留在两个部分之间。
static void filter_tokens(TokenList *list, DatePickerElements elements) {
	TokenList kept = {.uses_12_hours = list->uses_12_hours};
	const Token *separator = NULL;
	bool previous = false;
	for (int i = 0; i < list->count; i++) {
		const Token *token = &list->tokens[i];
		if (token->element < 0 && is_suffix(token->text)) {
			if (previous) kept.tokens[kept.count++] = *token;
		} else if (token->element < 0) {
			separator = token; // 中间的部分去掉之后，使用后一个，如 9:05:30 AM 变成 9:05 AM
		} else if ((previous = includes(elements, token->element))) {
			if (separator && kept.count) kept.tokens[kept.count++] = *separator;
			separator = NULL;
			kept.tokens[kept.count++] = *token;
		}
	}
	*list = kept;
}

// MARK: ---文字---
static float measure_text(const char *text, float size) {
	Label label;
	label_init(&label, text);
	label_set_font(&label, size, FONT_WEIGHT_REGULAR);
	view_layout(&label.base);
	const float width = label.base.width;
	view_destroy(&label.base);
	return width;
}

static int get_element_value(const DatePicker *picker, int element) {
	const SDL_DateTime *value = &picker->value;
	switch (element) {
		case DATE_YEAR: return value->year;
		case DATE_MONTH: return value->month;
		case DATE_DAY: return value->day;
		case DATE_HOUR: return picker->uses_12_hours ? (value->hour + 11) % 12 + 1 : value->hour;
		case DATE_MINUTE: return value->minute;
		case DATE_SECOND: return value->second;
		default: return value->hour >= 12;
	}
}

static void update_text(DatePicker *picker) {
	const SystemDateFormat *format = system_date_get_format();
	for (int i = 0; i < picker->segment_count; i++) {
		DateSegment *segment = get_segment(picker, i);
		char text[16];
		if (segment->element < 0) continue;
		const int value = get_element_value(picker, segment->element);
		if (segment->element == DATE_PERIOD) SDL_strlcpy(text, value ? format->pm : format->am, sizeof text);
		else if (i == picker->selected && picker->typed_count) SDL_snprintf(text, sizeof text, "%0*d", picker->typed_count, picker->typed);
		else SDL_snprintf(text, sizeof text, "%0*d", segment->digits, value);
		label_set_text(&segment->label, text);
	}
	view_set_needs_display(&picker->base);
}

// 每一段的宽度固定，按最宽的内容，数字改变时后面的不会移动。
static float get_segment_width(const DateSegment *segment, const float digits[10], float size) {
	const SystemDateFormat *format = system_date_get_format();
	float widest = 0, first = 0;
	for (int i = 0; i < 10; i++) widest = SDL_max(widest, digits[i]);
	switch (segment->element) {
		case DATE_YEAR: return widest * 4;
		case DATE_MONTH: return SDL_max(digits[1] + SDL_max(digits[0], SDL_max(digits[1], digits[2])), segment->digits > 1 ? digits[0] + widest : 0);
		case DATE_DAY: return SDL_max(digits[1], SDL_max(digits[2], segment->digits > 1 ? digits[0] : 0)) + widest;
		case DATE_HOUR: return SDL_max(digits[1], SDL_max(digits[2], segment->digits > 1 ? digits[0] : 0)) + widest;
		case DATE_PERIOD: return SDL_max(measure_text(format->am, size), measure_text(format->pm, size));
		default:
			for (int i = 0; i < 6; i++) first = SDL_max(first, digits[i]);
			return first + widest;
	}
}

static void update_style(DatePicker *picker) {
	const ControlBezelMetrics *bezel = control_get_bezel_metrics(picker->control_size);
	const float radius = bezel->corner_radius;
	float digits[10];
	for (int i = 0; i < 10; i++) {
		char text[21];
		SDL_memset(text, '0' + i, 20);
		text[20] = '\0';
		digits[i] = measure_text(text, bezel->font_size) / 20; // 宽度会取整，多量几个更准
	}
	for (int i = 0; i < picker->segment_count; i++) {
		DateSegment *segment = get_segment(picker, i);
		label_set_font(&segment->label, bezel->font_size, FONT_WEIGHT_REGULAR);
		if (segment->element >= 0) segment->base.width = SDL_ceilf(get_segment_width(segment, digits, bezel->font_size) * 2) / 2;
	}
	picker->field.min_height = bezel->height;
	picker->field.corner_radius = (CornerRadii){radius, radius, radius, radius};
	stepper_set_control_size(&picker->stepper, picker->control_size);
	view_set_needs_layout(&picker->base);
}

static bool SDLCALL draw_segment(const View *view, ViewDrawContext *ctx) {
	const DatePicker *picker = get_picker(view->parent);
	const DateSegment *segment = TO_VIEW(view, DateSegment);
	if (picker->selected < 0 || segment != get_segment(picker, picker->selected) || !picker->base.is_first_responder || !picker->enabled || !view_is_drawing_to_screen()) return true;
	const bool active = view_window_is_active(ctx);
	const SDL_FRect rect = {view->x - SELECTION_OUTSET, view->y, view->width + SELECTION_OUTSET * 2, view->height};
	if (!control_draw_shape(rect, SELECTION_RADIUS, active ? COLOR_SELECTED_CONTENT : COLOR_UNEMPHASIZED_SELECTION, ctx)) return false;
	if (active) ctx->label_color = (SDL_Color){255, 255, 255, 255};
	return true;
}

static void SDLCALL deinit_segment(View *view) {
	label_deinit(&TO_VIEW(view, DateSegment)->label);
}

static const ViewClass segment_class = {.draw_content = draw_segment, .get_drawn_bounds = view_draws_nearby, .deinit = deinit_segment};

static void remove_segments(DatePicker *picker) {
	for (int i = 0; i < picker->segment_count; i++) view_destroy(&picker->segments[i].base);
	picker->segment_count = 0;
}

void date_picker_set_elements(DatePicker *picker, DatePickerElements elements) {
	const SystemDateFormat *format = system_date_get_format();
	TokenList list = {0};
	add_pattern(&list, format->date);
	add_text(&list, format->joiner, SDL_strlen(format->joiner));
	add_pattern(&list, format->time);
	filter_tokens(&list, elements);
	remove_segments(picker);
	picker->elements = elements;
	picker->uses_12_hours = list.uses_12_hours;
	picker->selected = -1;
	picker->typed = picker->typed_count = 0;
	picker->segment_count = list.count;
	for (int i = 0; i < list.count; i++) {
		DateSegment *segment = get_segment(picker, i);
		*segment = (DateSegment){.element = list.tokens[i].element, .digits = list.tokens[i].digits};
		View *base = &segment->base;
		view_init(base);
		base->view_class = &segment_class;
		base->axis = AXIS_HORIZONTAL;
		if (segment->element >= 0) base->sizing_rule_horizontal = SIZING_RULE_FIXED, base->alignment_x = 1; // 数字靠右
		label_init(&segment->label, segment->element < 0 ? list.tokens[i].text : NULL);
		segment->label.text_color = COLOR_LABEL;
		segment->label.max_lines = 1;
		view_add_subview(base, &segment->label.base);
		view_add_subview(&picker->field, base);
	}
	update_text(picker);
	update_style(picker);
}

// MARK: ---改变---
static void sync_calendar(DatePicker *picker) {
	if (!picker->calendar) return;
	calendar_view_set_limits(picker->calendar, picker->min_value, picker->max_value);
	calendar_view_set_value(picker->calendar, picker->value);
}

// 之后不能再使用 picker，on_change 中可能已经释放。返回是否有变化。
static bool change_value(DatePicker *picker, SDL_DateTime value) {
	date_constrain(&value, &picker->min_value, &picker->max_value);
	const bool changed = date_compare(&value, &picker->value) != 0;
	picker->value = value;
	update_text(picker);
	if (!changed) return false;
	sync_calendar(picker);
	if (picker->on_change) picker->on_change(picker);
	return true;
}

static int get_selected_element(const DatePicker *picker) {
	return picker->selected >= 0 ? get_segment(picker, picker->selected)->element : -1;
}

static void clear_typed(DatePicker *picker) {
	picker->typed = picker->typed_count = 0;
	picker->commit_time = 0;
}

// 确定正在输入的数字。之后不能再使用 picker，返回 false 时没有变化，仍然可以使用。
static bool commit_typed(DatePicker *picker) {
	if (!picker->typed_count) return false;
	const int typed = picker->typed, element = get_selected_element(picker);
	SDL_DateTime value = picker->value;
	clear_typed(picker);
	if (!typed && (element == DATE_YEAR || element == DATE_MONTH || element == DATE_DAY)) {
		update_text(picker);
		return false;
	}
	switch (element) {
		case DATE_YEAR: value.year = typed; date_clamp_day(&value); break;
		case DATE_MONTH: value.month = typed; date_clamp_day(&value); break;
		case DATE_DAY: value.day = typed; date_clamp_day(&value); break;
		case DATE_HOUR: value.hour = picker->uses_12_hours ? typed % 12 + (value.hour >= 12 ? 12 : 0) : typed; break;
		case DATE_MINUTE: value.minute = typed; break;
		case DATE_SECOND: value.second = typed; break;
		default: break;
	}
	return change_value(picker, value);
}

// 回调中可能释放 picker，之后还要使用时用它。
static bool commit_guarded(DatePicker *picker) {
	View *view = view_retain(&picker->base); // 嵌入的视图为 NULL，由持有它的控件负责
	commit_typed(picker);
	const bool alive = !view || view->internal.references > 1;
	view_release(view);
	return alive;
}

static int get_max(const DatePicker *picker, int element) {
	switch (element) {
		case DATE_YEAR: return 9999;
		case DATE_MONTH: return 12;
		case DATE_DAY: return SDL_GetDaysInMonth(picker->value.year, picker->value.month);
		case DATE_HOUR: return picker->uses_12_hours ? 12 : 23;
		default: return 59;
	}
}

static bool type_digit(DatePicker *picker, int digit) {
	const int element = get_selected_element(picker);
	if (element < 0 || element == DATE_PERIOD) return false;
	const int max = get_max(picker, element), typed = picker->typed * 10 + digit, count = picker->typed_count + 1;
	if (typed > max) return true; // 与系统相同，忽略这一位
	picker->typed = typed;
	picker->typed_count = count;
	picker->commit_time = 0;
	if ((typed && typed * 10 > max) || count >= (max > 99 ? 4 : 2)) commit_typed(picker);
	else update_text(picker);
	return true;
}

static void adjust(DatePicker *picker, int amount) {
	if (!commit_guarded(picker)) return;
	SDL_DateTime value = picker->value;
	const int element = get_selected_element(picker);
	if (element < 0) return;
	date_add(&value, (DateElement)element, amount);
	change_value(picker, value);
}

// MARK: ---选择---
static int find_next(const DatePicker *picker, int index, int step) {
	for (index += step; index >= 0 && index < picker->segment_count; index += step) {
		if (get_segment(picker, index)->element >= 0) return index;
	}
	return -1;
}

static void select_segment(DatePicker *picker, int index) {
	if (index == picker->selected || !commit_guarded(picker)) return;
	picker->selected = index;
	view_set_needs_display(&picker->base);
}

// 到头之后从另一头开始。
static void move_selection(DatePicker *picker, int step) {
	int index = find_next(picker, picker->selected, step);
	if (index < 0) index = find_next(picker, step > 0 ? -1 : picker->segment_count, step);
	if (index >= 0) select_segment(picker, index);
}

static int find_segment(const DatePicker *picker, SDL_FPoint location) {
	int nearest = -1;
	float distance = 0;
	for (int i = 0; i < picker->segment_count; i++) {
		const View *view = &picker->segments[i].base;
		const float away = SDL_max(SDL_max(view->x - location.x, location.x - view->x - view->width), 0);
		if (picker->segments[i].element < 0 || (nearest >= 0 && away >= distance)) continue;
		nearest = i;
		distance = away;
	}
	return nearest;
}

// MARK: ---月历---
static void SDLCALL pick_day(CalendarView *calendar) {
	DatePicker *picker = view_get_context(&calendar->base);
	SDL_DateTime value = picker->value;
	value.year = calendar->value.year;
	value.month = calendar->value.month;
	value.day = calendar->value.day;
	value.day_of_week = calendar->value.day_of_week;
	clear_typed(picker);
	change_value(picker, value);
}

static void open_calendar(DatePicker *picker) {
	if (popover_is_shown(picker->popover)) return;
	if (!picker->popover) {
		View *panel = view_create();
		CalendarView *calendar = calendar_view_create();
		picker->popover = popover_create();
		if (!panel || !calendar || !picker->popover) {
			view_release(panel);
			view_release(calendar_view_as_view(calendar));
			popover_release(picker->popover);
			picker->popover = NULL;
			return;
		}
		picker->popover->animates = false; // 与系统的月历相同，直接出现
		panel->padding = (EdgeInset){CALENDAR_PADDING, CALENDAR_PADDING, CALENDAR_PADDING, CALENDAR_PADDING};
		calendar_view_set_bordered(calendar, false);
		calendar->emphasized = true;
		calendar->base.focus_rule = FOCUS_NONE; // 键盘仍然由输入框接收
		calendar->on_change = pick_day;
		view_set_context(&calendar->base, picker, NULL);
		view_add_subview(panel, &calendar->base);
		view_release(&calendar->base);
		popover_set_content_view(picker->popover, panel);
		view_release(panel);
		picker->calendar = calendar;
		picker->popover->behavior = POPOVER_BEHAVIOR_TRANSIENT;
		picker->popover->hides_arrow = true;
		picker->popover->becomes_key = false;
	}
	sync_calendar(picker);
	popover_show(picker->popover, &picker->field, NULL, POPOVER_EDGE_BOTTOM);
}

// MARK: ---响应---
static bool SDLCALL touch_began(View *view, Touch *touch) {
	DatePicker *picker = TO_VIEW(view, DatePicker);
	const SDL_FPoint location = touch_get_location(touch, view);
	if (!picker->enabled) return true; // 仍然挡住后面的视图
	if (!view_contains(&picker->field, location)) return false;
	const int index = find_segment(picker, location);
	view_become_first_responder(view);
	if (index < 0 || (index != picker->selected && !commit_guarded(picker))) return true;
	picker->selected = index;
	view_set_needs_display(view);
	const int element = get_selected_element(picker);
	if (picker->presents_calendar && element >= DATE_YEAR && element <= DATE_DAY) open_calendar(picker);
	else popover_close(picker->popover);
	return true;
}

static bool SDLCALL press_began(View *view, const KeyPress *press) {
	DatePicker *picker = TO_VIEW(view, DatePicker);
	if (!view->is_first_responder || !picker->enabled || press->modifiers & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI)) return false;
	const bool backward = press->modifiers & SDL_KMOD_SHIFT;
	const SDL_Keycode key = press->key;
	if (key == SDLK_TAB) { // 最后一段之后，换到下一个控件
		const int index = find_next(picker, picker->selected, backward ? -1 : 1);
		if (index < 0) return false;
		select_segment(picker, index);
		return true;
	}
	if (key == SDLK_LEFT || key == SDLK_RIGHT) {
		move_selection(picker, key == SDLK_RIGHT ? 1 : -1);
		return true;
	}
	if (key == SDLK_UP || key == SDLK_DOWN) {
		adjust(picker, key == SDLK_UP ? 1 : -1);
		return true;
	}
	if (key == SDLK_ESCAPE && popover_is_shown(picker->popover)) {
		popover_close(picker->popover);
		return true;
	}
	if (key == SDLK_BACKSPACE && picker->typed_count) {
		picker->typed /= 10;
		picker->typed_count--;
		picker->commit_time = 0;
		update_text(picker);
		return true;
	}
	if (key == SDLK_RETURN || key == SDLK_KP_ENTER) return commit_typed(picker);
	if (get_selected_element(picker) == DATE_PERIOD && (key == SDLK_A || key == SDLK_P)) {
		if ((picker->value.hour >= 12) != (key == SDLK_P)) adjust(picker, 1);
		return true;
	}
	if (key >= SDLK_0 && key <= SDLK_9 && !backward) return type_digit(picker, (int)(key - SDLK_0));
	if (key == SDLK_KP_0) return type_digit(picker, 0);
	if (key >= SDLK_KP_1 && key <= SDLK_KP_9) return type_digit(picker, (int)(key - SDLK_KP_1) + 1);
	return false;
}

static bool SDLCALL can_become_first_responder(const View *view) {
	return TO_VIEW(view, DatePicker)->enabled;
}

static void SDLCALL first_responder_changed(View *view) {
	DatePicker *picker = TO_VIEW(view, DatePicker);
	view_set_needs_display(view);
	if (view->is_first_responder) {
		if (picker->selected < 0) picker->selected = find_next(picker, -1, 1);
		return;
	}
	popover_close(picker->popover);
	if (picker->typed_count) picker->commit_time = 1; // 正在切换第一响应者，下一次更新时再确定
}

// 窗口没有激活时，第一次点击只激活窗口，不改变日期，与 NSDatePicker 相同，里面的步进器也一样。
static const ViewResponder responder = {
	.touch_began = touch_began, .press_began = press_began,
	.can_become_first_responder = can_become_first_responder, .first_responder_changed = first_responder_changed
};

static void SDLCALL step(Stepper *stepper) {
	DatePicker *picker = (DatePicker *)((char *)stepper - offsetof(DatePicker, stepper));
	const double value = stepper->value;
	const int amount = value > picker->stepped ? 1 : -1;
	picker->stepped = value;
	view_become_first_responder(&picker->base);
	adjust(picker, amount);
}

// MARK: ---更新和绘制---
static void SDLCALL commit_from_update(View *view) {
	commit_typed(TO_VIEW(view, DatePicker));
}

static bool SDLCALL update(View *view, Uint64 now, Uint64 *next) {
	DatePicker *picker = TO_VIEW(view, DatePicker);
	if (!picker->typed_count) return false;
	if (!picker->commit_time) picker->commit_time = now + TYPING_DELAY;
	if (now >= picker->commit_time) view_perform_after_update(view, commit_from_update);
	else view_request_update(next, picker->commit_time);
	return false;
}

static bool SDLCALL draw_field(const View *view, ViewDrawContext *ctx) {
	const float radius = view->corner_radius.top_left + 1;
	const View border = { // 与输入框相同，画在边缘之外
		.x = view->x - 1, .y = view->y - 1, .width = view->width + 2, .height = view->height + 2, .opacity = 1, .corner_radius = {radius, radius, radius, radius},
		.border = {.width = 1, .color = color_create_dynamic((SDL_Color){0, 0, 0, 20}, (SDL_Color){255, 255, 255, 12})}
	};
	return view_draw_background(&border, ctx);
}

static float SDLCALL get_opacity(const View *view) {
	return TO_VIEW(view, DatePicker)->enabled ? 1 : DISABLED_OPACITY;
}

static void SDLCALL get_accessibility(const View *view, AccessibilityElement *element) {
	const DatePicker *picker = TO_VIEW(view, DatePicker);
	element->role = ACCESSIBILITY_ROLE_DATE_FIELD;
	element->value = (double)date_to_days(&picker->value);
	element->enabled = picker->enabled;
}

static void SDLCALL deinit_view(View *view) {
	date_picker_deinit(TO_VIEW(view, DatePicker));
}

static const ViewClass field_class = {.draw_content = draw_field, .get_drawn_bounds = view_draws_nearby};
static const ViewClass picker_class = {.update = update, .get_opacity = get_opacity, .get_accessibility = get_accessibility, .deinit = deinit_view};

// MARK: ---属性---
void date_picker_set_value(DatePicker *picker, SDL_DateTime value) {
	date_constrain(&value, &picker->min_value, &picker->max_value);
	date_clamp_day(&value);
	picker->value = value;
	clear_typed(picker);
	update_text(picker);
	sync_calendar(picker);
}

void date_picker_set_limits(DatePicker *picker, SDL_DateTime min_value, SDL_DateTime max_value) {
	picker->min_value = min_value;
	picker->max_value = max_value;
	date_picker_set_value(picker, picker->value);
}

void date_picker_set_enabled(DatePicker *picker, bool enabled) {
	picker->enabled = enabled;
	stepper_set_enabled(&picker->stepper, enabled);
	if (!enabled) clear_typed(picker), popover_close(picker->popover);
	update_text(picker);
}

void date_picker_set_shows_stepper(DatePicker *picker, bool shows_stepper) {
	picker->shows_stepper = shows_stepper;
	view_set_hidden(&picker->stepper.base, !shows_stepper);
}

void date_picker_set_control_size(DatePicker *picker, ControlSize size) {
	picker->control_size = size;
	update_style(picker);
}

// MARK: ---LifeCycle---
void date_picker_deinit(DatePicker *picker) {
	if (!picker) return;
	if (picker->calendar) view_set_context(&picker->calendar->base, NULL, NULL), picker->calendar->on_change = NULL;
	popover_close(picker->popover);
	popover_release(picker->popover);
	picker->popover = NULL;
	picker->calendar = NULL;
}

void date_picker_init(DatePicker *picker, DatePickerElements elements) {
	SDL_zerop(picker);
	picker->enabled = picker->shows_stepper = true;
	picker->selected = -1;
	View *base = &picker->base, *field = &picker->field;
	view_init(base);
	base->view_class = &picker_class;
	base->responder = &responder;
	base->focus_rule = FOCUS_ALWAYS;
	base->shows_focus_ring = false; // 选中的一段变成强调色
	base->axis = AXIS_HORIZONTAL;
	base->alignment_y = 0.5f;
	base->spacing = STEPPER_GAP;
	view_init(field);
	field->view_class = &field_class;
	field->user_interaction_enabled = false; // 由 base 响应
	field->axis = AXIS_HORIZONTAL;
	field->alignment_y = 0.5f;
	field->padding = (EdgeInset){.left = FIELD_PADDING, .right = FIELD_PADDING};
	field->background = background_color(color_create_dynamic((SDL_Color){255, 255, 255, 217}, (SDL_Color){22, 22, 22, 217})); // 与输入框相同
	view_add_subview(base, field);
	static ViewResponder stepper_responder;
	stepper_init(&picker->stepper);
	stepper_responder = *picker->stepper.base.responder;
	stepper_responder.accepts_first_mouse = NULL;
	picker->stepper.base.responder = &stepper_responder;
	picker->stepper.base.focus_rule = FOCUS_NONE;
	stepper_set_min_value(&picker->stepper, -1e9);
	stepper_set_max_value(&picker->stepper, 1e9);
	picker->stepper.on_change = step;
	view_add_subview(base, &picker->stepper.base);
	date_get_now(&picker->value);
	date_picker_set_elements(picker, elements);
}

DatePicker *date_picker_create(DatePickerElements elements) {
	DatePicker *picker = calloc(1, sizeof *picker);
	if (!picker) return NULL;
	date_picker_init(picker, elements);
	view_manage_allocation(&picker->base);
	return picker;
}
