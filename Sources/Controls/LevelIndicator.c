#include "LevelIndicator.h"
#include "ControlDraw.h"
#include <stdlib.h>

// 以下从 macOS 27 的 NSLevelIndicator 中读取。
#define BAR_HEIGHT 16.0f
#define BAR_RADIUS 2.0f
#define STAR_SIZE 12.0f
#define MIN_WIDTH 40.0f

static LevelIndicator *to_indicator(const View *view) {
	return TO_VIEW(view, LevelIndicator);
}

static int get_segment_count(const LevelIndicator *indicator) {
	return SDL_clamp((int)SDL_lround(indicator->max_value - indicator->min_value), 1, 1000);
}

static double get_fraction(const LevelIndicator *indicator) {
	const double range = indicator->max_value - indicator->min_value;
	return range > 0 ? SDL_clamp((indicator->value - indicator->min_value) / range, 0.0, 1.0) : 0;
}

static SDL_Color get_fill_color(const LevelIndicator *indicator) {
	const double value = indicator->value, warning = indicator->warning_value, critical = indicator->critical_value;
	if (warning == critical) return indicator->fill_color;
	const bool falls = critical < warning; // 越小越需要注意
	if (falls ? value <= critical : value >= critical) return indicator->critical_color;
	if (falls ? value <= warning : value >= warning) return indicator->warning_color;
	return indicator->fill_color;
}

// MARK: ---绘制---
static bool draw_block(SDL_FRect rect, CornerRadii radii, SDL_Color color, bool bordered, ViewDrawContext *ctx) {
	const View block = {.x = rect.x, .y = rect.y, .width = rect.w, .height = rect.h, .opacity = 1, .corner_radius = radii, .background = background_color(color), .border = {.width = bordered ? 0.5f : 0, .color = COLOR_SEPARATOR}};
	return view_draw_background(&block, ctx);
}

static bool draw_capacity(const LevelIndicator *indicator, ViewDrawContext *ctx) {
	const View *view = &indicator->base;
	const CornerRadii radii = {BAR_RADIUS, BAR_RADIUS, BAR_RADIUS, BAR_RADIUS};
	const SDL_Color fill = get_fill_color(indicator);
	const float fraction = (float)get_fraction(indicator);
	if (indicator->style == LEVEL_INDICATOR_STYLE_CONTINUOUS_CAPACITY) {
		const SDL_FRect bar = {view->x, view->y, view->width, view->height};
		const SDL_FRect filled = {bar.x, bar.y, bar.w * fraction, bar.h};
		return draw_block(bar, radii, COLOR_FILL, true, ctx) && (filled.w <= 0 || draw_block(filled, radii, fill, true, ctx));
	}
	const int count = get_segment_count(indicator), on = (int)SDL_lroundf(fraction * (float)count);
	const float width = view->width / (float)count;
	for (int i = 0; i < count; i++) {
		if (!draw_block((SDL_FRect){view->x + width * (float)i, view->y, width, view->height}, radii, i < on ? fill : COLOR_FILL, true, ctx)) return false;
	}
	return true;
}

static bool draw_stars(const LevelIndicator *indicator, ViewDrawContext *ctx) {
	static ControlSymbol star = {.data = "M6 0.6L7.6 4.3L11.6 4.6L8.6 7.2L9.5 11.1L6 9L2.5 11.1L3.4 7.2L0.4 4.6L4.4 4.3Z", .size = {12, 12}};
	const View *view = &indicator->base;
	const int count = get_segment_count(indicator), on = (int)SDL_lround(indicator->value - indicator->min_value);
	for (int i = 0; i < count; i++) {
		const SDL_FRect rect = {view->x + STAR_SIZE * (float)i, view->y, STAR_SIZE, STAR_SIZE};
		if (!control_draw_symbol(&star, rect, i < on ? get_fill_color(indicator) : COLOR_QUATERNARY_LABEL, &to_indicator(view)->star_cache, ctx)) return false;
	}
	return true;
}

