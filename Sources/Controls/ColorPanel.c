#include "ColorPanel.h"
#include "ColorPicker.h"
#include "Foundation/utils.h"
#include "View/Window.h"

#define PADDING 20.0f // 与 NSColorPanel 相同

static Window *window; // 关闭后只是隐藏，可以再次显示
static ColorPicker *picker; // 由 window 持有
static ColorPanelClient client;

static void end_client(void) {
	const ColorPanelClient ended = client;
	client = (ColorPanelClient){0};
	if (ended.did_end) ended.did_end(ended.context);
}

static void SDLCALL change_color(ColorPicker *changed) {
	if (client.on_change) client.on_change(changed->color, client.context);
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
}

static bool create_window(void) {
	window = window_create(prefers_chinese() ? "颜色" : "Colors", 266, 340, WINDOW_STYLE_TITLED | WINDOW_STYLE_UTILITY);
	if (!window) return false;
	static const WindowDelegate delegate = {.will_close = will_close};
	window_set_delegate(window, &delegate, window, forget_window);
	window->released_when_closed = false;
	picker = color_picker_create();
	if (!picker) return false;
	picker->on_change = change_color;
	window->content_view->padding = (EdgeInset){PADDING, PADDING, PADDING, PADDING};
	view_add_subview(window->content_view, &picker->base);
	view_release(&picker->base);
	return true;
}

bool color_panel_show(const ColorPanelClient *next) {
	if ((!window || !picker) && !create_window()) return false;
	if (client.context != next->context) end_client();
	client = *next;
	color_picker_set_shows_alpha(picker, next->shows_alpha);
	color_picker_set_color(picker, next->color);
	if (view_layout_if_needed(window->content_view)) view_set_needs_display(window->content_view); // 可能正在显示
	window_set_content_size(window, picker->base.width + PADDING * 2, picker->base.height + PADDING * 2);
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
	if (picker) color_picker_set_color(picker, color);
}

void color_panel_end(const void *context) {
	if (context && client.context == context) client = (ColorPanelClient){0};
}
