#include "ColorWell.h"
#include "Button.h"
#include "ColorDrag.h"
#include "ColorGrid.h"
#include "ColorPanel.h"
#include "ControlDraw.h"
#include "Foundation/utils.h"
#include "Popover.h"
#include <stdlib.h>

// 以下从 macOS 27 的 NSColorWell 的图层和 NSColorPopoverController 的视图中读取。
#define RING_WIDTH 3.0f
#define PART_GAP 1.0f
#define POPOVER_MARGIN 14.0f
#define DISABLED_OPACITY 0.5f
#define DRAG_DISTANCE 3.0f

enum { PART_COLOR, PART_PANEL };

// MARK: ---布局---
static float get_height(const ColorWell *well) {
	const ControlSize size = well->control_size == CONTROL_SIZE_EXTRA_LARGE ? CONTROL_SIZE_LARGE : well->control_size;
	return control_get_bezel_metrics(size)->height;
}

static Size SDLCALL fitting_size(View *view, float width, float height) {
	(void)width, (void)height;
	const ColorWell *well = TO_VIEW(view, ColorWell);
	const float size = get_height(well);
	return (Size){well->style == COLOR_WELL_STYLE_EXPANDED ? size * 3 : size * 2, size};
}

static void get_parts(const ColorWell *well, SDL_FRect *color, SDL_FRect *panel) {
	const View *view = &well->base;
	const float height = get_height(well), top = view->y + (view->height - height) / 2;
	const float side = well->style == COLOR_WELL_STYLE_EXPANDED ? height : 0;
	*color = (SDL_FRect){view->x, top, view->width - side - (side > 0 ? PART_GAP : 0), height};
	*panel = (SDL_FRect){view->x + view->width - side, top, side, height};
}

static int find_part(const ColorWell *well, SDL_FPoint location) {
	SDL_FRect color, panel;
	get_parts(well, &color, &panel);
	return SDL_PointInRectFloat(&location, &panel) ? PART_PANEL : SDL_PointInRectFloat(&location, &color) ? PART_COLOR : -1;
}

// MARK: ---绘制---
static SDL_Color get_border_color(void) {
	return color_create_dynamic((SDL_Color){0, 0, 0, 32}, (SDL_Color){255, 255, 255, 32});
}

// 半透明的颜色下面为黑白两半，分界线从左下到右上。
static bool draw_color(ColorWell *well, SDL_FRect rect, float radius, ViewDrawContext *ctx) {
	const SDL_Color color = well->color;
	View swatch = {.x = rect.x, .y = rect.y, .width = rect.w, .height = rect.h, .opacity = 1, .corner_radius = {radius, radius, radius, radius}};
	if (color.a < 255) {
		// 两头各缩进高度的 1/4。渐变先在正方形中计算再拉伸，所以在正方形中与分界线垂直。绘制时按地址区分，不能使用局部变量。
		const float slope = (1 - rect.h / rect.w / 2) / 2;
		well->halves = (Gradient){.type = GRADIENT_LINEAR, .start = {0, 0.5f - slope}, .end = {1, 0.5f + slope}, .stop_count = 4, .stops = {
			{{0, 0, 0, 255}, 0}, {{0, 0, 0, 255}, 0.495f}, {{255, 255, 255, 255}, 0.505f}, {{255, 255, 255, 255}, 1}
		}};
		swatch.background = background_gradient(&well->halves);
		if (!view_draw_background(&swatch, ctx)) return false;
	}
	swatch.background = background_color(color);
	swatch.border = (Border){.width = 1, .color = get_border_color()};
	return view_draw_background(&swatch, ctx);
}

