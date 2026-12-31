#include "control_demo.h"

enum { SLOWDOWN = 10 };

typedef struct ControlPage {
	const char *name;
	char *title, *action, *expected;
	void (*create)(View *panel); // 依次为浅色和深色的面板各调用一次
	bool animates;               // 下面显示“慢放”
} ControlPage;

static struct {
	TableView *list;
	View *detail; // 右边的全部内容，换组件时重新创建
	Label *info;  // 说明刚才的操作
	char info_text[96];
	int changes;
	bool slow;
	Uint64 real_time, shown_time;
} demo;

static void update_info(void) {
	view_set_needs_layout(&demo.info->base);
}

// MARK: ---排列---
static Label *add_text(View *parent, char *text, float size, FontWeight weight, SDL_Color color) {
	Label *label = label_create(text);
	label_set_font(label, size, weight);
	label->text_color = color;
	view_add_subview(parent, &label->base);
	return label;
}

static View *add_stack(View *parent, enum Axis axis, float spacing) {
	View *stack = view_create();
	stack->axis = axis;
	stack->spacing = spacing;
	view_add_subview(parent, stack);
	return stack;
}

static const struct { char *title; ControlSize size; } sizes[] = {
	{"大", CONTROL_SIZE_LARGE}, {"标准", CONTROL_SIZE_REGULAR}, {"小", CONTROL_SIZE_SMALL}, {"最小", CONTROL_SIZE_MINI}
};

// MARK: ---复选框---
// 第一项控制下面几项，它的 userdata 为放置下面几项的视图。
static void SDLCALL change_all(Button *button) {
	const View *parts = button->userdata;
	for (View *view = parts->first_child; view; view = view->next_sibling) button_set_state(TO_VIEW(view, Button), button->state);
}

static void SDLCALL change_part(Button *button) {
	int count = 0, total = 0;
	for (View *view = button->base.parent->first_child; view; view = view->next_sibling, total++) count += TO_VIEW(view, Button)->state == CONTROL_STATE_ON;
	button_set_state(button->userdata, count == 0 ? CONTROL_STATE_OFF : count == total ? CONTROL_STATE_ON : CONTROL_STATE_MIXED);
}

static Button *add_check_box(View *parent, char *title, ControlState state) {
	Button *button = button_create_checkbox(title);
	button_set_state(button, state);
	view_add_subview(parent, &button->base);
	return button;
}

static void create_check_boxes(View *panel) {
	static char *const names[] = {"消息", "邮件", "日历"};
	View *group = add_stack(panel, AXIS_VERTICAL, 8);
	Button *all = add_check_box(group, "全部通知", CONTROL_STATE_MIXED);
	View *parts = add_stack(group, AXIS_VERTICAL, 8);
	parts->padding.left = 22;
	all->on_click = change_all;
	all->userdata = parts;
	for (int i = 0; i < 3; i++) {
		Button *part = add_check_box(parts, names[i], i < 2 ? CONTROL_STATE_ON : CONTROL_STATE_OFF);
		part->on_click = change_part;
		part->userdata = all;
	}
	group = add_stack(panel, AXIS_VERTICAL, 8);
	add_check_box(group, "不可用，已经选中", CONTROL_STATE_ON)->enabled = false;
	add_check_box(group, "不可用，没有选中", CONTROL_STATE_OFF)->enabled = false;
	group = add_stack(panel, AXIS_VERTICAL, 8);
	for (size_t i = 0; i < SDL_arraysize(sizes); i++) button_set_control_size(add_check_box(group, sizes[i].title, CONTROL_STATE_ON), sizes[i].size);
}

// MARK: ---单选按钮---
static void SDLCALL choose_theme(Button *button) {
	SDL_snprintf(demo.info_text, sizeof demo.info_text, "外观选中了“%s”", button->label.text);
	update_info();
}

static void SDLCALL choose_speed(Button *button) {
	SDL_snprintf(demo.info_text, sizeof demo.info_text, "速度选中了“%s”", button->label.text);
	update_info();
}

static Button *add_radio(View *parent, char *title, bool selected, void (SDLCALL *on_click)(Button *button)) {
	Button *button = button_create_radio(title);
	button->on_click = on_click;
	view_add_subview(parent, &button->base);
	button_set_state(button, selected ? CONTROL_STATE_ON : CONTROL_STATE_OFF);
	return button;
}