static bool SDLCALL draw_content(const View *view, ViewDrawContext *ctx) {
	const LevelIndicator *indicator = to_indicator(view);
	return indicator->style == LEVEL_INDICATOR_STYLE_RATING ? draw_stars(indicator, ctx) : draw_capacity(indicator, ctx);
}

static float SDLCALL get_opacity(const View *view) {
	return to_indicator(view)->enabled ? 1 : 0.4f;
}

static Size SDLCALL fitting_size(View *view, float width, float height) {
	(void)width;
	(void)height;
	const LevelIndicator *indicator = to_indicator(view);
	if (indicator->style == LEVEL_INDICATOR_STYLE_RATING) return (Size){STAR_SIZE * (float)get_segment_count(indicator), STAR_SIZE};
	return (Size){MIN_WIDTH, BAR_HEIGHT};
}

static float SDLCALL get_min_width(View *view) {
	return to_indicator(view)->style == LEVEL_INDICATOR_STYLE_RATING ? view->width : MIN_WIDTH;
}

// MARK: ---响应---
// 之后不能再使用 indicator，on_change 中可能已经释放。
static void change(LevelIndicator *indicator, double value) {
	value = SDL_clamp(value, indicator->min_value, indicator->max_value);
	if (value == indicator->value) return;
	indicator->value = value;
	view_set_needs_display(&indicator->base);
	if (indicator->on_change) indicator->on_change(indicator);
}

// 连续的按位置，其他的为一格的整数，点到哪一格就亮到哪一格。
static double get_value_at(const LevelIndicator *indicator, SDL_FPoint location) {
	const View *view = &indicator->base;
	const double range = indicator->max_value - indicator->min_value, fraction = view->width > 0 ? (location.x - view->x) / view->width : 0;
	if (indicator->style == LEVEL_INDICATOR_STYLE_CONTINUOUS_CAPACITY) return indicator->min_value + range * fraction;
	return indicator->min_value + SDL_ceil(fraction * get_segment_count(indicator));
}

static bool SDLCALL touch_began(View *view, Touch *touch) {
	LevelIndicator *indicator = to_indicator(view);
	if (!indicator->editable || !indicator->enabled) return false;
	indicator->tracking = true;
	indicator->pressed_value = indicator->value;
	const double value = get_value_at(indicator, touch_get_location(touch, view));
	const bool clears = indicator->style == LEVEL_INDICATOR_STYLE_RATING && value == indicator->value;
	change(indicator, clears ? indicator->min_value : value);
	return true;
}

static void SDLCALL touch_moved(View *view, Touch *touch) {
	LevelIndicator *indicator = to_indicator(view);
	if (indicator->tracking && touch->location.x != touch->previous_location.x) change(indicator, get_value_at(indicator, touch_get_location(touch, view)));
}

static void SDLCALL touch_ended(View *view, Touch *touch) {
	(void)touch;
	to_indicator(view)->tracking = false;
}

static void SDLCALL touch_cancelled(View *view, Touch *touch) {
	(void)touch;
	LevelIndicator *indicator = to_indicator(view);
	if (!indicator->tracking) return;
	indicator->tracking = false;
	change(indicator, indicator->pressed_value);
}

static double get_step(const LevelIndicator *indicator) {
	return indicator->style == LEVEL_INDICATOR_STYLE_CONTINUOUS_CAPACITY ? (indicator->max_value - indicator->min_value) / 20 : 1;
}

static bool SDLCALL press_began(View *view, const KeyPress *press) {
	LevelIndicator *indicator = to_indicator(view);
	if (!indicator->editable || !indicator->enabled || press->modifiers & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI)) return false;
	switch (press->key) {
		case SDLK_RIGHT: case SDLK_UP: change(indicator, indicator->value + get_step(indicator)); return true;
		case SDLK_LEFT: case SDLK_DOWN: change(indicator, indicator->value - get_step(indicator)); return true;
		case SDLK_HOME: change(indicator, indicator->min_value); return true;
		case SDLK_END: change(indicator, indicator->max_value); return true;
		default: return false;
	}
}