static bool draw_panel_button(const ColorWell *well, SDL_FRect rect, float radius, ViewDrawContext *ctx) {
	static const Gradient hues = {.type = GRADIENT_CONIC, .start = {0.5f, 0.5f}, .end = {1, 0.5f}, .stop_count = 7, .stops = {
		{{255, 0, 0, 255}, 0}, {{255, 255, 0, 255}, 0}, {{0, 255, 0, 255}, 0}, {{0, 255, 255, 255}, 0}, {{0, 0, 255, 255}, 0}, {{255, 0, 255, 255}, 0}, {{255, 0, 0, 255}, 0}
	}};
	static const Gradient center = {.type = GRADIENT_RADIAL, .start = {0.5f, 0.5f}, .end = {1, 1}, .stop_count = 2, .stops = {{{255, 255, 255, 255}, 0}, {{255, 255, 255, 0}, 0}}};
	const SDL_Color fill = control_get_fill_color((ControlFill){.pressed = well->pressed_part == PART_PANEL, .enabled = true}, ctx->dark);
	if (!control_draw_shape(rect, radius, well->active ? COLOR_ACCENT : fill, ctx)) return false;
	const float size = rect.h * 2 / 3, half = size / 2;
	View wheel = {.x = rect.x + rect.w / 2 - half, .y = rect.y + rect.h / 2 - half, .width = size, .height = size, .opacity = 1, .corner_radius = {half, half, half, half}};
	wheel.background = background_gradient(&hues);
	if (!view_draw_background(&wheel, ctx)) return false;
	wheel.background = background_gradient(&center);
	return view_draw_background(&wheel, ctx);
}

static bool SDLCALL draw_content(const View *view, ViewDrawContext *ctx) {
	ColorWell *well = TO_VIEW(view, ColorWell);
	const float radius = control_get_bezel_metrics(well->control_size == CONTROL_SIZE_EXTRA_LARGE ? CONTROL_SIZE_LARGE : well->control_size)->corner_radius;
	SDL_FRect color, panel;
	get_parts(well, &color, &panel);
	if (well->style == COLOR_WELL_STYLE_EXPANDED) return draw_color(well, color, radius, ctx) && draw_panel_button(well, panel, radius, ctx);
	if (well->style == COLOR_WELL_STYLE_DEFAULT) {
		const SDL_Color ring = well->active && view_window_is_active(ctx) ? COLOR_ACCENT : color_create_dynamic((SDL_Color){0, 0, 0, 25}, (SDL_Color){255, 255, 255, 25});
		if (!control_draw_shape(color, color.h / 2, ring, ctx)) return false;
		color = (SDL_FRect){color.x + RING_WIDTH, color.y + RING_WIDTH, color.w - RING_WIDTH * 2, color.h - RING_WIDTH * 2};
	}
	return draw_color(well, color, color.h / 2, ctx);
}

static float SDLCALL get_opacity(const View *view) {
	return TO_VIEW(view, ColorWell)->enabled ? 1 : DISABLED_OPACITY;
}

static bool SDLCALL focus_ring_mask_bounds(const View *view, SDL_FRect *bounds, float *corner_radius) {
	const ColorWell *well = TO_VIEW(view, ColorWell);
	SDL_FRect panel;
	get_parts(well, bounds, &panel);
	*corner_radius = well->style == COLOR_WELL_STYLE_EXPANDED ? control_get_bezel_metrics(well->control_size)->corner_radius : bounds->h / 2;
	return true;
}

static void SDLCALL get_accessibility(const View *view, AccessibilityElement *element) {
	const ColorWell *well = TO_VIEW(view, ColorWell);
	element->role = ACCESSIBILITY_ROLE_COLOR_WELL;
	element->value = (double)((Uint32)well->color.r << 16 | (Uint32)well->color.g << 8 | well->color.b);
	element->enabled = well->enabled;
}

static void SDLCALL deinit_view(View *view) {
	color_well_deinit(TO_VIEW(view, ColorWell));
}

static const ViewClass well_class = {
	.fitting_size = fitting_size, .draw_content = draw_content, .get_opacity = get_opacity, .get_drawn_bounds = view_draws_nearby,
	.focus_ring_mask_bounds = focus_ring_mask_bounds, .get_accessibility = get_accessibility, .deinit = deinit_view
};

// MARK: ---选择---
// 之后不能再使用 well，on_change 中可能已经释放。
static void change_color(ColorWell *well, SDL_Color color) {
	if (!well->supports_alpha && color.a) color.a = 255;
	const bool changed = SDL_memcmp(&color, &well->color, sizeof color) != 0;
	well->color = color;
	view_set_needs_display(&well->base);
	if (changed && well->on_change) well->on_change(well);
}

