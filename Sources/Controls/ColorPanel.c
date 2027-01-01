#include "ColorPanel.h"
#include "Button.h"
#include "ColorDrag.h"
#include "ColorFavoritesView.h"
#include "ColorPicker.h"
#include "ScrollView.h"
#include "Shape.h"
#include "Foundation/utils.h"
#include "Platform/SystemColorSampler.h"
#include "View/Window.h"

// 以下从 macOS 27 的 NSColorPanel 的视图中读取。
#define PADDING 20.0f
#define SECTION_GAP 12.0f
#define SWATCH_WIDTH 32.0f
#define SWATCH_HEIGHT 28.0f
#define SWATCH_RADIUS 5.0f
#define SAMPLER_SIZE 21.0f
#define FAVORITES_GAP 5.0f
#define DRAG_DISTANCE 3.0f
#define MIN_PAGE_WIDTH 226.0f
#define MIN_PAGE_HEIGHT 243.0f
#define MAX_WIDTH 454.0f
#define MAX_HEIGHT 768.0f
#define FAVORITES_HEIGHT 74.0f // 四行，更多的滚动

static Window *window; // 关闭后只是隐藏，可以再次显示
static ColorPicker *picker; // 由 window 持有，以下也是
static View *current; // 当前的颜色
static ColorFavoritesView *favorites_view;
static float chrome_height; // 除了选择颜色的几页，其他内容的高度
static ColorPanelClient client;
static SDL_Color favorites[COLOR_FAVORITE_COUNT];
static struct { void (SDLCALL *on_change)(void *context); void *context; } favorites_handler;

static void end_client(void) {
	const ColorPanelClient ended = client;
	client = (ColorPanelClient){0};
	if (ended.did_end) ended.did_end(ended.context);
}

static void SDLCALL change_color(ColorPicker *changed) {
	view_set_needs_display(current);
	if (client.on_change) client.on_change(changed->color, client.context);
}

// 从收藏、吸管或者其他地方拖来的，相当于用户选择。
static void use_color(SDL_Color color) {
	if (!picker) return;
	color_picker_set_color(picker, color);
	change_color(picker);
}

// MARK: ---当前的颜色---
static SDL_FPoint press_point;
static bool pressed;

static bool SDLCALL draw_current(const View *view, ViewDrawContext *ctx) {
	const View swatch = {
		.x = view->x, .y = view->y, .width = view->width, .height = view->height, .opacity = 1, .corner_radius = {SWATCH_RADIUS, SWATCH_RADIUS, SWATCH_RADIUS, SWATCH_RADIUS},
		.background = background_color(picker->color), .border = {.width = 1, .color = color_create_dynamic((SDL_Color){0, 0, 0, 48}, (SDL_Color){255, 255, 255, 64})}
	};
	return view_draw_background(&swatch, ctx);
}

static bool SDLCALL current_touch_began(View *view, Touch *touch) {
	press_point = touch_get_location(touch, view);
	pressed = true;
	return true;
}

static void SDLCALL current_touch_moved(View *view, Touch *touch) {
	static const DraggingSource source = {.within_application = DRAG_OPERATION_COPY | DRAG_OPERATION_GENERIC, .outside_application = DRAG_OPERATION_COPY};
	const SDL_FPoint point = touch_get_location(touch, view);
	if (!pressed || (SDL_fabsf(point.x - press_point.x) <= DRAG_DISTANCE && SDL_fabsf(point.y - press_point.y) <= DRAG_DISTANCE)) return;
	pressed = false;
	color_drag_begin(view, picker->color, point, &source);
}

static DragOperation SDLCALL current_drop_entered(View *view, const DraggingInfo *info) {
	return info->source == view ? DRAG_OPERATION_NONE : color_drag_get_operation(info);
}

static bool SDLCALL current_perform_drop(View *view, const DraggingInfo *info) {
	(void)view;
	SDL_Color color;
	if (!color_drag_read(info, &color)) return false;
	use_color(color);
	return true;
}

