#include "window_demo.h"

static struct {
	void (SDLCALL *did_change)(void);
	int opened, clicks, chips;
	char text[48]; // 所有窗口显示同一段文字
	bool asks, ends_editing;
} demo = {.text = "全部窗口一共点了 0 次"};

static void note_change(void) {
	if (demo.did_change) demo.did_change();
}

// MARK: ---方块---
static void SDLCALL drag_chip(GestureRecognizer *pan) {
	static const DraggingSource source = {.within_application = DRAG_OPERATION_MOVE};
	if (pan->state == GESTURE_BEGAN) view_begin_dragging_session(pan->view, &(DraggingItem){.frame = {pan->view->x, pan->view->y, pan->view->width, pan->view->height}}, 1, &source);
}

static bool is_chip(const View *view) {
	return view && view->gestures && view->gestures->action == drag_chip;
}

static DragOperation SDLCALL enter_box(View *box, const DraggingInfo *info) {
	if (!is_chip(info->source) || info->source->parent == box) return DRAG_OPERATION_NONE;
	box->border.color = COLOR_ACCENT;
	return DRAG_OPERATION_MOVE;
}

static void SDLCALL leave_box(View *box, const DraggingInfo *info) {
	(void)info;
	box->border.color = COLOR_SEPARATOR;
}

// 视图可以直接移到另一个窗口中。
static bool SDLCALL drop_chip(View *box, const DraggingInfo *info) {
	view_add_subview(box, info->source);
	return true;
}

static void SDLCALL end_box(View *box, const DraggingInfo *info) {
	leave_box(box, info);
}

View *window_demo_create_box(void) {
	static const DraggingDestination destination = {.types = DRAG_TYPE_PRIVATE, .entered = enter_box, .exited = leave_box, .perform = drop_chip, .ended = end_box};
	static const ViewResponder responder = {.dragging_destination = &destination};
	View *box = view_create();
	box->responder = &responder;
	box->axis = AXIS_HORIZONTAL;
	box->spacing = 8;
	box->padding = (EdgeInset){10, 10, 10, 10};
	box->sizing_rule_horizontal = SIZING_RULE_GROW;
	box->sizing_rule_vertical = SIZING_RULE_FIXED;
	box->height = 60;
	box->corner_radius = (CornerRadii){12, 12, 12, 12};
	box->border = (Border){.width = 2, .color = COLOR_SEPARATOR};
	return box;
}

View *window_demo_create_chip(void) {
	static const SDL_Color colors[] = {{255, 95, 87, 255}, {255, 159, 10, 255}, {52, 199, 89, 255}, {10, 132, 255, 255}, {175, 82, 222, 255}};
	View *chip = view_create();
	chip->sizing_rule_horizontal = chip->sizing_rule_vertical = SIZING_RULE_FIXED;
	chip->width = chip->height = 40;
	chip->corner_radius = (CornerRadii){10, 10, 10, 10};
	chip->background = background_color(colors[demo.chips++ % (int)SDL_arraysize(colors)]);
	view_add_pan_gesture(chip, drag_chip);
	return chip;
}

// MARK: ---窗口---
typedef struct DemoWindow {
	Label *counter;
} DemoWindow;

static void SDLCALL release_demo_window(void *context) { SDL_free(context); }

static void SDLCALL count_click(Button *button, void *context) {
	(void)button;
	(void)context;
	SDL_snprintf(demo.text, sizeof demo.text, "全部窗口一共点了 %d 次", ++demo.clicks);
	for (Window *window = window_get_first(); window; window = window_get_next(window)) {
		DemoWindow *state = window_get_context(window);
		if (state) label_set_text(state->counter, demo.text);
	}
	note_change();
}

static void SDLCALL open_another(Button *button, void *context) {
	(void)button;
	(void)context;
	window_demo_open();
}

static void SDLCALL close_this(Button *button, void *context) {
	(void)context;
	window_close(window_find(view_get_window(&button->base)));
}

static void SDLCALL finish_asking(Alert *alert, int button, void *context) {
	(void)alert;
	if (button == 0) window_close(context); // 点取消，或者窗口已经关闭时不需要处理
}