static void SDLCALL change_from_panel(SDL_Color color, void *context) {
	change_color(context, color);
}

static void SDLCALL panel_ended(void *context) {
	ColorWell *well = context;
	well->active = false;
	view_set_needs_display(&well->base);
}

void color_well_set_active(ColorWell *well, bool active) {
	if (active == well->active) return;
	if (!active) {
		color_panel_end(well);
		panel_ended(well);
		color_panel_close();
		return;
	}
	const ColorPanelClient client = {.color = well->color, .shows_alpha = well->supports_alpha, .on_change = change_from_panel, .did_end = panel_ended, .context = well};
	well->active = color_panel_show(&client);
	view_set_needs_display(&well->base);
}

static ColorWell *get_owner(const View *view) {
	while (view->parent && !view_get_context(view)) view = view->parent;
	return view_get_context(view);
}

static void SDLCALL pick_from_grid(ColorGrid *grid, SDL_Color color) {
	ColorWell *well = get_owner(&grid->base);
	popover_close(well->popover);
	if (well->active) color_panel_set_color(color);
	change_color(well, color);
}

static void SDLCALL show_panel(Button *button, void *context) {
	(void)button;
	ColorWell *well = context;
	popover_close(well->popover);
	color_well_set_active(well, true);
}

static bool create_popover(ColorWell *well) {
	View *content = view_create();
	ColorGrid *basic = color_grid_create(NULL, 12, 12), *all = color_grid_create(NULL, 0, 12);
	Button *button = button_create(prefers_chinese() ? "显示颜色…" : "Show Colors…");
	well->popover = popover_create();
	const bool ok = content && basic && all && button && well->popover;
	if (ok) {
		content->padding = (EdgeInset){POPOVER_MARGIN, POPOVER_MARGIN, POPOVER_MARGIN, POPOVER_MARGIN};
		content->spacing = POPOVER_MARGIN;
		content->alignment_x = 0.5f;
		view_set_context(content, well, NULL);
		basic->on_select = all->on_select = pick_from_grid;
		button_set_control_size(button, CONTROL_SIZE_SMALL);
		button_set_action(button, show_panel, well, NULL);
		view_add_subview(content, &basic->base);
		view_add_subview(content, &all->base);
		view_add_subview(content, &button->base);
		popover_set_content_view(well->popover, content);
		well->popover->behavior = POPOVER_BEHAVIOR_TRANSIENT;
	} else {
		popover_release(well->popover);
		well->popover = NULL;
	}
	view_release(color_grid_as_view(basic));
	view_release(color_grid_as_view(all));
	view_release(button_as_view(button));
	view_release(content);
	return ok;
}

static void perform_part(ColorWell *well, int part) {
	if (part == PART_PANEL || well->style == COLOR_WELL_STYLE_DEFAULT) {
		color_well_set_active(well, !well->active);
		return;
	}
	SDL_FRect color, panel;
	get_parts(well, &color, &panel);
	if (well->popover || create_popover(well)) popover_toggle(well->popover, &well->base, &color, POPOVER_EDGE_BOTTOM);
}

// MARK: ---响应---
static bool SDLCALL touch_began(View *view, Touch *touch) {
	ColorWell *well = TO_VIEW(view, ColorWell);
	well->press_point = touch_get_location(touch, view);
	if (well->enabled) well->pressed_part = find_part(well, well->press_point);
	view_set_needs_display(view);
	return true; // 关闭后仍然挡住后面的视图
}

// 用鼠标拖动颜色，手指留给外面的列表滚动。
static void SDLCALL touch_moved(View *view, Touch *touch) {
	static const DraggingSource source = {.within_application = DRAG_OPERATION_COPY | DRAG_OPERATION_GENERIC, .outside_application = DRAG_OPERATION_COPY};
	ColorWell *well = TO_VIEW(view, ColorWell);
	const SDL_FPoint point = touch_get_location(touch, view);
	if (well->pressed_part != PART_COLOR || touch->type == TOUCH_DIRECT || !well->color.a) return;
	if (SDL_fabsf(point.x - well->press_point.x) > DRAG_DISTANCE || SDL_fabsf(point.y - well->press_point.y) > DRAG_DISTANCE) color_drag_begin(view, well->color, point, &source);
}