// 拖动时不会变成滚动外面的列表。
static bool SDLCALL can_cancel_tracking(View *view, const Touch *touch, bool vertical) {
	(void)touch;
	return vertical && !to_indicator(view)->tracking;
}

static bool SDLCALL can_become_first_responder(const View *view) {
	return to_indicator(view)->editable && to_indicator(view)->enabled;
}

static const ViewResponder responder = {
	.touch_began = touch_began, .touch_moved = touch_moved, .touch_ended = touch_ended, .touch_cancelled = touch_cancelled, .can_cancel_tracking = can_cancel_tracking, .press_began = press_began, .can_become_first_responder = can_become_first_responder
};

// MARK: ---LifeCycle---
static void SDLCALL get_accessibility(const View *view, AccessibilityElement *element) {
	const LevelIndicator *indicator = to_indicator(view);
	element->role = indicator->editable ? ACCESSIBILITY_ROLE_SLIDER : ACCESSIBILITY_ROLE_PROGRESS_INDICATOR;
	element->value = indicator->value;
	element->min_value = indicator->min_value;
	element->max_value = indicator->max_value;
	element->enabled = indicator->enabled;
}

static bool SDLCALL perform_accessibility_action(View *view, AccessibilityAction action) {
	LevelIndicator *indicator = to_indicator(view);
	if (action == ACCESSIBILITY_ACTION_SHOW_MENU) return false;
	if (action == ACCESSIBILITY_ACTION_PRESS || !indicator->editable || !indicator->enabled) return true;
	change(indicator, indicator->value + (action == ACCESSIBILITY_ACTION_INCREMENT ? get_step(indicator) : -get_step(indicator)));
	return true;
}

static void SDLCALL deinit_indicator(View *view) {
	control_clear_symbol(&to_indicator(view)->star_cache);
}

static const ViewClass indicator_class = {
	.fitting_size = fitting_size, .get_min_width = get_min_width, .draw_content = draw_content, .get_opacity = get_opacity, .get_drawn_bounds = view_draws_nearby,
	.get_accessibility = get_accessibility, .perform_accessibility_action = perform_accessibility_action, .deinit = deinit_indicator
};

LevelIndicator *level_indicator_create(LevelIndicatorStyle style) {
	LevelIndicator *indicator = calloc(1, sizeof *indicator);
	if (!indicator) return NULL;
	*indicator = (LevelIndicator){
		.style = style, .max_value = 5, .enabled = true, .fill_color = style == LEVEL_INDICATOR_STYLE_RATING ? COLOR_SECONDARY_LABEL : color_system(SYSTEM_COLOR_GREEN),
		.warning_color = color_system(SYSTEM_COLOR_YELLOW), .critical_color = color_system(SYSTEM_COLOR_RED)
	};
	View *base = &indicator->base;
	view_init(base);
	view_manage_allocation(base);
	base->view_class = &indicator_class;
	base->responder = &responder;
	if (style != LEVEL_INDICATOR_STYLE_RATING) base->sizing_rule_horizontal = SIZING_RULE_GROW;
	return indicator;
}

void level_indicator_set_value(LevelIndicator *indicator, double value) {
	indicator->value = SDL_clamp(value, indicator->min_value, indicator->max_value);
	view_set_needs_display(&indicator->base);
}

void level_indicator_set_thresholds(LevelIndicator *indicator, double warning, double critical) {
	indicator->warning_value = warning;
	indicator->critical_value = critical;
	view_set_needs_display(&indicator->base);
}

void level_indicator_set_editable(LevelIndicator *indicator, bool editable) {
	indicator->editable = editable;
	indicator->base.focus_rule = editable ? FOCUS_SYSTEM : FOCUS_NONE;
}
