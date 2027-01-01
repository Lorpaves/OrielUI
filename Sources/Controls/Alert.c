#include "Alert.h"
#include "Button.h"
#include "Foundation/utils.h"
#include "Platform/SystemAlert.h"
#include "View/Application.h"
#include "View/ViewInternal.h"
#include <stdlib.h>

// 没有系统的提示框时自己画，以下从 macOS 27 的 NSAlert 的布局中读取。
#define PANEL_WIDTH 260.0f
#define BUTTON_MARGIN 16.0f
#define TEXT_MARGIN 20.0f // 文字到边缘的距离，也是上面的空白
#define TEXT_GAP 10.0f    // 标题、说明和复选框之间
#define SECTION_GAP 16.0f // 文字到按钮
#define STACK_GAP 6.0f    // 上下排列的按钮之间
#define ROW_GAP 8.0f      // 左右排列的按钮之间
#define BUTTON_HEIGHT 28.0f
#define TEXT_SIZE_POINTS 13.0f

enum { MAX_BUTTONS = 8 };

struct Alert {
	char *title, *message, *suppression;
	struct { char *title; AlertButtonRole role; } buttons[MAX_BUTTONS];
	int button_count;
	AlertStyle style;
	bool has_suppression, suppressed;

	// 以下在显示时使用。
	bool shown, closing;
	bool presented; // 已经显示出来，不再等待主循环
	SDL_Window *parent;
	Window *panel; // 自己画的
	int result;
	void (SDLCALL *completion)(Alert *alert, int button, void *context);
	void *context;
	void (SDLCALL *destroy_context)(void *context);
	int references;
};

// MARK: ---内容---
static char *copy(const char *text) {
	return text ? SDL_strdup(text) : NULL;
}

Alert *alert_create(const char *title, const char *message) {
	Alert *alert = calloc(1, sizeof *alert);
	if (!alert) return NULL;
	alert->references = 1;
	alert->title = copy(title ? title : "");
	alert->message = copy(message);
	if (alert->title && (alert->message || !message)) return alert;
	alert_release(alert);
	return NULL;
}

Alert *alert_retain(Alert *alert) {
	if (alert) alert->references++;
	return alert;
}

void alert_release(Alert *alert) {
	if (!alert || --alert->references) return;
	SDL_free(alert->title);
	SDL_free(alert->message);
	SDL_free(alert->suppression);
	for (int i = 0; i < alert->button_count; i++) SDL_free(alert->buttons[i].title);
	free(alert);
}

void alert_set_style(Alert *alert, AlertStyle style) {
	alert->style = style;
}

int alert_add_button(Alert *alert, const char *title, AlertButtonRole role) {
	char *copied = alert->button_count < MAX_BUTTONS && !alert->shown ? copy(title) : NULL;
	if (!copied) return -1;
	alert->buttons[alert->button_count].title = copied;
	alert->buttons[alert->button_count].role = role;
	return alert->button_count++;
}

void alert_set_shows_suppression(Alert *alert, const char *title) {
	SDL_free(alert->suppression);
	alert->suppression = copy(title);
	alert->has_suppression = true;
}

bool alert_is_suppressed(const Alert *alert) {
	return alert->suppressed;
}

bool alert_is_shown(const Alert *alert) {
	return alert && alert->shown;
}

// MARK: ---关闭---
static void SDLCALL deliver(void *context) {
	Alert *alert = context;
	void (SDLCALL *completion)(Alert *, int, void *) = alert->completion;
	void *value = alert->context;
	void (SDLCALL *destroy)(void *) = alert->destroy_context;
	alert->completion = NULL;
	alert->context = NULL;
	alert->destroy_context = NULL;
	alert->shown = alert->closing = alert->presented = false;
	if (completion) completion(alert, alert->result, value);
	if (destroy) destroy(value);
}

static void SDLCALL release_shown(void *context) {
	alert_release(context); // 显示时持有的一份
}

// 可能正在处理系统的事件，回到主循环再告诉应用。
static void finish(Alert *alert, int button) {
	alert->result = alert->closing ? ALERT_CLOSED : button;
	alert->panel = NULL;
	application_perform_on_main_thread(deliver, alert, release_shown);
}

static void finish_system(void *context, int button, bool suppressed) {
	Alert *alert = context;
	alert->suppressed = suppressed;
	finish(alert, button);
}