static void create_radios(View *panel) {
	View *group = add_stack(panel, AXIS_VERTICAL, 8);
	add_text(group, "外观", 11, FONT_WEIGHT_REGULAR, COLOR_SECONDARY_LABEL);
	add_radio(group, "自动", true, choose_theme);
	add_radio(group, "浅色", false, choose_theme);
	add_radio(group, "深色", false, choose_theme);
	group = add_stack(panel, AXIS_VERTICAL, 8);
	add_text(group, "速度", 11, FONT_WEIGHT_REGULAR, COLOR_SECONDARY_LABEL);
	add_radio(group, "慢", false, choose_speed);
	add_radio(group, "快", true, choose_speed);
	group = add_stack(panel, AXIS_VERTICAL, 8);
	add_radio(group, "不可用，已经选中", true, NULL)->enabled = false;
	add_radio(group, "不可用，没有选中", false, NULL)->enabled = false;
	group = add_stack(panel, AXIS_VERTICAL, 8);
	for (size_t i = 0; i < SDL_arraysize(sizes); i++) button_set_control_size(add_radio(group, sizes[i].title, true, NULL), sizes[i].size);
}

// MARK: ---开关---
static void SDLCALL count_change(Switch *control) {
	SDL_snprintf(demo.info_text, sizeof demo.info_text, "已经%s，一共改变 %d 次", control->state == CONTROL_STATE_ON ? "打开" : "关闭", ++demo.changes);
	update_info();
}

static void add_switch(View *panel, char *title, ControlSize size, ControlState state, bool enabled) {
	View *row = add_stack(panel, AXIS_HORIZONTAL, 0), *left = add_stack(row, AXIS_HORIZONTAL, 0);
	row->alignment_y = 0.5f;
	row->sizing_rule_horizontal = left->sizing_rule_horizontal = SIZING_RULE_GROW;
	add_text(left, title, 13, FONT_WEIGHT_REGULAR, enabled ? COLOR_LABEL : COLOR_TERTIARY_LABEL);
	Switch *control = switch_create();
	switch_set_control_size(control, size);
	switch_set_state(control, state);
	control->enabled = enabled;
	control->on_change = count_change;
	view_add_subview(row, &control->base);
}

static void create_switches(View *panel) {
	for (size_t i = 0; i < SDL_arraysize(sizes); i++) add_switch(panel, sizes[i].title, sizes[i].size, i % 2 ? CONTROL_STATE_ON : CONTROL_STATE_OFF, true);
	add_switch(panel, "不可用，已经打开", CONTROL_SIZE_REGULAR, CONTROL_STATE_ON, false);
	add_switch(panel, "不可用，已经关闭", CONTROL_SIZE_REGULAR, CONTROL_STATE_OFF, false);
}

// MARK: ---组件---
static const ControlPage pages[] = {
	{"checkbox", "复选框", "操作：点“全部通知”，再单独点下面三项，点标题也可以。按住不放，移到外面松开。再切换到别的应用。",
		"应看到：只选一部分时第一项为横线。立即切换，没有动画。移到外面松开不改变。切换到别的应用后变成灰色。", create_check_boxes},
	{"radio", "单选按钮", "操作：在每一组里点不同的选项，再点已经选中的一项。",
		"应看到：每一组始终只有一个选中，另一组不受影响。再点已经选中的不会取消。", create_radios},
	{"switch", "开关", "操作：点一下，再按住不放。按住向另一边拖，再拖回来。看不清时打开“慢放”。",
		"应看到：按住时滑块变大并变成玻璃，透出下面的轨道。拖过一半时弹到另一边，拖回来再弹回，松开后变回白色。", create_switches, .animates = true}
};

static void SDLCALL toggle_slow(Button *button) {
	demo.slow = button->state == CONTROL_STATE_ON;
}

static void show_page(const ControlPage *page) {
	View *detail = demo.detail;
	while (detail->first_child) view_destroy(detail->first_child);
	demo.changes = 0;
	add_text(detail, page->title, 20, FONT_WEIGHT_BOLD, COLOR_LABEL);
	const SDL_Color green = color_create_dynamic((SDL_Color){0, 110, 60, 255}, (SDL_Color){100, 215, 150, 255});
	add_text(detail, page->action, 13, FONT_WEIGHT_REGULAR, COLOR_LABEL)->base.sizing_rule_horizontal = SIZING_RULE_GROW;
	add_text(detail, page->expected, 13, FONT_WEIGHT_REGULAR, green)->base.sizing_rule_horizontal = SIZING_RULE_GROW;
	View *row = add_stack(detail, AXIS_HORIZONTAL, 12);
	row->sizing_rule_horizontal = SIZING_RULE_GROW;
	for (int i = 0; i < 2; i++) {
		View *panel = add_stack(row, AXIS_VERTICAL, 20);
		panel->appearance = i ? APPEARANCE_DARK : APPEARANCE_LIGHT;
		panel->background = background_color(COLOR_WINDOW_BACKGROUND);
		panel->border = (Border){.width = 1, .color = COLOR_SEPARATOR};
		panel->corner_radius = (CornerRadii){12, 12, 12, 12};
		panel->padding = (EdgeInset){20, 20, 20, 20};
		panel->sizing_rule_horizontal = SIZING_RULE_GROW;
		page->create(panel);
	}
	SDL_strlcpy(demo.info_text, "还没有操作", sizeof demo.info_text);
	demo.info = add_text(detail, demo.info_text, 13, FONT_WEIGHT_REGULAR, COLOR_SECONDARY_LABEL);
	demo.slow = false;
	if (page->animates) add_check_box(detail, "慢放 10 倍", CONTROL_STATE_OFF)->on_click = toggle_slow;
	view_set_needs_layout(detail);
}