static bool SDLCALL should_close(Window *window) {
	if (!demo.asks) return true;
	Alert *alert = alert_create("要关闭这个窗口吗？", "没有保存的内容会丢失。");
	if (!alert) return true;
	alert_add_button(alert, "关闭", ALERT_BUTTON_NORMAL);
	alert_add_button(alert, "取消", ALERT_BUTTON_CANCEL);
	alert_show(alert, window, finish_asking, window, NULL);
	alert_release(alert);
	return false;
}

static void SDLCALL will_close(Window *window) {
	(void)window;
	note_change();
}

static const WindowDelegate demo_delegate = {.should_close = should_close, .will_close = will_close};

Window *window_demo_open(void) {
	char title[32];
	SDL_snprintf(title, sizeof title, "窗口 %d", ++demo.opened);
	Window *window = window_create(title, 300, 230, WINDOW_STYLE_TITLED | WINDOW_STYLE_RESIZABLE);
	if (!window) {
		SDL_Log("Open window: %s", SDL_GetError());
		return NULL;
	}
	DemoWindow *state = SDL_calloc(1, sizeof *state);
	if (!state) {
		window_close(window);
		return NULL;
	}
	window_set_delegate(window, &demo_delegate, state, release_demo_window);
	window_set_content_min_size(window, 260, 230);
	window_set_ends_editing_on_click(window, demo.ends_editing);
	View *content = window->content_view, *row = view_create(), *box = window_demo_create_box();
	content->axis = AXIS_VERTICAL;
	content->padding = (EdgeInset){16, 16, 16, 16};
	content->spacing = 12;
	row->axis = AXIS_HORIZONTAL;
	row->spacing = 8;
	static char *const titles[] = {"点一下", "新建窗口", "关闭"};
	static void (SDLCALL *const actions[])(Button *, void *) = {count_click, open_another, close_this};
	for (int i = 0; i < 3; i++) {
		Button *button = button_create(titles[i]);
		button_set_action(button, actions[i], NULL, NULL);
		view_add_subview(row, &button->base);
		view_release(&button->base);
	}
	TextField *field = text_field_create("每个窗口各自输入");
	Label *label = state->counter = label_create(demo.text);
	label->text_color = COLOR_LABEL;
	view_add_subview(content, &label->base);
	view_release(&label->base);
	view_add_subview(content, row);
	view_release(row);
	view_add_subview(content, &field->base);
	view_release(&field->base);
	view_add_subview(content, box);
	view_release(box);
	for (int i = 0; i < 2; i++) {
		View *chip = window_demo_create_chip();
		view_add_subview(box, chip);
		view_release(chip);
	}
	window_make_key_and_order_front(window);
	note_change();
	return window;
}

void window_demo_reset(void (SDLCALL *did_change)(void)) {
	demo.did_change = NULL;
	window_close_all();
	demo.did_change = did_change;
	demo.opened = demo.clicks = demo.chips = 0;
	demo.asks = demo.ends_editing = false;
	SDL_strlcpy(demo.text, "全部窗口一共点了 0 次", sizeof demo.text);
}

int window_demo_get_clicks(void) {
	return demo.clicks;
}

void window_demo_set_asks(bool asks) {
	demo.asks = asks;
}

void window_demo_set_ends_editing(bool ends) {
	demo.ends_editing = ends;
	for (Window *window = window_get_first(); window; window = window_get_next(window)) window_set_ends_editing_on_click(window, ends);
}

// MARK: ---应用---
static void SDLCALL choose_new(MenuItem *item) {
	(void)item;
	window_demo_open();
}

static void SDLCALL launch(void *context) {
	(void)context;
	Menu *menu = menu_create(), *file = menu_create();
	menu_add_item(menu, "文件", NULL, 0)->submenu = file;
	menu_add_item(file, "新建窗口", choose_new, SDLK_N);
	menu_add_item(file, "关闭", window_perform_close, SDLK_W);
	menu_add_item(menu, "编辑", NULL, 0)->submenu = menu_create_edit_menu();
	menu_set_main_menu(menu);
	window_demo_open();
}

static bool SDLCALL reopen(bool has_visible_windows, void *context) {
	(void)context;
	if (!has_visible_windows) window_demo_open();
	return has_visible_windows;
}

static void SDLCALL terminate(void *context) {
	(void)context;
	menu_destroy(menu_get_main_menu());
}

int window_demo_run(void) {
	static const ApplicationDelegate delegate = {.did_finish_launching = launch, .should_handle_reopen = reopen, .will_terminate = terminate};
	return application_run(&delegate);
}