// MARK: ---自己画---
static void SDLCALL press_button(Button *button, void *context) {
	Window *panel = window_find(view_get_window(&button->base));
	Alert *alert = window_get_context(panel);
	const int index = (int)(intptr_t)context;
	if (!alert) { // 附在窗口上
		window_end_sheet(panel, index);
		return;
	}
	window_set_delegate(panel, NULL, NULL, NULL); // 不再调用 close_panel
	finish(alert, index);
	window_close(panel);
}

static void SDLCALL toggle_suppression(Button *button, void *context) {
	((Alert *)context)->suppressed = button_get_state(button) == CONTROL_STATE_ON;
}

static void SDLCALL end_panel(Window *sheet, int response, void *context) {
	(void)sheet;
	finish(context, response >= 0 ? response : ALERT_CLOSED);
}

static void SDLCALL close_panel(Window *window) {
	finish(window_get_context(window), ALERT_CLOSED);
}

static void add(View *parent, View *view) {
	view_add_subview(parent, view);
	view_release(view);
}

static void add_text(View *parent, const char *text, FontWeight weight) {
	Label *label = text && *text ? label_create(text) : NULL;
	if (!label) return;
	label_set_font(label, TEXT_SIZE_POINTS, weight);
	label_set_text_color(label, COLOR_LABEL);
	label_set_max_lines(label, 0);
	label->base.sizing_rule_horizontal = SIZING_RULE_GROW;
	add(parent, &label->base);
}

// 默认按钮：第一个不会造成损失的。只有一个时就是它。
static int get_default(const Alert *alert) {
	return alert->button_count == 1 || alert->buttons[0].role == ALERT_BUTTON_NORMAL ? 0 : -1;
}

static Button *create_button(const Alert *alert, int index) {
	Button *button = button_create(alert->buttons[index].title);
	if (!button) return NULL;
	button_set_control_size(button, CONTROL_SIZE_LARGE);
	button->base.sizing_rule_vertical = SIZING_RULE_FIXED;
	button->base.height = BUTTON_HEIGHT;
	if (index == get_default(alert)) button_set_shortcut(button, SDLK_RETURN);
	else if (alert->buttons[index].role == ALERT_BUTTON_CANCEL) button_set_shortcut(button, SDLK_ESCAPE);
	if (alert->buttons[index].role == ALERT_BUTTON_DESTRUCTIVE) label_set_text_color(&button->label, color_system(SYSTEM_COLOR_RED));
	button_set_action(button, press_button, (void *)(intptr_t)index, NULL);
	return button;
}

// 两个按钮放得下时左右排列，默认的在右边。其他时候从上往下，“取消”在最下面。
static void add_buttons(View *parent, const Alert *alert) {
	Button *buttons[MAX_BUTTONS];
	float widest = 0;
	for (int i = 0; i < alert->button_count; i++) {
		buttons[i] = create_button(alert, i);
		if (!buttons[i]) continue;
		view_fit_width(&buttons[i]->base);
		widest = SDL_max(widest, buttons[i]->base.width);
		buttons[i]->base.sizing_rule_horizontal = SIZING_RULE_GROW;
	}
	const bool in_row = alert->button_count == 2 && widest <= (PANEL_WIDTH - BUTTON_MARGIN * 2 - ROW_GAP) / 2;
	parent->axis = in_row ? AXIS_HORIZONTAL : AXIS_VERTICAL;
	parent->spacing = in_row ? ROW_GAP : STACK_GAP;
	for (int pass = 0; pass < 2; pass++) { // 先放其他的，再放“取消”
		for (int i = 0; i < alert->button_count; i++) {
			const int index = in_row ? alert->button_count - 1 - i : i;
			const bool last = !in_row && alert->buttons[index].role == ALERT_BUTTON_CANCEL;
			if (buttons[index] && last == (pass == 1)) add(parent, &buttons[index]->base);
		}
	}
}

static View *create_content(Alert *alert) {
	View *content = view_create(), *texts = view_create(), *buttons = view_create();
	if (!content || !texts || !buttons) {
		view_release(content);
		view_release(texts);
		view_release(buttons);
		return NULL;
	}
	content->sizing_rule_horizontal = SIZING_RULE_FIXED;
	content->width = PANEL_WIDTH;
	content->padding = (EdgeInset){TEXT_MARGIN, BUTTON_MARGIN, BUTTON_MARGIN, BUTTON_MARGIN};
	content->spacing = SECTION_GAP;
	texts->sizing_rule_horizontal = buttons->sizing_rule_horizontal = SIZING_RULE_GROW;
	texts->padding = (EdgeInset){0, 0, TEXT_MARGIN - BUTTON_MARGIN, TEXT_MARGIN - BUTTON_MARGIN};
	texts->spacing = TEXT_GAP;
	add_text(texts, alert->title, FONT_WEIGHT_BOLD);
	add_text(texts, alert->message, FONT_WEIGHT_REGULAR);
	Button *suppression = alert->has_suppression ? button_create_checkbox(alert->suppression ? alert->suppression : prefers_chinese() ? "不再询问" : "Don't ask again") : NULL;
	if (suppression) {
		button_set_action(suppression, toggle_suppression, alert, NULL);
		add(texts, &suppression->base);
	}
	add_buttons(buttons, alert);
	add(content, texts);
	add(content, buttons);
	return content;
}