// MARK: ---左边的列表---
static int SDLCALL get_row_count(TableView *table) {
	(void)table;
	return (int)SDL_arraysize(pages);
}

static View *SDLCALL get_cell(TableView *table, int row) {
	View *cell = table_view_dequeue(table, "component");
	if (!cell) {
		cell = view_create();
		cell->axis = AXIS_HORIZONTAL;
		cell->alignment_y = 0.5f;
		cell->padding = (EdgeInset){.left = 8, .right = 8};
		add_text(cell, NULL, 13, FONT_WEIGHT_REGULAR, COLOR_LABEL);
	}
	TO_VIEW(cell->first_child, Label)->text = pages[row].title;
	return cell;
}

static void SDLCALL select_row(TableView *table, int row) {
	(void)table;
	show_page(&pages[row]);
}

static bool open_window(const char *name) {
	Window *window = window_create("组件", 680, 600, WINDOW_STYLE_TITLED | WINDOW_STYLE_RESIZABLE);
	if (!window) return false;
	window_set_content_min_size(window, 620, 560);
	View *content = window->content_view;
	content->axis = AXIS_HORIZONTAL;
	TableView *list = demo.list = table_view_create();
	list->row_count = get_row_count;
	list->cell_for_row = get_cell;
	list->on_select = select_row;
	list->row_height = 32;
	list->base.background = background_color(COLOR_UNDER_PAGE_BACKGROUND);
	list->base.padding = (EdgeInset){10, 10, 10, 10};
	list->selected_color = COLOR_QUATERNARY_LABEL;
	list->base.sizing_rule_horizontal = SIZING_RULE_FIXED;
	list->base.width = 140;
	list->base.sizing_rule_vertical = SIZING_RULE_GROW;
	view_add_subview(content, &list->base);
	View *detail = demo.detail = add_stack(content, AXIS_VERTICAL, 12);
	detail->padding = (EdgeInset){20, 20, 20, 20};
	detail->sizing_rule_horizontal = detail->sizing_rule_vertical = SIZING_RULE_GROW;

	int page = 0;
	for (int i = 0; name && i < (int)SDL_arraysize(pages); i++) {
		if (SDL_strcmp(name, pages[i].name) == 0) page = i;
	}
	table_view_select(list, page);
	show_page(&pages[page]);
	window_make_key_and_order_front(window);
	return true;
}

// 慢放时，动画使用的时间走得更慢。关闭后直接回到现在的时间，正在播放的动画会立即结束。
static Uint64 get_shown_time(Uint64 now) {
	Uint64 passed = demo.real_time ? now - demo.real_time : 0;
	demo.shown_time = demo.slow ? demo.shown_time + passed / SLOWDOWN : now;
	demo.real_time = now;
	return demo.shown_time;
}

int control_demo_run(const char *name) {
	if (!SDL_Init(SDL_INIT_VIDEO) || !font_manager_init() || !open_window(name)) {
		SDL_Log("%s", SDL_GetError());
		return 1;
	}
	// 自己写主循环，才能改变动画使用的时间。一般使用 application_run。
	bool running = true;
	for (Uint64 next = 0; running && window_get_first();) {
		Uint64 now = get_shown_time(renderer_wait_frame(window_get_first()->renderer, next));
		SDL_Event event;
		while (SDL_PollEvent(&event)) {
			if (event.type == SDL_EVENT_QUIT) running = false;
			else application_send_event(&event);
		}
		next = VIEW_UPDATE_NEVER;
		application_update_windows(now, &next);
		if (next != VIEW_UPDATE_NEVER) next += demo.real_time - demo.shown_time;
	}
	while (window_get_first()) {
		window_close(window_get_first());
		window_release_closed();
	}
	font_manager_deinit();
	SDL_Quit();
	return 0;
}
