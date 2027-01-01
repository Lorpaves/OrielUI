#include "PopUpButton.h"
#include "ControlDraw.h"
#include "Foundation/utils.h"
#include "View/ImageDraw.h"
#include "View/PathDraw.h"
#include <stdlib.h>

// 以下从 macOS 27 的 NSPopUpButton 的图层读取，其余与按钮相同。
typedef struct Metrics {
	float arrow_scale;
	float gap, trailing; // 箭头到标题和右边的距离
	float drop;          // 执行操作的菜单离按钮多远
} Metrics;

static const Metrics metrics[CONTROL_SIZE_COUNT] = {
	[CONTROL_SIZE_REGULAR] = {1, 18, 10, 3}, [CONTROL_SIZE_SMALL] = {0.867f, 15, 8, 1}, [CONTROL_SIZE_MINI] = {0.867f, 11, 6, 0},
	[CONTROL_SIZE_LARGE] = {1.27f, 21.5f, 10.5f, 3}, [CONTROL_SIZE_EXTRA_LARGE] = {1.27f, 28.5f, 13.5f, 3}
};

#define ARROW_WIDTH 7.5f
#define ARROW_STROKE 1.55f
#define MENU_INSET 5.0f            // 执行操作的菜单比按钮靠左多少
#define DISABLED_OPACITY 0.5f      // 与按钮相同
#define DISABLED_TEXT_OPACITY 0.6f

// MARK: ---布局---
static float get_title_width(const PopUpButton *button, const char *title) {
	Label label;
	label_init(&label, title);
	label_set_font(&label, control_get_bezel_metrics(button->control_size)->font_size, FONT_WEIGHT_REGULAR);
	view_fit_width(&label.base);
	float width = label.base.width;
	label_deinit(&label);
	return width;
}

// 按最宽的一项计算，换选项时按钮的大小不变。
static Size SDLCALL fitting_size(View *view, float width, float height) {
	(void)width;
	(void)height;
	PopUpButton *button = TO_VIEW(view, PopUpButton);
	float widest = button->pulls_down || !button->menu ? get_title_width(button, label_get_text(&button->label)) : 0;
	for (const MenuItem *item = button->menu && !button->pulls_down ? button->menu->first_item : NULL; item; item = item->next) {
		if (!item->hidden && !item->is_separator) widest = SDL_max(widest, get_title_width(button, menu_item_get_title(item)));
	}
	return (Size){SDL_ceilf(widest), -1};
}

static float SDLCALL get_min_width(View *view) {
	return view->padding.left + view->padding.right;
}

static void update_style(PopUpButton *button) {
	View *base = &button->base;
	const ControlBezelMetrics *bezel = control_get_bezel_metrics(button->control_size);
	const Metrics *m = &metrics[button->control_size];
	const float radius = bezel->corner_radius;
	base->corner_radius = (CornerRadii){radius, radius, radius, radius};
	base->min_height = bezel->height;
	label_set_font(&button->label, bezel->font_size, FONT_WEIGHT_REGULAR);
	const float vertical = control_get_vertical_padding(button->control_size, button->label.font);
	base->padding = (EdgeInset){.top = vertical, .bottom = vertical, .left = bezel->padding, .right = m->gap + ARROW_WIDTH * m->arrow_scale + m->trailing};
	view_set_needs_layout(base);
}

// MARK: ---绘制---
static float SDLCALL get_opacity(const View *view) {
	return TO_VIEW(view, PopUpButton)->enabled ? 1 : DISABLED_OPACITY;
}

static bool draw_arrow(PopUpButton *button, ViewDrawContext *ctx) {
	static Path *paths[2]; // 依次为上下两个和向下的一个，一直保留
	static const char *const data[] = {"M.9 3.65L3.6 .9L6.3 3.65M.9 6.9L3.6 9.6L6.3 6.9", "M.9 .9L3.6 3.6L6.3 .9"};
	static const StrokeStyle style = {.width = ARROW_STROKE, .cap = LINE_CAP_ROUND, .join = LINE_JOIN_ROUND, .trim_end = 1};
	const View *view = &button->base;
	const Metrics *m = &metrics[button->control_size];
	const int index = button->pulls_down;
	const float width = ARROW_WIDTH * m->arrow_scale, height = (index ? 4.5f : 10.5f) * m->arrow_scale;
	if (!paths[index]) paths[index] = path_create_svg(data[index]);
	if (!button->arrow_cache) button->arrow_cache = SDL_calloc(1, sizeof *button->arrow_cache);
	if (!paths[index] || !button->arrow_cache) return false;
	const View area = {.x = view->x + view->width - m->trailing - width, .y = view->y + (view->height - height) / 2, .width = width, .height = height};
	SDL_FRect rect;
	if (!path_cache_update(button->arrow_cache, paths[index], &area, (SDL_FRect){0, 0, ARROW_WIDTH, height / m->arrow_scale}, &style, false, ctx, &rect)) return false;
	return !button->arrow_cache->mask.surface || image_draw_mask(ctx, button->arrow_cache->mask.surface, rect, COLOR_LABEL);
}