static bool show_panel(Alert *alert, Window *window) {
	static const WindowDelegate delegate = {.will_close = close_panel};
	View *content = create_content(alert);
	Window *panel = content ? window_create(window ? NULL : alert->title, PANEL_WIDTH, PANEL_WIDTH, WINDOW_STYLE_TITLED) : NULL;
	if (!panel) {
		view_release(content);
		return false;
	}
	add(panel->content_view, content);
	view_layout(panel->content_view); // 得到内容的高度
	window_set_content_size(panel, PANEL_WIDTH, content->height);
	alert->panel = panel;
	if (window) {
		if (window_begin_sheet(window, panel, end_panel, alert, NULL)) return true;
		alert->panel = NULL;
		window_close(panel);
		return false;
	}
	window_set_delegate(panel, &delegate, alert, NULL);
	window_center(panel);
	window_make_key_and_order_front(panel);
	return true;
}

// MARK: ---显示---
// 窗口可能在等待时关闭了。已经有表单时找到最上面的一个。
static Window *find_parent(const Alert *alert) {
	Window *window = window_find(alert->parent);
	while (window && window_get_attached_sheet(window)) window = window_get_attached_sheet(window);
	return window;
}

static bool is_alive(SDL_Window *handle) {
	for (Window *window = window_get_first(); window; window = window_get_next(window)) if (window->handle == handle) return true;
	return false;
}

static void SDLCALL present(void *context) {
	Alert *alert = context;
	const bool alive = alert->parent && is_alive(alert->parent);
	if (alive) window_find(alert->parent)->expected_sheets--;
	if (alert->closing || (alert->parent && !alive)) {
		finish(alert, ALERT_CLOSED);
		return;
	}
	Window *window = alert->parent ? find_parent(alert) : NULL;
	alert->presented = true;
	SystemAlertButton buttons[MAX_BUTTONS];
	for (int i = 0; i < alert->button_count; i++) {
		buttons[i] = (SystemAlertButton){alert->buttons[i].title, alert->buttons[i].role == ALERT_BUTTON_CANCEL, alert->buttons[i].role == ALERT_BUTTON_DESTRUCTIVE};
	}
	const SystemAlert info = {
		.title = alert->title, .message = alert->message, .buttons = buttons, .button_count = alert->button_count,
		.suppression = !alert->has_suppression ? NULL : alert->suppression ? alert->suppression : "", .style = (SystemAlertStyle)alert->style,
		.tick = view_refresh_windows, .completion = finish_system, .context = alert
	};
	const char *hint = SDL_GetHint("ORIELUI_SYSTEM_ALERT"); // "0" 为自己画，用于查看其他系统上的样子
	if (!(hint && SDL_strcmp(hint, "0") == 0) && system_alert_show(window ? window->handle : NULL, &info)) return;
	if (!show_panel(alert, window)) finish(alert, ALERT_CLOSED);
}

bool alert_show(Alert *alert, Window *window, void (SDLCALL *completion)(Alert *alert, int button, void *context), void *context, void (SDLCALL *destroy_context)(void *context)) {
	if (!alert || alert->shown) return false;
	if (!alert->button_count) alert_add_button(alert, prefers_chinese() ? "好" : "OK", ALERT_BUTTON_NORMAL);
	alert->shown = true;
	alert->suppressed = alert->closing = alert->presented = false;
	alert->parent = window ? window->handle : NULL;
	alert->completion = completion;
	alert->context = context;
	alert->destroy_context = destroy_context;
	alert_retain(alert); // 直到 release_shown
	if (application_perform_on_main_thread(present, alert, NULL)) {
		if (window) window->expected_sheets++;
		return true;
	}
	alert->shown = false;
	alert->completion = NULL;
	alert_release(alert);
	return false;
}

void alert_close(Alert *alert) {
	if (!alert || !alert->shown || alert->closing) return;
	alert->closing = true;
	if (!alert->presented) return; // 还没有显示，回到主循环时结束
	if (alert->panel) window_close(alert->panel);
	else system_alert_close(alert);
}