static View *create_current(void) {
	static const ViewClass current_class = {.draw_content = draw_current};
	static const DraggingDestination destination = {.types = DRAG_TYPE_COLOR, .entered = current_drop_entered, .perform = current_perform_drop};
	static const ViewResponder responder = {
		.touch_began = current_touch_began, .touch_moved = current_touch_moved, .accepts_first_mouse = view_always_accepts_first_mouse, .dragging_destination = &destination
	};
	View *view = view_create();
	if (!view) return NULL;
	view->view_class = &current_class;
	view->responder = &responder;
	view->sizing_rule_horizontal = view->sizing_rule_vertical = SIZING_RULE_FIXED;
	view->width = SWATCH_WIDTH;
	view->height = SWATCH_HEIGHT;
	return view;
}

// MARK: ---吸管和收藏---
static void sampled(void *context, const SDL_Color *color) {
	(void)context;
	if (color) use_color(*color);
}

static void SDLCALL show_sampler(Button *button, void *context) {
	(void)button, (void)context;
	system_color_sampler_show(sampled, NULL);
}

static View *create_sampler(void) {
	static Path *path; // 一直保留
	if (!path) path = path_create_svg("M9.2 4.6L11.5 2.3A1.56 1.56 0 0 1 13.7 4.5L11.4 6.8M7.8 4.4L11.6 8.2M9.4 6L3.6 11.8L2.4 13.6L4.2 12.4L10 6.6");
	Shape *icon = shape_create(path);
	Button *button = button_create("");
	if (!icon || !button) {
		view_release(shape_as_view(icon));
		view_release(button_as_view(button));
		return NULL;
	}
	icon->view_box = (SDL_FRect){0, 0, 16, 16};
	icon->fill_color.a = 0;
	icon->stroke_color = COLOR_SECONDARY_LABEL;
	icon->stroke = (StrokeStyle){.width = 1.3f, .cap = LINE_CAP_ROUND, .join = LINE_JOIN_ROUND, .trim_end = 1};
	button_set_bordered(button, false);
	button_set_image(button, &icon->base, IMAGE_POSITION_ONLY);
	view_release(&icon->base); // 由按钮持有
	button_set_action(button, show_sampler, NULL, NULL);
	icon->base.sizing_rule_horizontal = icon->base.sizing_rule_vertical = SIZING_RULE_FIXED;
	icon->base.width = icon->base.height = SAMPLER_SIZE;
	view_set_tool_tip(&button->base, prefers_chinese() ? "挑选颜色" : "Pick Color");
	return &button->base;
}

static void SDLCALL choose_favorite(ColorFavoritesView *view, SDL_Color color) {
	(void)view;
	use_color(color);
}

static void SDLCALL favorites_changed(ColorFavoritesView *view) {
	SDL_memcpy(favorites, view->colors, sizeof favorites);
	if (favorites_handler.on_change) favorites_handler.on_change(favorites_handler.context);
}

void color_panel_set_favorites(const SDL_Color *colors, int count) {
	for (int i = 0; i < COLOR_FAVORITE_COUNT; i++) {
		favorites[i] = i < count ? colors[i] : (SDL_Color){0};
		if (favorites_view) color_favorites_view_set_color(favorites_view, i, favorites[i]);
	}
}

const SDL_Color *color_panel_get_favorites(int *count) {
	*count = COLOR_FAVORITE_COUNT;
	return favorites;
}

void color_panel_set_favorites_handler(void (SDLCALL *on_change)(void *context), void *context) {
	favorites_handler.on_change = on_change;
	favorites_handler.context = context;
}

static void add(View *parent, View *view) {
	if (!view) return;
	view_add_subview(parent, view);
	view_release(view); // 由 parent 持有
}

static bool create_bottom(View *parent) {
	View *row = view_create(), *column = view_create();
	ScrollView *scroll = scroll_view_create();
	current = create_current();
	favorites_view = color_favorites_view_create();
	if (!row || !column || !scroll || !current || !favorites_view) {
		view_release(row);
		view_release(scroll_view_as_view(scroll));
		view_release(column);
		view_release(current);
		view_release(color_favorites_view_as_view(favorites_view));
		current = NULL;
		favorites_view = NULL;
		return false;
	}
	row->axis = AXIS_HORIZONTAL;
	row->spacing = FAVORITES_GAP;
	column->spacing = 10;
	column->alignment_x = 0.5f;
	favorites_view->on_select = choose_favorite;
	favorites_view->on_change = favorites_changed;
	for (int i = 0; i < COLOR_FAVORITE_COUNT; i++) color_favorites_view_set_color(favorites_view, i, favorites[i]);
	add(column, current);
	if (system_color_sampler_is_available()) add(column, create_sampler());
	add(row, column);
	favorites_view->base.sizing_rule_horizontal = SIZING_RULE_GROW;
	View *list = scroll_view_as_view(scroll);
	list->sizing_rule_horizontal = SIZING_RULE_GROW;
	list->sizing_rule_vertical = SIZING_RULE_FIXED;
	list->height = FAVORITES_HEIGHT;
	add(list, &favorites_view->base);
	add(row, list);
	row->sizing_rule_horizontal = SIZING_RULE_GROW;
	add(parent, row);
	return true;
}