static bool SDLCALL draw_content(const View *view, ViewDrawContext *ctx) {
	PopUpButton *button = (PopUpButton *)TO_VIEW(view, PopUpButton);
	bool pressed = button->enabled && (button->pressed || (button->menu && button->menu->is_open));
	if (pressed && !control_draw_shape((SDL_FRect){view->x, view->y, view->width, view->height}, view->corner_radius.top_left, COLOR_QUATERNARY_LABEL, ctx)) return false;
	if (!button->enabled) ctx->opacity *= DISABLED_TEXT_OPACITY;
	return draw_arrow(button, ctx);
}

static void SDLCALL get_accessibility(const View *view, AccessibilityElement *element) {
	const PopUpButton *button = TO_VIEW(view, PopUpButton);
	element->role = button->pulls_down ? ACCESSIBILITY_ROLE_MENU_BUTTON : ACCESSIBILITY_ROLE_POP_UP_BUTTON;
	element->label = label_get_text(&button->label);
	element->enabled = button->enabled;
}

// MARK: ---菜单---
static void SDLCALL redraw(Menu *menu) {
	view_set_needs_display(menu->userdata);
}

static void SDLCALL choose_item(MenuItem *item) {
	View *view = item->menu->userdata;
	if (!view) return; // 按钮已经销毁，菜单还被别处持有
	PopUpButton *button = TO_VIEW(view, PopUpButton);
	pop_up_button_select_item(button, item);
	if (button->on_change) button->on_change(button); // 里面可能释放 button
}

void pop_up_button_open(PopUpButton *button) {
	View *view = &button->base;
	const ControlBezelMetrics *bezel = control_get_bezel_metrics(button->control_size);
	MenuItem *item = button->selected_item ? button->selected_item : button->menu->first_item;
	if (!button->enabled || !item) return;
	button->menu->minimum_width = view->width;
	view_set_needs_display(view);
	// 选中的一项盖在按钮上，标题对齐。系统不支持时和执行操作的菜单一样，显示在按钮下面。
	if (!button->pulls_down && menu_can_position_item()) {
		const SDL_FPoint point = {view->x + bezel->padding - MENU_ITEM_TITLE_X, view->y + (view->height - MENU_ITEM_HEIGHT) / 2};
		menu_pop_up_positioning_item(button->menu, item, view, point);
		return;
	}
	float inset = menu_can_position_item() ? MENU_INSET : 0;
	menu_pop_up(button->menu, view, (SDL_FPoint){view->x - inset, view->y + view->height + metrics[button->control_size].drop});
}

// MARK: ---响应---
static bool SDLCALL touch_began(View *view, Touch *touch) {
	PopUpButton *button = TO_VIEW(view, PopUpButton);
	button->tapped = button->pressed = button->enabled && touch->type == TOUCH_DIRECT;
	view_set_needs_display(view);
	if (!button->enabled || button->tapped) return true;
	pop_up_button_open(button);
	menu_begin_touch(touch);
	return true;
}

static void SDLCALL touch_moved(View *view, Touch *touch) {
	PopUpButton *button = TO_VIEW(view, PopUpButton);
	if (!button->tapped) {
		menu_move_touch(touch);
		return;
	}
	bool pressed = view_contains(view, touch_get_location(touch, view));
	if (pressed != button->pressed) view_set_needs_display(view);
	button->pressed = pressed;
}

static void SDLCALL touch_cancelled(View *view, Touch *touch) {
	(void)touch;
	PopUpButton *button = TO_VIEW(view, PopUpButton);
	button->tapped = button->pressed = false;
	view_set_needs_display(view);
}

static void SDLCALL touch_ended(View *view, Touch *touch) {
	PopUpButton *button = TO_VIEW(view, PopUpButton);
	if (!button->tapped) {
		menu_end_touch(touch); // 可能执行了菜单项，之后不能再使用 button
		return;
	}
	touch_moved(view, touch);
	bool opens = button->pressed;
	touch_cancelled(view, touch);
	if (opens) pop_up_button_open(button);
}

static bool SDLCALL press_began(View *view, const KeyPress *press) {
	PopUpButton *button = TO_VIEW(view, PopUpButton);
	bool opens = press->key == SDLK_SPACE || press->key == SDLK_UP || press->key == SDLK_DOWN;
	if (!view->is_first_responder || !button->enabled || !opens || press->modifiers & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI)) return false;
	if (!press->repeats) pop_up_button_open(button);
	return true;
}