static bool SDLCALL accepts_drop(const View *view, const DraggingInfo *info) {
	return info->types & DRAG_TYPE_COLOR && TO_VIEW(view, ColorWell)->enabled && info->source != view;
}

static DragOperation SDLCALL drop_entered(View *view, const DraggingInfo *info) {
	(void)view;
	return color_drag_get_operation(info);
}

static bool SDLCALL perform_drop(View *view, const DraggingInfo *info) {
	ColorWell *well = TO_VIEW(view, ColorWell);
	SDL_Color color;
	if (!color_drag_read(info, &color)) return false;
	if (well->active) color_panel_set_color(color);
	change_color(well, color); // 之后不能再使用 well
	return true;
}

static const DraggingDestination destination = {.accepts = accepts_drop, .entered = drop_entered, .perform = perform_drop};

static void SDLCALL touch_cancelled(View *view, Touch *touch) {
	(void)touch;
	TO_VIEW(view, ColorWell)->pressed_part = -1;
	view_set_needs_display(view);
}

static void SDLCALL touch_ended(View *view, Touch *touch) {
	ColorWell *well = TO_VIEW(view, ColorWell);
	const int part = well->pressed_part;
	touch_cancelled(view, touch);
	if (part >= 0 && part == find_part(well, touch_get_location(touch, view))) perform_part(well, part);
}

static bool SDLCALL press_began(View *view, const KeyPress *press) {
	ColorWell *well = TO_VIEW(view, ColorWell);
	if (!view->is_first_responder || !well->enabled || press->key != SDLK_SPACE || press->modifiers & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI)) return false;
	if (!press->repeats) perform_part(well, PART_COLOR);
	return true;
}

static bool SDLCALL can_become_first_responder(const View *view) {
	return TO_VIEW(view, ColorWell)->enabled;
}

static const ViewResponder responder = {
	.dragging_destination = &destination, .touch_began = touch_began, .touch_moved = touch_moved, .touch_ended = touch_ended, .touch_cancelled = touch_cancelled, .accepts_first_mouse = view_always_accepts_first_mouse,
	.press_began = press_began, .can_become_first_responder = can_become_first_responder
};

// MARK: ---属性---
void color_well_set_color(ColorWell *well, SDL_Color color) {
	well->color = color;
	if (well->active) color_panel_set_color(color);
	view_set_needs_display(&well->base);
}

void color_well_set_style(ColorWell *well, ColorWellStyle style) {
	well->style = style;
	view_set_needs_layout(&well->base);
}

void color_well_set_enabled(ColorWell *well, bool enabled) {
	well->enabled = enabled;
	if (!enabled) {
		well->pressed_part = -1;
		popover_close(well->popover);
		color_well_set_active(well, false);
	}
	view_set_needs_display(&well->base);
}

void color_well_set_control_size(ColorWell *well, ControlSize size) {
	well->control_size = size;
	view_set_needs_layout(&well->base);
}

// MARK: ---LifeCycle---
void color_well_deinit(ColorWell *well) {
	if (!well) return;
	color_panel_end(well);
	well->active = false;
	popover_close(well->popover);
	popover_release(well->popover);
	well->popover = NULL;
}

void color_well_init(ColorWell *well, ColorWellStyle style) {
	*well = (ColorWell){.color = {0, 0, 0, 255}, .style = style, .enabled = true, .pressed_part = -1};
	view_init(&well->base);
	well->base.view_class = &well_class;
	well->base.responder = &responder;
	well->base.focus_rule = FOCUS_SYSTEM;
}

ColorWell *color_well_create(ColorWellStyle style) {
	ColorWell *well = calloc(1, sizeof *well);
	if (!well) return NULL;
	color_well_init(well, style);
	view_manage_allocation(&well->base);
	return well;
}