static void SDLCALL will_close(Window *closing) {
	(void)closing;
	end_client();
}

// 应用退出时窗口会真正销毁。
static void SDLCALL forget_window(void *context) {
	(void)context;
	window = NULL;
	picker = NULL;
	current = NULL;
	favorites_view = NULL;
}

// 拖动窗口的边缘时，先让几页占满剩下的地方，再按平常的方式排列。
static bool SDLCALL layout_content(View *view, LayoutStep step) {
	if (step == LAYOUT_PREPARE && chrome_height > 0 && picker) color_picker_set_page_size(picker, view->width - PADDING * 2, view->height - chrome_height);
	return false;
}

static bool create_window(void) {
	static const ViewClass content_class = {.layout_subviews = layout_content};
	window = window_create(prefers_chinese() ? "颜色" : "Colors", 266, 340, WINDOW_STYLE_TITLED | WINDOW_STYLE_UTILITY | WINDOW_STYLE_RESIZABLE);
	if (!window) return false;
	static const WindowDelegate delegate = {.will_close = will_close};
	window_set_delegate(window, &delegate, window, forget_window);
	window->released_when_closed = false;
	window_set_becomes_key_only_if_needed(window, true);
	picker = color_picker_create();
	if (!picker) return false;
	picker->on_change = change_color;
	View *content = window->content_view, *line = view_create();
	content->view_class = &content_class;
	chrome_height = 0;
	content->padding = (EdgeInset){PADDING, PADDING, PADDING, PADDING};
	content->spacing = SECTION_GAP;
	add(content, &picker->base);
	if (line) {
		line->sizing_rule_horizontal = SIZING_RULE_GROW;
		line->sizing_rule_vertical = SIZING_RULE_FIXED;
		line->height = 1;
		line->background = background_color(COLOR_SEPARATOR);
	}
	add(content, line);
	return create_bottom(content);
}

ColorPicker *color_panel_get_picker(void) {
	return (window && picker) || create_window() ? picker : NULL;
}

bool color_panel_show(const ColorPanelClient *next) {
	if ((!window || !picker) && !create_window()) return false;
	if (client.context != next->context) end_client();
	client = *next;
	color_picker_set_shows_alpha(picker, next->shows_alpha);
	color_picker_set_color(picker, next->color);
	// 大小由几页决定，保留用户调整过的。有没有不透明度时，其他内容的高度不同。
	View *content = window->content_view;
	const float page_width = picker->base.width, page_height = picker->pages.min_height;
	chrome_height = 0;
	view_set_needs_layout(content);
	view_layout(content);
	const View *bottom = content->last_child;
	chrome_height = bottom->y + bottom->height - picker->base.y + PADDING * 2 - page_height;
	window_set_content_min_size(window, MIN_PAGE_WIDTH + PADDING * 2, MIN_PAGE_HEIGHT + chrome_height);
	window_set_content_max_size(window, MAX_WIDTH, MAX_HEIGHT);
	window_set_content_size(window, page_width + PADDING * 2, page_height + chrome_height);
	view_set_needs_display(content); // 可能正在显示
	view_set_needs_display(current);
	window_order_front(window);
	return true;
}

void color_panel_close(void) {
	if (window) window_close(window);
}

bool color_panel_is_shown(void) {
	return window && window_is_visible(window);
}

void *color_panel_get_context(void) {
	return client.context;
}

void color_panel_set_color(SDL_Color color) {
	if (!picker) return;
	color_picker_set_color(picker, color);
	view_set_needs_display(current);
}

void color_panel_end(const void *context) {
	if (context && client.context == context) client = (ColorPanelClient){0};
}