static bool SDLCALL can_become_first_responder(const View *view) {
	return TO_VIEW(view, PopUpButton)->enabled;
}

static const ViewResponder responder = {
	.touch_began = touch_began, .touch_moved = touch_moved, .touch_ended = touch_ended, .touch_cancelled = touch_cancelled,
	.accepts_first_mouse = view_always_accepts_first_mouse, .press_began = press_began, .can_become_first_responder = can_become_first_responder
};

// MARK: ---内容---
MenuItem *pop_up_button_add_item(PopUpButton *button, const char *title) {
	MenuItem *item = button->menu ? menu_add_item(button->menu, title, choose_item, 0) : NULL;
	if (item && !button->selected_item && !button->pulls_down) pop_up_button_select_item(button, item);
	view_set_needs_layout(&button->base);
	return item;
}

void pop_up_button_remove_all_items(PopUpButton *button) {
	pop_up_button_select_item(button, NULL);
	if (button->menu) menu_remove_all_items(button->menu);
	view_set_needs_layout(&button->base);
}

void pop_up_button_select_item(PopUpButton *button, MenuItem *item) {
	if (button->pulls_down) {
		button->selected_item = item;
		return;
	}
	if (button->selected_item) button->selected_item->state = MENU_ITEM_OFF;
	button->selected_item = item;
	if (item) item->state = MENU_ITEM_ON;
	label_set_text(&button->label, menu_item_get_title(item));
	view_set_needs_display(&button->base);
}

void pop_up_button_select_index(PopUpButton *button, int index) {
	MenuItem *item = index >= 0 && button->menu ? button->menu->first_item : NULL;
	while (item && index-- > 0) item = item->next;
	pop_up_button_select_item(button, item);
}

int pop_up_button_get_selected_index(const PopUpButton *button) {
	int index = 0;
	for (const MenuItem *item = button->menu ? button->menu->first_item : NULL; item; item = item->next, index++) {
		if (item == button->selected_item) return index;
	}
	return -1;
}

void pop_up_button_set_title(PopUpButton *button, const char *title) {
	label_set_text(&button->label, title);
}

void pop_up_button_set_control_size(PopUpButton *button, ControlSize size) {
	button->control_size = size;
	update_style(button);
}

void pop_up_button_set_enabled(PopUpButton *button, bool enabled) {
	button->enabled = enabled;
	view_set_needs_display(&button->base);
}

// MARK: ---LifeCycle---
void pop_up_button_deinit(PopUpButton *button) {
	if (!button) return;
	if (button->menu) {
		button->menu->did_close = NULL;
		if (button->menu->is_open) menu_cancel_tracking(); // 菜单可能还被别处持有，不会随按钮销毁
		button->menu->userdata = NULL;
	}
	menu_destroy(button->menu);
	button->menu = NULL;
	button->selected_item = NULL;
	label_deinit(&button->label);
	if (button->arrow_cache) path_cache_clear(button->arrow_cache);
	SDL_free(button->arrow_cache);
	button->arrow_cache = NULL;
}

static void SDLCALL deinit_view(View *view) {
	pop_up_button_deinit(TO_VIEW(view, PopUpButton));
}

static const ViewClass pop_up_class = {
	.fitting_size = fitting_size, .get_min_width = get_min_width, .draw_content = draw_content, .get_opacity = get_opacity,
	.get_drawn_bounds = view_draws_nearby, .get_accessibility = get_accessibility, .deinit = deinit_view
};

void pop_up_button_init(PopUpButton *button, bool pulls_down) {
	*button = (PopUpButton){.pulls_down = pulls_down, .enabled = true};
	View *base = &button->base;
	view_init(base);
	base->view_class = &pop_up_class;
	base->responder = &responder;
	base->axis = AXIS_HORIZONTAL;
	base->alignment_y = 0.5f;
	base->background = background_color(COLOR_FILL);
	base->focus_rule = FOCUS_SYSTEM;
	button->menu = menu_create();
	if (button->menu) {
		button->menu->userdata = base;
		button->menu->did_close = redraw;
	}
	label_init(&button->label, NULL);
	button->label.text_color = COLOR_LABEL;
	button->label.max_lines = 1;
	button->label.base.sizing_rule_horizontal = SIZING_RULE_GROW; // 放不下时显示省略号
	view_add_subview(base, &button->label.base);
	update_style(button);
}

PopUpButton *pop_up_button_create(bool pulls_down) {
	PopUpButton *button = calloc(1, sizeof *button);
	if (!button) return NULL;
	pop_up_button_init(button, pulls_down);
	view_manage_allocation(&button->base);
	return button;
}
