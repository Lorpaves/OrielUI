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
	ProgressIndicator *indicators[2][4]; // 浅色和深色面板中显示同一个进度的几个
	int panel_count;
	bool slow, closed; // closed 为主窗口已经关闭
	Uint64 real_time, shown_time;
} demo;

static void update_info(void) {
	label_set_text(demo.info, demo.info_text);
}

// MARK: ---排列---
static Label *add_text(View *parent, char *text, float size, FontWeight weight, SDL_Color color) {
	Label *label = label_create(text);
	label_set_font(label, size, weight);
	label->text_color = color;
	view_add_subview(parent, &label->base);
	view_release(&label->base);
	return label;
}

static View *add_stack(View *parent, enum Axis axis, float spacing) {
	View *stack = view_create();
	stack->axis = axis;
	stack->spacing = spacing;
	view_add_subview(parent, stack);
	view_release(stack);
	return stack;
}

static const struct { char *title; ControlSize size; } sizes[] = {
	{"大", CONTROL_SIZE_LARGE}, {"标准", CONTROL_SIZE_REGULAR}, {"小", CONTROL_SIZE_SMALL}, {"最小", CONTROL_SIZE_MINI}
};

// MARK: ---图标---
typedef enum IconName { ICON_SHARE, ICON_STAR, ICON_LIST, ICON_GRID, ICON_CHART, ICON_LEFT, ICON_RIGHT, ICON_PLUS, ICON_TRASH, ICON_NEXT, ICON_COUNT } IconName;

// 线条图标，大小为 16×16。
static View *create_icon(IconName name) {
	static const char *const data[ICON_COUNT] = {
		[ICON_SHARE] = "M8 10V1.8M5.2 4.4L8 1.6L10.8 4.4M5 6.5H3.4V14.2H12.6V6.5H11", [ICON_STAR] = "M8 1.9L9.9 5.8L14.2 6.4L11.1 9.4L11.8 13.7L8 11.7L4.2 13.7L4.9 9.4L1.8 6.4L6.1 5.8Z",
		[ICON_LIST] = "M5.5 4H14.1M5.5 8H14.1M5.5 12H14.1M2 4H2.1M2 8H2.1M2 12H2.1", [ICON_GRID] = "M2.2 2.2H6.6V6.6H2.2ZM9.4 2.2H13.8V6.6H9.4ZM2.2 9.4H6.6V13.8H2.2ZM9.4 9.4H13.8V13.8H9.4Z",
		[ICON_CHART] = "M2.5 13.8V8.6M6.2 13.8V2.4M9.8 13.8V6M13.5 13.8V10.8", [ICON_LEFT] = "M10 3L5 8L10 13", [ICON_RIGHT] = "M6 3L11 8L6 13", [ICON_PLUS] = "M8 3V13M3 8H13",
		[ICON_TRASH] = "M2.6 4H13.4M6 4V2.4H10V4M4 4L4.6 13.6H11.4L12 4M6.6 6.6V11.2M9.4 6.6V11.2", [ICON_NEXT] = "M3 8H12.4M9 4.4L12.6 8L9 11.6"
	};
	static Path *paths[ICON_COUNT]; // 一直保留
	if (!paths[name]) paths[name] = path_create_svg(data[name]);
	Shape *icon = shape_create(paths[name]);
	icon->view_box = (SDL_FRect){0, 0, 16, 16};
	icon->fill_color.a = 0;
	icon->stroke_color = COLOR_LABEL;
	icon->stroke = (StrokeStyle){.width = 1.4f, .cap = LINE_CAP_ROUND, .join = LINE_JOIN_ROUND, .trim_end = 1};
	return &icon->base;
}

// MARK: ---复选框---
// 第一项控制下面几项，它的动作上下文为放置下面几项的视图。
static void SDLCALL change_all(Button *button, void *context) {
	const View *parts = context;
	for (View *view = parts->first_child; view; view = view->next_sibling) button_set_state(TO_VIEW(view, Button), button_get_state(button));
}

static void SDLCALL change_part(Button *button, void *context) {
	int count = 0, total = 0;
	for (View *view = button->base.parent->first_child; view; view = view->next_sibling, total++) count += button_get_state(TO_VIEW(view, Button)) == CONTROL_STATE_ON;
	button_set_state(context, count == 0 ? CONTROL_STATE_OFF : count == total ? CONTROL_STATE_ON : CONTROL_STATE_MIXED);
}

static Button *add_check_box(View *parent, char *title, ControlState state) {
	Button *button = button_create_checkbox(title);
	button_set_state(button, state);
	view_add_subview(parent, &button->base);
	view_release(&button->base);
	return button;
}

static void create_check_boxes(View *panel) {
	static char *const names[] = {"消息", "邮件", "日历"};
	View *group = add_stack(panel, AXIS_VERTICAL, 8);
	Button *all = add_check_box(group, "全部通知", CONTROL_STATE_MIXED);
	View *parts = add_stack(group, AXIS_VERTICAL, 8);
	parts->padding.left = 22;
	button_set_action(all, change_all, parts, NULL);
	for (int i = 0; i < 3; i++) {
		Button *part = add_check_box(parts, names[i], i < 2 ? CONTROL_STATE_ON : CONTROL_STATE_OFF);
		button_set_action(part, change_part, all, NULL);
	}
	group = add_stack(panel, AXIS_VERTICAL, 8);
	button_set_enabled(add_check_box(group, "不可用，已经选中", CONTROL_STATE_ON), false);
	button_set_enabled(add_check_box(group, "不可用，没有选中", CONTROL_STATE_OFF), false);
	group = add_stack(panel, AXIS_VERTICAL, 8);
	for (size_t i = 0; i < SDL_arraysize(sizes); i++) button_set_control_size(add_check_box(group, sizes[i].title, CONTROL_STATE_ON), sizes[i].size);
}

// MARK: ---单选按钮---
static void SDLCALL choose_theme(Button *button, void *context) {
	(void)context;
	SDL_snprintf(demo.info_text, sizeof demo.info_text, "外观选中了“%s”", button_get_title(button));
	update_info();
}

static void SDLCALL choose_speed(Button *button, void *context) {
	(void)context;
	SDL_snprintf(demo.info_text, sizeof demo.info_text, "速度选中了“%s”", button_get_title(button));
	update_info();
}

static Button *add_radio(View *parent, char *title, bool selected, const void *group, void (SDLCALL *action)(Button *, void *)) {
	Button *button = button_create_radio(title);
	button_set_radio_group(button, group);
	button_set_action(button, action, NULL, NULL);
	view_add_subview(parent, &button->base);
	view_release(&button->base);
	button_set_state(button, selected ? CONTROL_STATE_ON : CONTROL_STATE_OFF);
	return button;
}

static void create_radios(View *panel) {
	View *group = add_stack(panel, AXIS_VERTICAL, 8);
	add_text(group, "外观", 11, FONT_WEIGHT_REGULAR, COLOR_SECONDARY_LABEL);
	add_radio(group, "自动", true, group, choose_theme);
	add_radio(group, "浅色", false, group, choose_theme);
	add_radio(group, "深色", false, group, choose_theme);
	group = add_stack(panel, AXIS_VERTICAL, 8);
	add_text(group, "速度", 11, FONT_WEIGHT_REGULAR, COLOR_SECONDARY_LABEL);
	add_radio(group, "慢", false, group, choose_speed);
	add_radio(group, "快", true, group, choose_speed);
	group = add_stack(panel, AXIS_VERTICAL, 8);
	button_set_enabled(add_radio(group, "不可用，已经选中", true, NULL, NULL), false);
	button_set_enabled(add_radio(group, "不可用，没有选中", false, NULL, NULL), false);
	group = add_stack(panel, AXIS_VERTICAL, 8);
	for (size_t i = 0; i < SDL_arraysize(sizes); i++) button_set_control_size(add_radio(group, sizes[i].title, true, NULL, NULL), sizes[i].size);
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
	view_release(&control->base);
}

static void create_switches(View *panel) {
	for (size_t i = 0; i < SDL_arraysize(sizes); i++) add_switch(panel, sizes[i].title, sizes[i].size, i % 2 ? CONTROL_STATE_ON : CONTROL_STATE_OFF, true);
	add_switch(panel, "不可用，已经打开", CONTROL_SIZE_REGULAR, CONTROL_STATE_ON, false);
	add_switch(panel, "不可用，已经关闭", CONTROL_SIZE_REGULAR, CONTROL_STATE_OFF, false);
}

// MARK: ---滑块---
static const char *get_value_text(const Slider *slider, char text[24]) {
	static const char *const names[] = {"最小", "较小", "标准", "较大", "最大"};
	double value = slider->value;
	if (slider->allows_tick_mark_values_only) SDL_strlcpy(text, names[SDL_lround(value * 4)], 24);
	else if (slider->min_value < 0) SDL_snprintf(text, 24, value == 0 ? "居中" : "%s %d", value < 0 ? "左" : "右", (int)SDL_lround(SDL_fabs(value)));
	else SDL_snprintf(text, 24, "%d%%", (int)SDL_lround(value * 100));
	return text;
}

static void SDLCALL show_value(Slider *slider) {
	Label *label = slider->userdata;
	char text[24];
	label_set_text(label, get_value_text(slider, text));
}

// 名称、内容和数值排成一行，名称和数值的宽度固定。
static View *add_row(View *parent, char *title, bool enabled) {
	View *row = add_stack(parent, AXIS_HORIZONTAL, 10);
	row->alignment_y = 0.5f;
	row->sizing_rule_horizontal = SIZING_RULE_GROW;
	Label *label = add_text(row, title, 13, FONT_WEIGHT_REGULAR, enabled ? COLOR_LABEL : COLOR_TERTIARY_LABEL);
	label->base.sizing_rule_horizontal = SIZING_RULE_FIXED;
	label->base.width = 54;
	return row;
}

static Label *add_value(View *row, char *text) {
	Label *label = add_text(row, text, 13, FONT_WEIGHT_REGULAR, COLOR_SECONDARY_LABEL);
	label->base.sizing_rule_horizontal = SIZING_RULE_FIXED;
	label->base.width = 36;
	return label;
}

static Slider *add_slider(View *parent, char *title, double value, bool enabled) {
	View *row = add_row(parent, title, enabled);
	Slider *slider = slider_create();
	slider->enabled = enabled;
	slider_set_value(slider, value);
	view_add_subview(row, &slider->base);
	view_release(&slider->base);
	return slider;
}

static void show_slider_value(Slider *slider) {
	slider->userdata = add_value(slider->base.parent, NULL);
	slider->on_change = show_value;
	show_value(slider);
}

static void create_sliders(View *panel) {
	View *group = add_stack(panel, AXIS_VERTICAL, 12);
	group->sizing_rule_horizontal = SIZING_RULE_GROW;
	show_slider_value(add_slider(group, "音量", 0.6, true));
	Slider *slider = add_slider(group, "大小", 0.5, true);
	slider->tick_mark_count = 5;
	slider->allows_tick_mark_values_only = true;
	show_slider_value(slider);
	slider = add_slider(group, "平衡", 0, true);
	slider->min_value = -50;
	slider->max_value = 50;
	slider->neutral_value = 0;
	slider_set_value(slider, 20);
	show_slider_value(slider);
	show_slider_value(add_slider(group, "不可用", 0.4, false));

	group = add_stack(panel, AXIS_VERTICAL, 10);
	group->sizing_rule_horizontal = SIZING_RULE_GROW;
	for (size_t i = 0; i < SDL_arraysize(sizes); i++) {
		slider = add_slider(group, sizes[i].title, 0.5, true);
		slider_set_control_size(slider, sizes[i].size);
		Slider *ticked = slider_create();
		slider_set_control_size(ticked, sizes[i].size);
		slider_set_value(ticked, 0.5);
		ticked->tick_mark_count = 5;
		view_add_subview(slider->base.parent, &ticked->base);
		view_release(&ticked->base);
	}
	View *row = add_stack(panel, AXIS_HORIZONTAL, 24);
	for (int i = 0; i < 4; i++) {
		slider = slider_create();
		slider_set_vertical(slider, true);
		slider_set_value(slider, 0.3 + i * 0.2);
		slider->base.sizing_rule_vertical = SIZING_RULE_FIXED;
		slider->base.height = 90;
		if (i == 3) slider->tick_mark_count = 5;
		view_add_subview(row, &slider->base);
		view_release(&slider->base);
	}
}

// MARK: ---进度条---
static void SDLCALL advance(Button *button, void *context) {
	(void)button;
	(void)context;
	double value = demo.indicators[0][0]->value;
	value = value >= 100 ? 0 : value + 10;
	SDL_snprintf(demo.info_text, sizeof demo.info_text, "%d%%", (int)value);
	for (int i = 0; i < 2; i++) {
		for (int k = 0; k < 4; k++) progress_indicator_set_value(demo.indicators[i][k], value);
	}
	update_info();
}

static void SDLCALL toggle_spinners(Button *button, void *context) {
	(void)context;
	for (View *view = button->base.next_sibling; view; view = view->next_sibling) {
		ProgressIndicator *indicator = TO_VIEW(view, ProgressIndicator);
		if (button_get_state(button) == CONTROL_STATE_ON) progress_indicator_start_animation(indicator);
		else progress_indicator_stop_animation(indicator);
	}
}

static ProgressIndicator *add_indicator(View *parent, ProgressIndicatorStyle style, ControlSize size, bool indeterminate) {
	ProgressIndicator *indicator = progress_indicator_create(style);
	progress_indicator_set_control_size(indicator, size);
	progress_indicator_set_indeterminate(indicator, indeterminate);
	if (indeterminate) progress_indicator_start_animation(indicator);
	else progress_indicator_set_value(indicator, 40);
	view_add_subview(parent, &indicator->base);
	view_release(&indicator->base);
	return indicator;
}

static void create_indicators(View *panel) {
	ProgressIndicator **shown = demo.indicators[demo.panel_count++ % 2];
	for (int i = 0; i < 2; i++) shown[i] = add_indicator(add_row(panel, i ? "小" : "进度条", true), PROGRESS_INDICATOR_STYLE_BAR, i ? CONTROL_SIZE_SMALL : CONTROL_SIZE_REGULAR, false);
	for (int i = 0; i < 2; i++) add_indicator(add_row(panel, i ? "小" : "不确定", true), PROGRESS_INDICATOR_STYLE_BAR, i ? CONTROL_SIZE_SMALL : CONTROL_SIZE_REGULAR, true);
	View *row = add_row(panel, "圆环", true);
	for (int i = 0; i < 2; i++) shown[i + 2] = add_indicator(row, PROGRESS_INDICATOR_STYLE_SPINNING, i ? CONTROL_SIZE_SMALL : CONTROL_SIZE_REGULAR, false);
	row = add_stack(panel, AXIS_HORIZONTAL, 16);
	row->alignment_y = 0.5f;
	button_set_action(add_check_box(row, "转圈", CONTROL_STATE_ON), toggle_spinners, NULL, NULL);
	static const ControlSize spinners[] = {CONTROL_SIZE_REGULAR, CONTROL_SIZE_SMALL, CONTROL_SIZE_MINI, CONTROL_SIZE_REGULAR};
	for (int i = 0; i < 4; i++) add_indicator(row, PROGRESS_INDICATOR_STYLE_SPINNING, spinners[i], true)->displayed_when_stopped = i < 3;
	Button *button = button_create("加 10%");
	button_set_action(button, advance, NULL, NULL);
	view_add_subview(panel, &button->base);
	view_release(&button->base);
}

// MARK: ---按钮---
static void SDLCALL count_click(Button *button, void *context) {
	(void)context;
	const char *title = button_get_title(button) ? button_get_title(button) : "图标";
	const char *state = button_get_type(button) != BUTTON_TYPE_PUSH_ON_PUSH_OFF ? "" : button_get_state(button) == CONTROL_STATE_ON ? "，现在按下" : "，现在恢复";
	SDL_snprintf(demo.info_text, sizeof demo.info_text, "点了“%s”%s，一共 %d 次", title, state, ++demo.changes);
	update_info();
}

static Button *add_button(View *parent, char *title, int icon, ImagePosition position) {
	Button *button = button_create(title);
	if (icon >= 0) {
		View *image = create_icon((IconName)icon);
		button_set_image(button, image, position);
		view_release(image);
	}
	button_set_action(button, count_click, NULL, NULL);
	view_add_subview(parent, &button->base);
	view_release(&button->base);
	return button;
}

static View *add_button_row(View *panel) {
	View *row = add_stack(panel, AXIS_HORIZONTAL, 8);
	row->alignment_y = 0.5f;
	return row;
}

static void create_buttons(View *panel) {
	panel->spacing = 14;
	View *row = add_button_row(panel);
	add_button(row, "取消", -1, 0);
	add_button(row, "保存", -1, 0)->shortcut = SDLK_RETURN;
	button_set_enabled(add_button(row, "不可用", -1, 0), false);
	row = add_button_row(panel);
	add_button(row, "分享", ICON_SHARE, IMAGE_POSITION_LEADING);
	add_button(row, "下一步", ICON_NEXT, IMAGE_POSITION_TRAILING);
	add_button(row, "添加", ICON_PLUS, IMAGE_POSITION_ONLY);
	row = add_button_row(panel);
	button_set_type(add_button(row, "粗体", -1, 0), BUTTON_TYPE_PUSH_ON_PUSH_OFF);
	Button *button = add_button(row, "收藏", ICON_STAR, IMAGE_POSITION_ONLY);
	button_set_type(button, BUTTON_TYPE_PUSH_ON_PUSH_OFF);
	button_set_state(button, CONTROL_STATE_ON);
	button = add_button(row, "不可用", ICON_STAR, IMAGE_POSITION_LEADING);
	button_set_type(button, BUTTON_TYPE_PUSH_ON_PUSH_OFF);
	button_set_state(button, CONTROL_STATE_ON);
	button_set_enabled(button, false);
	row = add_button_row(panel);
	row->spacing = 16;
	static const IconName plain[] = {ICON_SHARE, ICON_STAR, ICON_TRASH, ICON_TRASH};
	for (int i = 0; i < 4; i++) {
		button = add_button(row, "没有底色", plain[i], IMAGE_POSITION_ONLY);
		button_set_bordered(button, false);
		button_set_enabled(button, i < 3);
	}
	static const struct { char *title; ControlSize size; } all[] = {
		{"特大", CONTROL_SIZE_EXTRA_LARGE}, {"大", CONTROL_SIZE_LARGE}, {"标准", CONTROL_SIZE_REGULAR}, {"小", CONTROL_SIZE_SMALL}, {"最小", CONTROL_SIZE_MINI}
	};
	for (size_t i = 0; i < SDL_arraysize(all); i++) {
		row = add_button_row(panel);
		button_set_control_size(add_button(row, all[i].title, -1, 0), all[i].size);
		button_set_control_size(add_button(row, all[i].title, ICON_STAR, IMAGE_POSITION_LEADING), all[i].size);
		button_set_control_size(add_button(row, all[i].title, ICON_STAR, IMAGE_POSITION_ONLY), all[i].size);
	}
}

// MARK: ---下拉选择---
static void SDLCALL show_choice(PopUpButton *button) {
	SDL_snprintf(demo.info_text, sizeof demo.info_text, "%s“%s”", button->pulls_down ? "执行了" : "选中了", menu_item_get_title(button->selected_item));
	update_info();
}

static PopUpButton *add_pop_up(View *parent, bool pulls_down, ControlSize size) {
	static char *const choices[] = {"标准", "较大", "非常大的字号"}, *const actions[] = {"拷贝", "重命名", "删除"};
	PopUpButton *button = pop_up_button_create(pulls_down);
	for (int i = 0; i < 3; i++) {
		if (pulls_down && i == 2) menu_add_separator(button->menu);
		pop_up_button_add_item(button, pulls_down ? actions[i] : choices[i]);
	}
	if (pulls_down) pop_up_button_set_title(button, "操作");
	pop_up_button_set_control_size(button, size);
	button->on_change = show_choice;
	view_add_subview(parent, &button->base);
	view_release(&button->base);
	return button;
}

static void create_pop_ups(View *panel) {
	static const struct { char *title; ControlSize size; } all[] = {
		{"标准", CONTROL_SIZE_REGULAR}, {"特大", CONTROL_SIZE_EXTRA_LARGE}, {"大", CONTROL_SIZE_LARGE}, {"小", CONTROL_SIZE_SMALL}, {"最小", CONTROL_SIZE_MINI}
	};
	panel->spacing = 14;
	View *row = add_row(panel, "不可用", false);
	add_pop_up(row, false, CONTROL_SIZE_REGULAR)->enabled = false;
	for (size_t i = 0; i < SDL_arraysize(all); i++) {
		row = add_row(panel, all[i].title, true);
		pop_up_button_select_index(add_pop_up(row, false, all[i].size), (int)i % 3);
	}
	for (size_t i = 0; i < SDL_arraysize(all); i += 2) {
		row = add_button_row(panel); // 每行放两个
		for (size_t k = i; k < i + 2 && k < SDL_arraysize(all); k++) add_pop_up(row, true, all[k].size);
	}
}

// MARK: ---分段选择---
static void SDLCALL show_segment(SegmentedControl *control, int segment) {
	bool selected = segmented_control_is_selected(control, segment);
	SDL_snprintf(demo.info_text, sizeof demo.info_text, "第 %d 段%s，一共点了 %d 次", segment + 1,
		control->tracking_mode == SEGMENT_SWITCH_TRACKING_MOMENTARY ? "点了一下" : selected ? "选中" : "取消", ++demo.changes);
	update_info();
}

static SegmentedControl *add_segments(View *parent, SegmentSwitchTracking mode, char *const *titles, const IconName *icons, int count) {
	SegmentedControl *control = segmented_control_create(mode);
	for (int i = 0; i < count; i++) {
		View *image = icons ? create_icon(icons[i]) : NULL;
		segmented_control_add_segment(control, titles ? titles[i] : NULL, image);
		view_release(image);
	}
	segmented_control_set_selected(control, 0, true);
	control->on_change = show_segment;
	view_add_subview(parent, &control->base);
	view_release(&control->base);
	return control;
}

static void create_segments(View *panel) {
	static char *const views[] = {"列表", "网格", "时间线", "图库"}, *const styles[] = {"粗体", "斜体", "下划线"}, *const steps[] = {"减少", "增加"};
	static const IconName icons[] = {ICON_LIST, ICON_GRID, ICON_CHART}, arrows[] = {ICON_LEFT, ICON_RIGHT};
	static const ControlSize all[] = {CONTROL_SIZE_EXTRA_LARGE, CONTROL_SIZE_LARGE, CONTROL_SIZE_REGULAR, CONTROL_SIZE_SMALL, CONTROL_SIZE_MINI};
	panel->spacing = 14;
	add_segments(panel, SEGMENT_SWITCH_TRACKING_SELECT_ONE, views, NULL, 4);
	SegmentedControl *control = add_segments(panel, SEGMENT_SWITCH_TRACKING_SELECT_ANY, styles, NULL, 3);
	segmented_control_set_selected(control, 1, true);
	View *row = add_button_row(panel);
	add_segments(row, SEGMENT_SWITCH_TRACKING_MOMENTARY, NULL, arrows, 2);
	add_segments(row, SEGMENT_SWITCH_TRACKING_MOMENTARY, steps, NULL, 2);
	control = add_segments(panel, SEGMENT_SWITCH_TRACKING_SELECT_ONE, views, icons, 3); // 图标和文字，占满宽度
	control->base.sizing_rule_horizontal = SIZING_RULE_GROW;
	control = add_segments(panel, SEGMENT_SWITCH_TRACKING_SELECT_ONE, views, NULL, 3); // 单独关闭一段
	segmented_control_set_segment_enabled(control, 1, false);
	add_segments(panel, SEGMENT_SWITCH_TRACKING_SELECT_ONE, views, NULL, 3)->enabled = false;
	for (size_t i = 0; i < SDL_arraysize(all); i++) {
		row = add_button_row(panel);
		segmented_control_set_control_size(add_segments(row, SEGMENT_SWITCH_TRACKING_SELECT_ONE, styles, NULL, 2), all[i]);
		segmented_control_set_control_size(add_segments(row, SEGMENT_SWITCH_TRACKING_SELECT_ONE, NULL, icons, 3), all[i]);
	}
}

// MARK: ---步进器---
static const struct { char *title; ControlSize size; } all_sizes[] = {
	{"特大", CONTROL_SIZE_EXTRA_LARGE}, {"大", CONTROL_SIZE_LARGE}, {"标准", CONTROL_SIZE_REGULAR}, {"小", CONTROL_SIZE_SMALL}, {"最小", CONTROL_SIZE_MINI}
};

static void SDLCALL show_number(Stepper *stepper) {
	Label *label = stepper->userdata;
	char text[24];
	SDL_snprintf(text, sizeof text, "%d", (int)stepper->value);
	label_set_text(label, text);
	SDL_snprintf(demo.info_text, sizeof demo.info_text, "数值为 %d，一共改变 %d 次", (int)stepper->value, ++demo.changes);
	update_info();
}

static void SDLCALL set_number(TextField *field) {
	Stepper *stepper = field->userdata;
	stepper_set_value(stepper, SDL_atoi(field->text));
	char text[24];
	SDL_snprintf(text, sizeof text, "%d", (int)stepper->value);
	text_field_set_text(field, text);
}

static void SDLCALL show_minutes(Stepper *stepper) {
	char text[24];
	SDL_snprintf(text, sizeof text, "%d", (int)stepper->value);
	text_field_set_text(stepper->userdata, text);
	view_set_needs_display(&stepper->base);
}

static Stepper *add_stepper(View *row, ControlSize size) {
	Stepper *stepper = stepper_create();
	stepper->userdata = add_value(row, "0");
	stepper->on_change = show_number;
	stepper_set_control_size(stepper, size);
	view_add_subview(row, &stepper->base);
	view_release(&stepper->base);
	return stepper;
}

static void create_steppers(View *panel) {
	panel->spacing = 14;
	View *row = add_row(panel, "分钟", true);
	TextField *field = text_field_create("12"); // 输入框和步进器互相更新
	field->base.sizing_rule_horizontal = SIZING_RULE_FIXED;
	field->base.width = 44;
	view_add_subview(row, &field->base);
	view_release(&field->base);
	Stepper *stepper = stepper_create();
	stepper_set_value(stepper, 12);
	stepper->userdata = field;
	stepper->on_change = show_minutes;
	field->userdata = stepper;
	field->on_submit = set_number;
	view_add_subview(row, &stepper->base);
	view_release(&stepper->base);
	stepper = add_stepper(add_row(panel, "不循环", true), CONTROL_SIZE_REGULAR);
	stepper->max_value = 5;
	stepper->value_wraps = false;
	add_stepper(add_row(panel, "不连续", true), CONTROL_SIZE_REGULAR)->autorepeat = false;
	add_stepper(add_row(panel, "不可用", false), CONTROL_SIZE_REGULAR)->enabled = false;
	row = add_stack(panel, AXIS_HORIZONTAL, 16);
	row->alignment_y = 0.5f;
	for (size_t i = 0; i < SDL_arraysize(all_sizes); i++) {
		stepper = stepper_create();
		stepper_set_control_size(stepper, all_sizes[i].size);
		view_add_subview(row, &stepper->base);
		view_release(&stepper->base);
	}
}

// MARK: ---搜索框---
static void SDLCALL show_search(SearchField *search) {
	if (search->field.length) SDL_snprintf(demo.info_text, sizeof demo.info_text, "搜索“%s”，一共 %d 次", search->field.text, ++demo.changes);
	else SDL_strlcpy(demo.info_text, "已经清空", sizeof demo.info_text);
	update_info();
}

static SearchField *add_search(View *panel, char *title, ControlSize size) {
	SearchField *search = search_field_create();
	search->on_search = show_search;
	search_field_set_control_size(search, size);
	view_add_subview(add_row(panel, title, true), &search->base);
	view_release(&search->base);
	return search;
}

static void create_searches(View *panel) {
	static const char *const recents[] = {"山水", "江河", "日出"};
	panel->spacing = 14;
	add_search(panel, "普通", CONTROL_SIZE_REGULAR);
	SearchField *search = add_search(panel, "有菜单", CONTROL_SIZE_REGULAR);
	search_field_set_shows_recents(search, true);
	search_field_set_recents(search, recents, 3);
	add_search(panel, "立即", CONTROL_SIZE_REGULAR)->sends_search_string_immediately = true;
	add_search(panel, "按回车", CONTROL_SIZE_REGULAR)->sends_whole_search_string = true;
	search = add_search(panel, "不可用", CONTROL_SIZE_REGULAR);
	text_field_set_text(&search->field, "山水");
	search->field.enabled = false;
	for (size_t i = 0; i < SDL_arraysize(all_sizes); i++) {
		if (all_sizes[i].size == CONTROL_SIZE_REGULAR) continue;
		search = add_search(panel, all_sizes[i].title, all_sizes[i].size);
		text_field_set_text(&search->field, "山水");
		search_field_set_shows_recents(search, true);
	}
}

// MARK: ---组合框---
static void SDLCALL show_combo(ComboBox *combo) {
	SDL_snprintf(demo.info_text, sizeof demo.info_text, "选中了第 %d 项“%s”", combo->selected_index + 1, combo->field.text);
	update_info();
}

static void SDLCALL show_typed(TextField *field) {
	SDL_snprintf(demo.info_text, sizeof demo.info_text, "输入了“%s”", field->text);
	update_info();
}

static ComboBox *add_combo(View *panel, char *title, ControlSize size, int count) {
	static char *const names[] = {"Avenir", "Helvetica", "Menlo", "Palatino", "Times New Roman", "Zapfino", "苹方"};
	ComboBox *combo = combo_box_create();
	for (int i = 0; i < count; i++) combo_box_add_item(combo, names[i]);
	combo_box_select_index(combo, 1);
	combo_box_set_control_size(combo, size);
	combo->on_select = show_combo;
	combo->field.on_change = show_typed;
	view_add_subview(add_row(panel, title, true), &combo->base);
	view_release(&combo->base);
	return combo;
}

static void create_combos(View *panel) {
	panel->spacing = 14;
	add_combo(panel, "字体", CONTROL_SIZE_REGULAR, 7);
	add_combo(panel, "三项", CONTROL_SIZE_REGULAR, 3);
	ComboBox *combo = add_combo(panel, "补全", CONTROL_SIZE_REGULAR, 7);
	combo->completes = true;
	text_field_set_placeholder(&combo->field, "输入 M 试试");
	combo_box_select_index(combo, -1);
	add_combo(panel, "不可用", CONTROL_SIZE_REGULAR, 3)->field.enabled = false;
	for (size_t i = 0; i < SDL_arraysize(all_sizes); i++) {
		if (all_sizes[i].size != CONTROL_SIZE_REGULAR) add_combo(panel, all_sizes[i].title, all_sizes[i].size, 7);
	}
}

// MARK: ---密码框---
static void SDLCALL count_password(TextField *field) {
	int count = 0;
	for (const char *text = field->text; *text; count++) SDL_StepUTF8(&text, NULL);
	SDL_snprintf(demo.info_text, sizeof demo.info_text, "一共 %d 个字", count);
	update_info();
}

static void create_passwords(View *panel) {
	panel->spacing = 14;
	SecureTextField *secure = secure_text_field_create();
	text_field_set_placeholder(&secure->field, "密码");
	secure->field.on_change = count_password;
	view_add_subview(add_row(panel, "密码", true), &secure->base);
	view_release(&secure->base);
	TextField *field = text_field_create("普通输入框");
	view_add_subview(add_row(panel, "对照", true), &field->base);
	view_release(&field->base);
	secure = secure_text_field_create();
	text_field_set_text(&secure->field, "abc123");
	secure->field.enabled = false;
	view_add_subview(add_row(panel, "不可用", true), &secure->base);
	view_release(&secure->base);
	for (size_t i = 0; i < SDL_arraysize(all_sizes); i++) {
		secure = secure_text_field_create();
		text_field_set_text(&secure->field, "abc123");
		text_field_set_control_size(&secure->field, all_sizes[i].size);
		view_add_subview(add_row(panel, all_sizes[i].title, true), &secure->base);
		view_release(&secure->base);
	}
}

// MARK: ---分栏---
static void describe_split(SplitView *split) {
	const SplitItem *first = split_view_get_item(split, 0), *second = split_view_get_item(split, 1);
	if (first->collapsed) SDL_snprintf(demo.info_text, sizeof demo.info_text, "侧边栏已经收起，右边宽 %.0f", (double)second->thickness);
	else SDL_snprintf(demo.info_text, sizeof demo.info_text, "%.0f 和 %.0f", (double)first->thickness, (double)second->thickness);
	update_info();
}

static void SDLCALL show_split(SplitView *split) {
	describe_split(split);
}

static void SDLCALL toggle_sidebar(Button *button, void *context) {
	(void)button;
	SplitView *split = context;
	SplitItem *sidebar = split_view_get_item(split, 0);
	split_view_set_collapsed(split, sidebar, !sidebar->collapsed, true);
	describe_split(split);
}

static View *create_pane(char *const *lines, int count, SDL_Color color) {
	View *pane = view_create();
	pane->padding = (EdgeInset){10, 10, 10, 10};
	pane->spacing = 8;
	pane->background = background_color(color);
	for (int i = 0; i < count; i++) add_text(pane, lines[i], 13, FONT_WEIGHT_REGULAR, COLOR_LABEL)->max_lines = 1;
	return pane;
}

static SplitView *add_split(View *panel, float height) {
	SplitView *split = split_view_create();
	split->base.sizing_rule_vertical = SIZING_RULE_FIXED;
	split->base.height = height;
	split->base.border = (Border){.width = 1, .color = COLOR_SEPARATOR};
	split->on_resize = show_split;
	view_add_subview(panel, &split->base);
	view_release(&split->base);
	return split;
}

static void create_splits(View *panel) {
	static char *const folders[] = {"收件箱", "已发送", "草稿"}, *const mail[] = {"周末的安排", "周六早上九点在公园门口见面，记得带水。"}, *const parts[] = {"上", "中", "下"};
	panel->spacing = 14;
	SplitView *split = add_split(panel, 150);
	View *panes[] = {create_pane(folders, 3, COLOR_UNDER_PAGE_BACKGROUND), create_pane(mail, 2, (SDL_Color){0})};
	SplitItem *sidebar = split_view_add_sidebar(split, panes[0]);
	sidebar->thickness = 110;
	sidebar->minimum_thickness = 80;
	split_view_add_item(split, panes[1])->minimum_thickness = 90;
	for (int i = 0; i < 2; i++) view_release(panes[i]);
	button_set_action(add_button(panel, "显示或隐藏侧边栏", -1, IMAGE_POSITION_LEADING), toggle_sidebar, split, NULL);
	split = add_split(panel, 170); // 上下排列，粗的分隔线
	split->on_resize = NULL;
	view_set_axis(&split->base, AXIS_VERTICAL);
	split_view_set_divider_style(split, SPLIT_DIVIDER_THICK);
	for (int i = 0; i < 3; i++) {
		View *pane = create_pane(&parts[i], 1, COLOR_UNDER_PAGE_BACKGROUND);
		split_view_add_item(split, pane)->minimum_thickness = 32;
		view_release(pane);
	}
}

// MARK: ---标签页---
static void SDLCALL show_tab(TabView *tabs, int index) {
	SDL_snprintf(demo.info_text, sizeof demo.info_text, "切换到了“%s”", tab_view_get_label(tabs, index));
	update_info();
}

static TabView *add_tabs(View *panel, float height, ControlSize size, TabPosition position) {
	static char *const names[] = {"通用", "外观", "高级"}, *const options[][2] = {{"登录时打开", "显示在菜单栏"}, {"使用大图标", "减少动画"}, {"开发者模式", "详细日志"}};
	TabView *tabs = tab_view_create();
	tabs->base.sizing_rule_vertical = SIZING_RULE_FIXED;
	tabs->base.height = height;
	tabs->on_select = show_tab;
	for (int i = 0; i < 3; i++) {
		View *page = view_create();
		page->padding = (EdgeInset){10, 10, 14, 14};
		page->spacing = 8;
		for (int k = 0; k < 2; k++) add_check_box(page, options[i][k], k == 0 ? CONTROL_STATE_ON : CONTROL_STATE_OFF);
		tab_view_add_tab(tabs, names[i], page);
		view_release(page);
	}
	tab_view_set_control_size(tabs, size);
	tab_view_set_position(tabs, position);
	view_add_subview(panel, &tabs->base);
	view_release(&tabs->base);
	return tabs;
}

static void create_tabs(View *panel) {
	panel->spacing = 14;
	add_tabs(panel, 110, CONTROL_SIZE_REGULAR, TAB_POSITION_TOP);
	add_tabs(panel, 106, CONTROL_SIZE_SMALL, TAB_POSITION_BOTTOM);
	tab_view_set_bordered(add_tabs(panel, 90, CONTROL_SIZE_LARGE, TAB_POSITION_TOP), false);
}

// MARK: ---折叠---
static void SDLCALL show_disclosure(Disclosure *disclosure) {
	SDL_snprintf(demo.info_text, sizeof demo.info_text, "%s了“%s”", disclosure->expanded ? "展开" : "收起", disclosure_get_title(disclosure));
	update_info();
}

static Disclosure *add_disclosure(View *parent, char *title, char *const *options, int count) {
	Disclosure *disclosure = disclosure_create(title);
	disclosure->on_change = show_disclosure;
	for (int i = 0; i < count; i++) add_check_box(disclosure_get_content_view(disclosure), options[i], CONTROL_STATE_OFF);
	view_add_subview(parent, &disclosure->base);
	view_release(&disclosure->base);
	return disclosure;
}

static void create_disclosures(View *panel) {
	static char *const options[] = {"保留原始文件", "包括子文件夹"}, *const formats[] = {"PNG", "JPEG", "HEIC"};
	panel->spacing = 8;
	Disclosure *disclosure = add_disclosure(panel, "更多选项", options, 2);
	add_disclosure(disclosure_get_content_view(disclosure), "格式", formats, 3); // 可以嵌套
	add_check_box(panel, "下面的内容会让开", CONTROL_STATE_ON);
	add_disclosure(panel, "带动画", formats, 3)->animates = true;
	add_check_box(panel, "平滑地让开", CONTROL_STATE_ON);
	disclosure_set_enabled(add_disclosure(panel, "不可用", options, 2), false);
}

// MARK: ---分组框---
static void add_separator(View *parent) {
	Box *line = box_create_separator();
	view_add_subview(parent, &line->base);
	view_release(&line->base);
}

static void create_boxes(View *panel) {
	static char *const names[] = {"横幅", "声音", "标记"};
	panel->spacing = 14;
	for (int i = 0; i < 2; i++) {
		Box *box = box_create(i ? NULL : "通知");
		box->base.sizing_rule_horizontal = SIZING_RULE_GROW;
		View *content = box_get_content_view(box);
		content->padding = (EdgeInset){6, 6, 8, 8};
		for (int k = 0; k < 3; k++) {
			if (i && k) add_separator(content); // 横线
			add_check_box(content, names[k], k ? CONTROL_STATE_OFF : CONTROL_STATE_ON);
		}
		view_add_subview(panel, &box->base);
		view_release(&box->base);
	}
	View *row = add_stack(panel, AXIS_HORIZONTAL, 12); // 竖线
	row->alignment_y = 0.5f;
	for (int i = 0; i < 3; i++) {
		if (i) add_separator(row);
		add_text(row, names[i], 13, FONT_WEIGHT_REGULAR, COLOR_LABEL);
	}
}

// MARK: ---弹出框---
static void SDLCALL release_popover(void *context) {
	popover_release(context);
}

static void SDLCALL note_popover_closed(Popover *popover) {
	(void)popover;
	SDL_strlcpy(demo.info_text, "弹出框已经关闭", sizeof demo.info_text);
	update_info();
}

static void SDLCALL toggle_popover(Button *button, void *context) {
	Popover *popover = context;
	popover_toggle(popover, &button->base, NULL, (PopoverEdge)(intptr_t)popover_get_context(popover));
}

static Popover *add_popover(View *parent, char *title, PopoverEdge edge, View *content) {
	Popover *popover = popover_create();
	popover->behavior = POPOVER_BEHAVIOR_TRANSIENT;
	popover->did_close = note_popover_closed;
	popover_set_context(popover, (void *)(intptr_t)edge, NULL);
	popover_set_content_view(popover, content);
	view_release(content);
	button_set_action(add_button(parent, title, -1, IMAGE_POSITION_LEADING), toggle_popover, popover, release_popover);
	return popover;
}

static View *create_popover_content(char *text) {
	View *content = view_create();
	content->padding = (EdgeInset){14, 14, 16, 16};
	content->spacing = 10;
	add_text(content, text, 13, FONT_WEIGHT_BOLD, COLOR_LABEL);
	add_check_box(content, "提前提醒", CONTROL_STATE_ON);
	return content;
}

static void create_popovers(View *panel) {
	static char *const titles[] = {"下面", "上面", "左边", "右边"};
	panel->spacing = 16;
	View *row = add_stack(panel, AXIS_HORIZONTAL, 8);
	for (int i = 0; i < 4; i++) add_popover(row, titles[i], (PopoverEdge)i, create_popover_content("会议"));
	View *form = create_popover_content("新建日程");
	TextField *field = text_field_create(NULL);
	text_field_set_placeholder(field, "标题");
	field->base.sizing_rule_horizontal = SIZING_RULE_FIXED;
	field->base.width = 180;
	view_insert_subview_right(form, &field->base, form->first_child);
	view_release(&field->base);
	add_popover(panel, "里面有输入框", POPOVER_EDGE_BOTTOM, form);
	add_popover(panel, "由应用关闭", POPOVER_EDGE_RIGHT, create_popover_content("再点一次按钮才关闭"))->behavior = POPOVER_BEHAVIOR_APPLICATION_DEFINED;
}

// MARK: ---日期---
static void describe_date(const SDL_DateTime *date, bool time) {
	if (time) SDL_snprintf(demo.info_text, sizeof demo.info_text, "%d 年 %d 月 %d 日 %02d:%02d", date->year, date->month, date->day, date->hour, date->minute);
	else SDL_snprintf(demo.info_text, sizeof demo.info_text, "%d 年 %d 月 %d 日", date->year, date->month, date->day);
	update_info();
}

static void SDLCALL show_date(DatePicker *picker) {
	describe_date(&picker->value, true);
}

static void create_date_pickers(View *panel) {
	const DatePickerElements elements[] = {DATE_PICKER_YEAR_MONTH_DAY | DATE_PICKER_HOUR_MINUTE, DATE_PICKER_YEAR_MONTH_DAY, DATE_PICKER_HOUR_MINUTE_SECOND, DATE_PICKER_YEAR_MONTH_DAY};
	panel->spacing = 14;
	for (int i = 0; i < 4; i++) {
		DatePicker *picker = date_picker_create(elements[i]);
		picker->on_change = show_date;
		if (i == 1) picker->presents_calendar = true;
		if (i == 1) date_picker_set_shows_stepper(picker, false);
		if (i == 2) date_picker_set_control_size(picker, CONTROL_SIZE_SMALL);
		if (i == 3) date_picker_set_enabled(picker, false);
		view_add_subview(panel, &picker->base);
		view_release(&picker->base);
	}
}

static void SDLCALL show_calendar(CalendarView *calendar) {
	describe_date(&calendar->value, false);
	if (calendar->day_count > 1) SDL_snprintf(demo.info_text + SDL_strlen(demo.info_text), sizeof demo.info_text - SDL_strlen(demo.info_text), "开始，一共 %d 天", calendar->day_count);
	update_info();
}

static void SDLCALL show_clock(ClockView *clock) {
	describe_date(&clock->value, true);
	update_info();
}

// 第一行是同时选择日期和时间的样子。
static void create_calendars(View *panel) {
	panel->spacing = 14;
	View *row = add_stack(panel, AXIS_HORIZONTAL, 16);
	row->alignment_y = 0.5f;
	for (int i = 0; i < 2; i++) {
		CalendarView *calendar = calendar_view_create();
		calendar->allows_range = i;
		calendar->on_change = show_calendar;
		calendar_view_set_bordered(calendar, i);
		view_add_subview(i ? panel : row, &calendar->base);
		view_release(&calendar->base);
	}
	ClockView *clock = clock_view_create();
	clock->on_change = show_clock;
	view_add_subview(row, &clock->base);
	view_release(&clock->base);
}

// MARK: ---颜色---
static void SDLCALL show_color(ColorWell *well) {
	const SDL_Color color = well->color;
	SDL_snprintf(demo.info_text, sizeof demo.info_text, "#%02X%02X%02X，不透明度 %d%%", color.r, color.g, color.b, (int)SDL_lroundf(color.a / 2.55f));
	update_info();
}

static void create_color_wells(View *panel) {
	static char *const titles[] = {"打开颜色面板", "弹出色板", "两种都有", "可以半透明", "不可用"};
	static const SDL_Color colors[] = {{255, 59, 48, 255}, {0, 122, 255, 255}, {52, 199, 89, 255}, {175, 82, 222, 150}, {255, 149, 0, 255}};
	panel->spacing = 14;
	for (int i = 0; i < 5; i++) {
		View *row = add_stack(panel, AXIS_HORIZONTAL, 10);
		row->alignment_y = 0.5f;
		ColorWell *well = color_well_create(i < 3 ? (ColorWellStyle)i : i == 3 ? COLOR_WELL_STYLE_EXPANDED : COLOR_WELL_STYLE_MINIMAL);
		well->supports_alpha = i == 3;
		well->on_change = show_color;
		color_well_set_color(well, colors[i]);
		color_well_set_enabled(well, i != 4);
		view_add_subview(row, &well->base);
		view_release(&well->base);
		add_text(row, titles[i], 13, FONT_WEIGHT_REGULAR, COLOR_LABEL);
	}
}

// MARK: ---表格---
typedef struct DemoFile {
	char name[32];
	int size, day;
} DemoFile;

enum { FILE_COUNT = 2000 };

static struct { DemoFile files[FILE_COUNT]; int column; bool ascending; } file_lists[2]; // 浅色和深色各一份

static int SDLCALL count_files(ColumnTableView *table) {
	(void)table;
	return FILE_COUNT;
}

static View *SDLCALL make_file_cell(ColumnTableView *table, int row, int column, View *reused) {
	const DemoFile *file = &file_lists[(intptr_t)view_get_context(&table->base)].files[row];
	char text[32];
	if (column == 1) SDL_snprintf(text, sizeof text, "2026/12/%d", file->day);
	if (column == 2) SDL_snprintf(text, sizeof text, "%d KB", file->size);
	return column_table_view_text_cell(reused, column ? text : file->name);
}

static int SDLCALL compare_files(void *context, const void *a, const void *b) {
	const DemoFile *left = a, *right = b;
	const int column = (int)(intptr_t)context;
	const int order = SDL_abs(column) == 1 ? SDL_strcmp(left->name, right->name) : SDL_abs(column) == 2 ? left->day - right->day : left->size - right->size;
	return column < 0 ? -order : order;
}

static void SDLCALL sort_files(ColumnTableView *table, int column, bool ascending) {
	SDL_qsort_r(file_lists[(intptr_t)view_get_context(&table->base)].files, FILE_COUNT, sizeof(DemoFile), compare_files, (void *)(intptr_t)((column + 1) * (ascending ? 1 : -1)));
	table_view_reload(&table->rows);
	SDL_snprintf(demo.info_text, sizeof demo.info_text, "按“%s”%s排序", table->columns[column].title, ascending ? "从小到大" : "从大到小");
	update_info();
}

static void SDLCALL show_file(ColumnTableView *table, int row) {
	SDL_snprintf(demo.info_text, sizeof demo.info_text, "选中了 %d 行，最后点的是 %s", table_view_get_selected_count(&table->rows), file_lists[(intptr_t)view_get_context(&table->base)].files[row].name);
	update_info();
}

static void SDLCALL open_file(ColumnTableView *table, int row) {
	SDL_snprintf(demo.info_text, sizeof demo.info_text, "双击打开 %s", file_lists[(intptr_t)view_get_context(&table->base)].files[row].name);
	update_info();
}

static void set_list_frame(View *view, float height) {
	view->sizing_rule_vertical = SIZING_RULE_FIXED;
	view->height = height;
	view->border = (Border){.width = 1, .color = COLOR_SEPARATOR};
}

static void create_tables(View *panel) {
	static const char *const kinds[] = {"照片", "笔记", "录音", "文稿"};
	const intptr_t index = panel->appearance == APPEARANCE_DARK;
	Uint64 state = 3;
	for (int i = 0; i < FILE_COUNT; i++) {
		DemoFile *file = &file_lists[index].files[i];
		SDL_snprintf(file->name, sizeof file->name, "%s %04d", kinds[SDL_rand_r(&state, 4)], i + 1);
		file->size = SDL_rand_r(&state, 9000) + 10;
		file->day = SDL_rand_r(&state, 31) + 1;
	}
	ColumnTableView *table = column_table_view_create();
	column_table_view_add_column(table, "名称", 78);
	column_table_view_add_column(table, "修改日期", 74);
	column_table_view_add_column(table, "大小", 52);
	column_table_view_get_column(table, 2)->alignment = 1;
	column_table_view_set_alternates_rows(table, true);
	view_set_context(&table->base, (void *)index, NULL);
	table->row_count = count_files;
	table->view_for_cell = make_file_cell;
	table->on_sort = sort_files;
	table->on_select = show_file;
	table->on_double_click = open_file;
	table->rows.allows_multiple_selection = true;
	set_list_frame(&table->base, 300);
	view_add_subview(panel, &table->base);
	view_release(&table->base);
}

// MARK: ---树形列表---
typedef struct DemoFolder {
	char *name;
	int first, count; // 子项在 folders 中的位置
} DemoFolder;

static DemoFolder folders[] = {
	{"", 1, 3}, {"文稿", 4, 3}, {"图片", 7, 2}, {"音乐", 0, 0}, {"工作", 9, 3}, {"学习", 12, 2}, {"旅行计划", 0, 0}, {"截图", 0, 0}, {"相册", 14, 2},
	{"会议记录", 0, 0}, {"预算", 0, 0}, {"合同", 0, 0}, {"读书笔记", 0, 0}, {"练习", 0, 0}, {"夏天", 0, 0}, {"家人", 0, 0}
};

static const DemoFolder *get_folder(void *item) {
	return item ? item : &folders[0];
}

static int SDLCALL count_folders(OutlineView *outline, void *item) {
	(void)outline;
	return get_folder(item)->count;
}

static void *SDLCALL get_subfolder(OutlineView *outline, void *item, int index) {
	(void)outline;
	return &folders[get_folder(item)->first + index];
}

static View *SDLCALL make_folder_cell(OutlineView *outline, void *item, int column, View *reused) {
	(void)outline;
	const int count = get_folder(item)->count;
	char text[32] = "—";
	if (count) SDL_snprintf(text, sizeof text, "%d 项", count);
	return column_table_view_text_cell(reused, column ? text : get_folder(item)->name);
}

static void SDLCALL show_folder(OutlineView *outline, void *item) {
	(void)outline;
	SDL_snprintf(demo.info_text, sizeof demo.info_text, "选中了“%s”", get_folder(item)->name);
	update_info();
}

static void SDLCALL show_folder_state(OutlineView *outline, void *item, bool expanded) {
	(void)outline;
	SDL_snprintf(demo.info_text, sizeof demo.info_text, "%s了“%s”", expanded ? "展开" : "收起", get_folder(item)->name);
	update_info();
}

static void create_outlines(View *panel) {
	panel->spacing = 14;
	for (int i = 0; i < 2; i++) { // 侧边栏的样式，以及有表头的多列
		OutlineView *outline = outline_view_create();
		outline->child_count = count_folders;
		outline->child_at = get_subfolder;
		outline->view_for_cell = make_folder_cell;
		outline->on_select = show_folder;
		outline->on_expand = show_folder_state;
		if (i) {
			column_table_view_set_title(&outline->table, 0, "名称");
			column_table_view_set_width(&outline->table, 0, 140);
			column_table_view_add_column(&outline->table, "内容", 60);
			column_table_view_set_shows_header(&outline->table, true);
		} else {
			column_table_view_set_style(&outline->table, COLUMN_TABLE_STYLE_SOURCE_LIST);
		}
		outline_view_expand_item(outline, &folders[1], false);
		set_list_frame(&outline->base, 190);
		view_add_subview(panel, &outline->base);
		view_release(&outline->base);
	}
}

// MARK: ---多行输入框---
static void show_text(TextView *view) {
	size_t start, end;
	text_view_get_selection(view, &start, &end);
	if (start == end) SDL_snprintf(demo.info_text, sizeof demo.info_text, "一共 %d 字节，光标在 %d", (int)text_view_get_length(view), (int)start);
	else SDL_snprintf(demo.info_text, sizeof demo.info_text, "一共 %d 字节，选中了 %d–%d", (int)text_view_get_length(view), (int)start, (int)end);
	update_info();
}

static void SDLCALL note_text(TextView *view) {
	show_text(view);
}

// 按回车发送，按住 Shift 时换行。
static bool SDLCALL send_message(TextView *view, size_t start, size_t end, const char *text) {
	(void)start, (void)end;
	if (SDL_strcmp(text, "\n") != 0 || SDL_GetModState() & SDL_KMOD_SHIFT) return true;
	SDL_snprintf(demo.info_text, sizeof demo.info_text, "发送了 %d 字节", (int)text_view_get_length(view));
	update_info();
	text_view_set_text(view, NULL);
	return false;
}

static void SDLCALL load_long_text(Button *button, void *context) {
	(void)button;
	enum { LINE_COUNT = 50000, LINE_LENGTH = 96 };
	char *text = SDL_malloc(LINE_COUNT * LINE_LENGTH), *end = text;
	if (!text) return;
	for (int i = 0; i < LINE_COUNT; i++) end += SDL_snprintf(end, LINE_LENGTH, i % 4 ? "第 %d 行\n" : "第 %d 行，这一行长一些，窄的时候会自动换行\n", i + 1);
	text_view_set_text(context, text);
	SDL_free(text);
	show_text(context);
}

static TextView *add_text_view(View *parent, const char *text, float height) {
	TextView *view = text_view_create(text);
	View *base = text_view_as_view(view);
	base->border = (Border){.width = 1, .color = COLOR_SEPARATOR};
	base->sizing_rule_vertical = height > 0 ? SIZING_RULE_FIXED : SIZING_RULE_FIT;
	base->height = height;
	view_add_subview(parent, base);
	view_release(base);
	return view;
}

static void SDLCALL note_link(TextView *view, const char *link) {
	(void)view;
	SDL_snprintf(demo.info_text, sizeof demo.info_text, "点击了链接 %s", link);
	update_info();
}

static void create_text_views(View *panel) {
	panel->spacing = 12;
	TextView *notes = add_text_view(panel, "多行输入框可以输入很多行，放不下时自动换行，再多就可以滚动。\n\n支持输入法、复制粘贴和撤销 👍\n\t制表符\t对齐\n\t名称\t数量\nThe quick brown fox jumps over the lazy dog.", 190);
	notes->on_change = notes->on_selection_change = note_text;
	text_view_set_substitutions(notes, TEXT_SUBSTITUTE_QUOTES | TEXT_SUBSTITUTE_DASHES | TEXT_SUBSTITUTE_REPLACEMENTS | TEXT_SUBSTITUTE_LINKS | TEXT_SUBSTITUTE_CORRECTIONS);
	notes->on_link = note_link;
	button_set_action(add_button(panel, "载入五万行", -1, IMAGE_POSITION_LEADING), load_long_text, notes, NULL);
	TextView *message = add_text_view(panel, NULL, 0);
	View *base = text_view_as_view(message);
	base->padding = (EdgeInset){6, 6, 8, 8};
	base->corner_radius = (CornerRadii){10, 10, 10, 10};
	base->max_height = 5 * 16 + 12;
	text_view_set_placeholder(message, "回车发送，Shift-回车换行");
	message->should_change = send_message;
	TextView *log = add_text_view(panel, "只读，可以选择和拷贝。\n09:41:02 已连接\n09:41:07 收到 128 条记录\n09:41:09 完成", 74);
	text_view_set_editable(log, false);
}

// MARK: ---富文本---
typedef struct StyleAction {
	char *title;
	TextStyle style;       // 已经都有时去掉
	TextListMarker marker; // 不为 TEXT_LIST_NONE 时切换列表
} StyleAction;

static const StyleAction style_actions[] = {
	{"粗体", {TEXT_WEIGHT, .weight = FONT_WEIGHT_BOLD}, TEXT_LIST_NONE}, {"大字", {TEXT_SIZE, .size = 20}, TEXT_LIST_NONE},
	{"红色", {TEXT_COLOR, .color = {255, 59, 48, 255}}, TEXT_LIST_NONE}, {"列表", {0}, TEXT_LIST_DISC}, {"编号", {0}, TEXT_LIST_DECIMAL}
};

static void SDLCALL perform_style(Button *button, void *context) {
	TextView *view = context;
	const StyleAction *action = NULL;
	for (size_t i = 0; i < SDL_arraysize(style_actions); i++) {
		if (SDL_strcmp(label_get_text(&button->label), style_actions[i].title) == 0) action = &style_actions[i];
	}
	if (!action) return;
	if (action->marker) text_view_set_list(view, text_view_get_paragraph_style(view).list_marker == action->marker ? TEXT_LIST_NONE : action->marker);
	else if (text_view_has_style(view, action->style)) text_view_remove_attributes(view, action->style.attributes);
	else text_view_add_style(view, action->style);
	view_become_first_responder(text_view_as_view(view));
}

static AttributedText *create_article(void) {
	AttributedText *text = attributed_text_create_markdown("富文本\n可以有 **粗体**、*italic*、~~删除线~~、`code` 和 [链接](https://example.com)，还可以放图片 ");
	attributed_text_add(text, attributed_text_find(text, "富文本"), (TextStyle){TEXT_SIZE | TEXT_WEIGHT, .size = 20, .weight = FONT_WEIGHT_BOLD});
	SDL_Surface *image = SDL_CreateSurface(40, 24, SDL_PIXELFORMAT_RGBA32);
	if (image) {
		SDL_FillSurfaceRect(image, NULL, SDL_MapSurfaceRGBA(image, 52, 199, 89, 255));
		attributed_text_append_attachment(text, (TextAttachment){.image = image, .alignment = TEXT_ATTACHMENT_CENTER}, (TextStyle){0});
		SDL_DestroySurface(image);
	}
	attributed_text_append(text, " 和开关 ", (TextStyle){0});
	Switch *control = switch_create();
	attributed_text_append_attachment(text, (TextAttachment){.view = switch_as_view(control), .alignment = TEXT_ATTACHMENT_CENTER}, (TextStyle){0});
	attributed_text_append(text, "。\n", (TextStyle){0});
	const StringRange list = attributed_text_append(text, "第一项\n第二项，回车得到新的一项\n在开头按 Tab 深一级", (TextStyle){0});
	attributed_text_set_paragraph(text, list, (ParagraphStyle){.list_marker = TEXT_LIST_DECIMAL});
	return text;
}

// 只改变颜色，不影响排版，也不属于内容，修改之后这一段会再次调用。
static void SDLCALL highlight_code(TextLayoutManager *manager, const TextLayoutFragment *fragment) {
	static const char *const keywords[] = {"int", "for", "return", "const"};
	const size_t start = fragment->range.start, length = fragment->range.length;
	const char *line = text_content_storage_get_string(text_layout_manager_get_storage(manager)) + start;
	for (size_t at = 0; at < length;) {
		const TextWord word = text_find_word(line, length, at, false);
		if (!word.found) break;
		for (size_t i = 0; i < SDL_arraysize(keywords); i++) {
			const bool matches = SDL_strlen(keywords[i]) == word.end - word.start && SDL_strncmp(keywords[i], line + word.start, word.end - word.start) == 0;
			if (matches) text_layout_manager_add_rendering(manager, (StringRange){start + word.start, word.end - word.start}, (TextStyle){TEXT_COLOR, .color = {191, 90, 242, 255}});
		}
		at = word.end;
	}
	const char *comment = SDL_strnstr(line, "//", length);
	if (comment) text_layout_manager_add_rendering(manager, (StringRange){start + (size_t)(comment - line), length - (size_t)(comment - line)}, (TextStyle){TEXT_COLOR, .color = COLOR_SECONDARY_LABEL});
}

// MARK: ---表格和断字---
static void SDLCALL edit_table(Button *button, void *context) {
	static const struct { const char *title; TextTableEdit edit; } edits[] = {
		{"加一行", TEXT_TABLE_INSERT_ROW_BELOW}, {"加一列", TEXT_TABLE_INSERT_COLUMN_AFTER}, {"删行", TEXT_TABLE_REMOVE_ROWS}, {"合并", TEXT_TABLE_MERGE_CELLS}, {"拆分", TEXT_TABLE_SPLIT_CELL}
	};
	TextView *view = context;
	const char *title = label_get_text(&button->label);
	if (SDL_strcmp(title, "插入") == 0) text_view_insert_table(view, 2, 3);
	for (size_t i = 0; i < SDL_arraysize(edits); i++) if (SDL_strcmp(title, edits[i].title) == 0) text_view_edit_table(view, edits[i].edit);
	view_become_first_responder(text_view_as_view(view));
}

static AttributedText *create_table_article(void) {
	static const char *const cells[] = {"功能", "说明", "状态", "表格", "每一格可以有**几段文字**、列表和图片，放不下时换行", "完成", "断字", "只对英文等有效", "完成"};
	AttributedText *text = attributed_text_create("点一格，再用上面的按钮修改：\n");
	TextTable *table = text_table_create(3);
	text_table_set_column_width(table, 0, 0.2f, true);
	text_table_set_column_width(table, 2, 0.2f, true);
	for (int i = 0; i < 9; i++) {
		TextTableCellStyle style = text_table_default_style();
		style.alignment = TEXT_VERTICAL_MIDDLE;
		if (i < 3) style.background = (SDL_Color){120, 120, 128, 50};
		TextTableCell *cell = text_table_cell_create(table, i / 3, i % 3, 1, 1, style);
		AttributedText *content = attributed_text_create_markdown(cells[i]);
		if (i < 3) attributed_text_add(content, STRING_RANGE_ALL, (TextStyle){TEXT_WEIGHT, .weight = FONT_WEIGHT_BOLD});
		attributed_text_append_cell(text, cell, content);
		attributed_text_destroy(content);
		text_table_cell_release(cell);
	}
	text_table_release(table);
	attributed_text_append(text, "从网页、Word 或“备忘录”拷贝内容，粘贴到这里。", (TextStyle){0});
	return text;
}

static void create_text_tables(View *panel) {
	static const char *const titles[] = {"插入", "加一行", "加一列", "删行", "合并", "拆分"};
	panel->spacing = 10;
	View *rows[] = {add_stack(panel, AXIS_HORIZONTAL, 6), add_stack(panel, AXIS_HORIZONTAL, 6)};
	TextView *editor = add_text_view(panel, NULL, 200);
	AttributedText *article = create_table_article();
	text_view_set_attributed_text(editor, article);
	attributed_text_destroy(article);
	editor->allows_editing_attributes = true;
	editor->on_change = editor->on_selection_change = note_text;
	editor->on_link = note_link;
	for (size_t i = 0; i < SDL_arraysize(titles); i++) button_set_action(add_button(rows[i / 3], (char *)titles[i], -1, IMAGE_POSITION_LEADING), edit_table, editor, NULL);
	TextView *english = add_text_view(panel, "", 92);
	AttributedText *text = attributed_text_create("Internationalization specifications occasionally require extraordinarily comprehensive documentation, notwithstanding organizational responsibilities.");
	attributed_text_add(text, STRING_RANGE_ALL, (TextStyle){TEXT_LANGUAGE, .language = "en"});
	text_view_set_attributed_text(english, text);
	attributed_text_destroy(text);
	text_view_set_hyphenation_factor(english, 1);
}

// MARK: ---查找和拼写---
static void create_finders(View *panel) {
	static const char paragraph[] = "These is a bad sentence. This sentense has a mispelled word. The quick brown fox jumps over the lazy dog, then the other fox follows.\n中文也可以查找，全角的 ＦＯＸ 和半角的一样。\n";
	panel->spacing = 0;
	TextView *editor = add_text_view(panel, NULL, 320);
	char *text = SDL_calloc(20, sizeof paragraph);
	for (int i = 0; text && i < 20; i++) SDL_strlcat(text, paragraph, 20 * sizeof paragraph);
	text_view_set_text(editor, text);
	SDL_free(text);
	text_view_set_checks_spelling(editor, true);
	text_view_set_checks_grammar(editor, true);
	editor->on_change = editor->on_selection_change = note_text;
	FindBar *find = find_bar_create(editor);
	view_insert_subview_left(panel, find_bar_as_view(find), text_view_as_view(editor)); // 放在上面
	view_release(find_bar_as_view(find));
}

// MARK: ---文章---
static void create_articles(View *panel) {
	ScrollView *scroll = scroll_view_create();
	View *base = scroll_view_as_view(scroll);
	base->focus_rule = FOCUS_ALWAYS; // 点击之后可以用键盘滚动
	base->shows_focus_ring = false;
	base->sizing_rule_vertical = SIZING_RULE_FIXED;
	base->height = 340;
	base->border = (Border){.width = 1, .color = COLOR_SEPARATOR};
	base->padding = (EdgeInset){12, 12, 12, 12};
	AttributedText *text = attributed_text_create(NULL);
	attributed_text_append(text, "مرحبا بالعالم، هذه فقرة باللغة العربية تبدأ من اليمين.\nשלום עולם, הפסקה הזאת מתחילה מימין.\n", (TextStyle){TEXT_SIZE, .size = 14});
	for (int i = 0; i < 12; i++) {
		attributed_text_append(text, i % 2 ? "Justified paragraphs stretch the spaces between words, so that both edges of the column line up, except for the last line of each paragraph.\n"
			: "两端对齐的段落把多出的宽度分到字与字之间，左右两边都整齐。中文没有空格，所以每两个字之间都拉开一点，最后一行保持原样。\n", (TextStyle){TEXT_SIZE, .size = 14});
	}
	attributed_text_set_paragraph(text, STRING_RANGE_ALL, (ParagraphStyle){.alignment = TEXT_ALIGN_JUSTIFIED, .spacing = 8, .line_spacing = 3});
	AttributedLabel *label = attributed_label_create(text);
	attributed_text_destroy(text);
	label->text_color = COLOR_LABEL;
	view_add_subview(base, &label->base);
	view_release(&label->base);
	view_add_subview(panel, base);
	view_release(base);
}

static void create_rich_texts(View *panel) {
	static const TextLayoutManagerDelegate delegate = {.validate_rendering = highlight_code};
	panel->spacing = 10;
	View *row = add_stack(panel, AXIS_HORIZONTAL, 6);
	TextView *editor = add_text_view(panel, NULL, 230);
	AttributedText *article = create_article();
	text_view_set_attributed_text(editor, article);
	view_layout(panel);
	int count;
	const TextStyleRun *runs = attributed_text_get_runs(article, &count);
	for (int i = 0; i < count; i++) {
		if (runs[i].attachment.view) view_release(runs[i].attachment.view); // 已经由输入框持有
	}
	attributed_text_destroy(article);
	editor->allows_editing_attributes = true;
	editor->on_change = editor->on_selection_change = note_text;
	editor->on_link = note_link;
	for (size_t i = 0; i < SDL_arraysize(style_actions); i++) button_set_action(add_button(row, style_actions[i].title, -1, IMAGE_POSITION_LEADING), perform_style, editor, NULL);
	TextView *code = add_text_view(panel, "const int count = 10; // 一共几个\nfor (int i = 0; i < count; i++) {\n\tsum += values[i] * weights[i] + offsets[i];\n}\nreturn sum;", 92);
	text_view_set_wraps_lines(code, false);
	text_layout_manager_set_delegate(text_view_get_layout_manager(code), &delegate);
}

// MARK: ---对话框---
typedef enum DialogKind { DIALOG_MESSAGE, DIALOG_SAVE_CHANGES, DIALOG_REMOVE, DIALOG_FREE, DIALOG_DRAWN, DIALOG_SHEET, DIALOG_OPEN, DIALOG_OPEN_FOLDER, DIALOG_SAVE } DialogKind;

static void SDLCALL note_alert(Alert *alert, int button, void *context) {
	(void)context;
	SDL_snprintf(demo.info_text, sizeof demo.info_text, button == ALERT_CLOSED ? "没有选择就关闭了" : "点了第 %d 个按钮%s", button + 1, alert_is_suppressed(alert) ? "，以后不再询问" : "");
	update_info();
}

static void SDLCALL note_files(FilePanel *panel, const char *const *paths, int count, void *context) {
	(void)context;
	const char *name = count > 0 ? SDL_strrchr(paths[0], '/') : NULL;
	if (count < 0) SDL_snprintf(demo.info_text, sizeof demo.info_text, "打不开：%s", SDL_GetError());
	else if (!count) SDL_snprintf(demo.info_text, sizeof demo.info_text, "取消了");
	else SDL_snprintf(demo.info_text, sizeof demo.info_text, "%s %s%s", panel->type == FILE_PANEL_SAVE ? "保存到" : "选择了", name ? name + 1 : paths[0], count > 1 ? " 等" : "");
	update_info();
}

static void SDLCALL end_form(Button *button, void *context) {
	window_end_sheet(window_find(view_get_window(button_as_view(button))), (int)(intptr_t)context);
}

static void SDLCALL note_form(Window *sheet, int response, void *context) {
	(void)sheet;
	const TextField *name = context; // 还没有销毁
	if (response == WINDOW_RESPONSE_OK) SDL_snprintf(demo.info_text, sizeof demo.info_text, "新建了“%s”", name->text);
	else SDL_snprintf(demo.info_text, sizeof demo.info_text, "没有新建");
	update_info();
}

// 里面是自己的控件。
static void show_form(Window *window) {
	Window *sheet = window_create(NULL, 300, 150, WINDOW_STYLE_TITLED);
	if (!sheet) return;
	View *content = window_get_content_view(sheet);
	content->padding = (EdgeInset){20, 20, 20, 20};
	content->spacing = 12;
	add_text(content, "新建日程", 13, FONT_WEIGHT_BOLD, COLOR_LABEL);
	TextField *name = text_field_create("周会");
	View *row = view_create(), *space = view_create();
	DatePicker *date = date_picker_create(DATE_PICKER_YEAR_MONTH_DAY | DATE_PICKER_HOUR_MINUTE);
	text_field_as_view(name)->sizing_rule_horizontal = SIZING_RULE_GROW;
	view_add_subview(content, text_field_as_view(name));
	view_add_subview(content, date_picker_as_view(date));
	view_add_subview(content, row);
	row->axis = AXIS_HORIZONTAL;
	row->spacing = 8;
	row->sizing_rule_horizontal = space->sizing_rule_horizontal = SIZING_RULE_GROW;
	view_add_subview(row, space);
	Button *cancel = add_button(row, "取消", -1, IMAGE_POSITION_LEADING), *create = add_button(row, "新建", -1, IMAGE_POSITION_LEADING);
	button_set_shortcut(cancel, SDLK_ESCAPE);
	button_set_shortcut(create, SDLK_RETURN);
	button_set_action(cancel, end_form, (void *)(intptr_t)WINDOW_RESPONSE_CANCEL, NULL);
	button_set_action(create, end_form, (void *)(intptr_t)WINDOW_RESPONSE_OK, NULL);
	view_layout(content);
	window_set_content_size(sheet, 300, row->y + row->height + 20);
	if (!window_begin_sheet(window, sheet, note_form, name, NULL)) window_close(sheet);
	view_release(space);
	view_release(row);
	view_release(date_picker_as_view(date));
	view_release(text_field_as_view(name));
}

static void show_files(Window *window, DialogKind kind) {
	FilePanel *panel = file_panel_create(kind == DIALOG_SAVE ? FILE_PANEL_SAVE : FILE_PANEL_OPEN);
	if (!panel) return;
	panel->allows_multiple_selection = kind == DIALOG_OPEN;
	panel->can_choose_directories = kind == DIALOG_OPEN_FOLDER;
	panel->can_choose_files = kind != DIALOG_OPEN_FOLDER;
	if (kind != DIALOG_OPEN_FOLDER) {
		file_panel_add_type(panel, "PNG", "png");
		file_panel_add_type(panel, "JPEG", "jpg;jpeg");
	}
	if (kind == DIALOG_OPEN) file_panel_set_message(panel, "可以选择几张图片");
	if (kind == DIALOG_SAVE) file_panel_set_file_name(panel, "未命名.png"); // 只选择位置，不会写入文件
	file_panel_show(panel, window, note_files, NULL, NULL);
	file_panel_release(panel);
}

static void show_alert(Window *window, DialogKind kind) {
	static const struct { const char *title, *message, *buttons[3]; AlertButtonRole roles[3]; } alerts[] = {
		[DIALOG_MESSAGE] = {"已经是最新版本", "现在使用的是 1.0。", {NULL}, {0}},
		[DIALOG_SAVE_CHANGES] = {"要保存对“未命名”所做的更改吗？", "如果不保存，更改将会丢失。", {"保存", "不保存", "取消"}, {ALERT_BUTTON_NORMAL, ALERT_BUTTON_DESTRUCTIVE, ALERT_BUTTON_CANCEL}},
		[DIALOG_REMOVE] = {"确定要删除“会议记录”吗？", "此操作无法撤销。", {"删除", "取消", NULL}, {ALERT_BUTTON_DESTRUCTIVE, ALERT_BUTTON_CANCEL}}
	};
	const int index = kind > DIALOG_REMOVE ? DIALOG_SAVE_CHANGES : kind;
	Alert *alert = alert_create(alerts[index].title, alerts[index].message);
	if (!alert) return;
	for (int i = 0; i < 3; i++) if (alerts[index].buttons[i]) alert_add_button(alert, alerts[index].buttons[i], alerts[index].roles[i]);
	if (kind == DIALOG_REMOVE) alert_set_style(alert, ALERT_STYLE_CRITICAL), alert_set_shows_suppression(alert, NULL);
	SDL_SetHint("ORIELUI_SYSTEM_ALERT", kind == DIALOG_DRAWN ? "0" : "1");
	alert_show(alert, kind == DIALOG_FREE ? NULL : window, note_alert, NULL, NULL);
	alert_release(alert);
}

static void SDLCALL show_dialog(Button *button, void *context) {
	const DialogKind kind = (DialogKind)(intptr_t)context;
	Window *window = window_find(view_get_window(button_as_view(button)));
	if (kind == DIALOG_SHEET) show_form(window);
	else if (kind > DIALOG_SHEET) show_files(window, kind);
	else show_alert(window, kind);
}

static void create_dialogs(View *panel) {
	static char *const titles[] = {"只有一个按钮", "询问是否保存", "确认删除", "单独的窗口", "Linux 上的样子", "表单", "打开图片…", "选择文件夹…", "保存为…"};
	panel->spacing = 10;
	View *row = NULL;
	for (int i = 0; i < (int)SDL_arraysize(titles); i++) {
		if (i % 3 == 0) row = add_stack(panel, AXIS_HORIZONTAL, 8);
		button_set_action(add_button(row, titles[i], -1, IMAGE_POSITION_LEADING), show_dialog, (void *)(intptr_t)i, NULL);
	}
}

// MARK: ---工具栏---
static void SDLCALL note_tool(Button *button, void *context) {
	(void)context;
	SDL_snprintf(demo.info_text, sizeof demo.info_text, "点了工具栏的“%s”", button_get_title(button));
	update_info();
}

static void SDLCALL note_tool_search(SearchField *search) {
	SDL_snprintf(demo.info_text, sizeof demo.info_text, "在工具栏中搜索“%s”", search->field.text);
	update_info();
}

static ToolbarItem *add_tool(Toolbar *toolbar, const char *label, IconName name) {
	View *icon = create_icon(name);
	ToolbarItem *item = toolbar_add_button(toolbar, label, icon, note_tool, NULL, NULL);
	view_release(icon);
	return item;
}

static void SDLCALL open_toolbar_window(Button *button, void *context) {
	(void)button;
	Window *window = window_create("会议记录", 760, 420, WINDOW_STYLE_TITLED | WINDOW_STYLE_RESIZABLE);
	Toolbar *toolbar = window ? toolbar_create() : NULL;
	if (!toolbar) return;
	window_set_content_min_size(window, 320, 200);
	add_tool(toolbar, "返回", ICON_LEFT)->is_navigational = true;
	add_tool(toolbar, "前进", ICON_RIGHT)->is_navigational = true;
	if (context) toolbar_set_subtitle(toolbar, "12 个项目");
	SegmentedControl *views = segmented_control_create(SEGMENT_SWITCH_TRACKING_SELECT_ONE);
	View *const icons[] = {create_icon(ICON_LIST), create_icon(ICON_GRID)};
	for (int i = 0; i < 2; i++) {
		segmented_control_add_segment(views, NULL, icons[i]);
		segmented_control_set_tool_tip(views, i, i ? "网格" : "列表");
		view_release(icons[i]);
	}
	segmented_control_set_control_size(views, CONTROL_SIZE_EXTRA_LARGE);
	segmented_control_set_selected(views, 0, true);
	toolbar_add_view(toolbar, "显示方式", segmented_control_as_view(views));
	view_release(segmented_control_as_view(views));
	toolbar_add_button(toolbar, "编辑", NULL, note_tool, NULL, NULL);
	toolbar_add_space(toolbar);
	add_tool(toolbar, "共享", ICON_SHARE);
	add_tool(toolbar, "新建", ICON_PLUS);
	add_tool(toolbar, "删除", ICON_TRASH);
	SearchField *search = search_field_create();
	text_field_set_placeholder(&search->field, "搜索");
	search->on_search = note_tool_search;
	toolbar_add_search_field(toolbar, "搜索", search);
	view_release(search_field_as_view(search));
	View *content = window_get_content_view(window);
	content->axis = AXIS_VERTICAL;
	view_add_subview(content, toolbar_as_view(toolbar));
	view_release(toolbar_as_view(toolbar));
	TextView *text = text_view_create("拖动上面的空白处移动窗口，双击缩放，再把窗口拖窄。");
	view_set_sizing_rules(text_view_as_view(text), SIZING_RULE_GROW, SIZING_RULE_GROW);
	view_add_subview(content, text_view_as_view(text));
	view_release(text_view_as_view(text));
	window_make_key_and_order_front(window);
}

static void create_toolbars(View *panel) {
	panel->spacing = 10;
	View *row = add_stack(panel, AXIS_HORIZONTAL, 8);
	button_set_action(add_button(row, "打开带工具栏的窗口", -1, IMAGE_POSITION_LEADING), open_toolbar_window, NULL, NULL);
	button_set_action(add_button(row, "有副标题", -1, IMAGE_POSITION_LEADING), open_toolbar_window, panel, NULL);
}

// MARK: ---小控件---
static void SDLCALL note_tokens(TokenField *field) {
	SDL_snprintf(demo.info_text, sizeof demo.info_text, "一共 %d 个标签", token_field_get_count(field));
	update_info();
}

static void create_token_fields(View *panel) {
	panel->spacing = 12;
	add_text(panel, "收件人", 11, FONT_WEIGHT_REGULAR, COLOR_SECONDARY_LABEL);
	TokenField *people = token_field_create(), *tags = token_field_create();
	token_field_set_tokens(people, (const char *const[]){"小明", "Alice", "设计组"}, 3);
	token_field_set_placeholder(tags, "添加标签，用逗号隔开");
	people->on_change = tags->on_change = note_tokens;
	view_add_subview(panel, token_field_as_view(people));
	add_text(panel, "标签", 11, FONT_WEIGHT_REGULAR, COLOR_SECONDARY_LABEL);
	view_add_subview(panel, token_field_as_view(tags));
	view_release(token_field_as_view(people));
	view_release(token_field_as_view(tags));
}

static void SDLCALL note_level(LevelIndicator *indicator) {
	SDL_snprintf(demo.info_text, sizeof demo.info_text, "改为 %.4g", indicator->value);
	update_info();
}

static void create_levels(View *panel) {
	static const struct { const char *title; LevelIndicatorStyle style; double value, max, warning, critical; bool editable; } levels[] = {
		{"剩余空间", LEVEL_INDICATOR_STYLE_CONTINUOUS_CAPACITY, 40, 100, 70, 90, false}, {"快满了", LEVEL_INDICATOR_STYLE_CONTINUOUS_CAPACITY, 80, 100, 70, 90, false}, {"满了", LEVEL_INDICATOR_STYLE_CONTINUOUS_CAPACITY, 95, 100, 70, 90, false},
		{"电量，可以拖动", LEVEL_INDICATOR_STYLE_DISCRETE_CAPACITY, 6, 10, 4, 2, true}, {"评分，可以点", LEVEL_INDICATOR_STYLE_RATING, 3, 5, 0, 0, true}
	};
	panel->spacing = 12;
	for (size_t i = 0; i < SDL_arraysize(levels); i++) {
		View *row = add_stack(panel, AXIS_HORIZONTAL, 12);
		row->alignment_y = 0.5f;
		row->sizing_rule_horizontal = SIZING_RULE_GROW;
		Label *title = add_text(row, (char *)levels[i].title, 13, FONT_WEIGHT_REGULAR, COLOR_LABEL);
		title->base.sizing_rule_horizontal = SIZING_RULE_FIXED;
		title->base.width = 100;
		LevelIndicator *level = level_indicator_create(levels[i].style);
		level->max_value = levels[i].max;
		level->on_change = note_level;
		level_indicator_set_value(level, levels[i].value);
		level_indicator_set_thresholds(level, levels[i].warning, levels[i].critical);
		level_indicator_set_editable(level, levels[i].editable);
		view_add_subview(row, level_indicator_as_view(level));
		view_release(level_indicator_as_view(level));
	}
}

// 几层固定的内容。
typedef struct BrowsedItem {
	const char *name;
	struct BrowsedItem *children;
	int count;
} BrowsedItem;

static BrowsedItem demo_covers[] = {{"封面.png", NULL, 0}, {"封面 2.png", NULL, 0}}, demo_work[] = {{"会议记录", NULL, 0}, {"图片", demo_covers, 2}, {"预算表", NULL, 0}},
	demo_home[] = {{"桌面", NULL, 0}, {"文稿", demo_work, 3}, {"下载", demo_covers, 2}, {"音乐", NULL, 0}}, demo_root = {NULL, demo_home, 4};

static int SDLCALL count_browsed(BrowserView *browser, void *item) {
	(void)browser;
	return item ? ((BrowsedItem *)item)->count : demo_root.count;
}

static void *SDLCALL get_browsed(BrowserView *browser, void *item, int index) {
	(void)browser;
	return &(item ? (BrowsedItem *)item : &demo_root)->children[index];
}

static const char *SDLCALL get_browsed_name(BrowserView *browser, void *item) {
	(void)browser;
	return ((BrowsedItem *)item)->name;
}

static View *SDLCALL get_browsed_icon(BrowserView *browser, void *item) {
	(void)browser;
	return create_icon(((BrowsedItem *)item)->count ? ICON_GRID : ICON_LIST);
}

// 路径栏跟着选中的一项改变。
static void SDLCALL show_browsed(BrowserView *browser, void *item) {
	PathControl *path = TO_VIEW(browser_view_as_view(browser)->next_sibling, PathControl);
	(void)item;
	path_control_remove_all_items(path);
	View *home = create_icon(ICON_STAR);
	path_control_add_item(path, "个人", home);
	view_release(home);
	for (int i = 0; i < browser->column_count; i++) {
		BrowsedItem *folder = browser_view_get_item(browser, i);
		if (!folder) break;
		View *icon = get_browsed_icon(browser, folder);
		path_control_add_item(path, folder->name, icon);
		view_release(icon);
	}
}

static void SDLCALL open_path(PathControl *path, int index) {
	SDL_snprintf(demo.info_text, sizeof demo.info_text, "点了路径栏的“%s”", path_control_get_title(path, index));
	update_info();
}

static void create_browsers(View *panel) {
	panel->spacing = 0;
	BrowserView *browser = browser_view_create();
	browser->child_count = count_browsed;
	browser->child_at = get_browsed;
	browser->title_for_item = get_browsed_name;
	browser->image_for_item = get_browsed_icon;
	browser->on_select = show_browsed;
	View *base = browser_view_as_view(browser);
	base->sizing_rule_vertical = SIZING_RULE_FIXED;
	base->height = 220;
	base->border = (Border){.width = 1, .color = COLOR_SEPARATOR};
	base->padding = (EdgeInset){1, 1, 1, 1};
	view_add_subview(panel, base);
	view_release(base);
	PathControl *path = path_control_create();
	path->on_select = open_path;
	view_add_subview(panel, path_control_as_view(path));
	view_release(path_control_as_view(path));
	browser_view_select_path(browser, (void *const[]){&demo_home[1], &demo_work[1]}, 2);
	show_browsed(browser, NULL);
}

// MARK: ---组件---
static const ControlPage pages[] = {
	{"checkbox", "复选框", "操作：点“全部通知”，再单独点下面三项，点标题也可以。按住不放，移到外面松开。再切换到别的应用。",
		"应看到：只选一部分时第一项为横线。立即切换，没有动画。移到外面松开不改变。切换到别的应用后变成灰色。", create_check_boxes, false},
	{"radio", "单选按钮", "操作：在每一组里点不同的选项，再点已经选中的一项。",
		"应看到：每一组始终只有一个选中，另一组不受影响。再点已经选中的不会取消。", create_radios, false},
	{"switch", "开关", "操作：点一下，再按住不放。按住向另一边拖，再拖回来。看不清时打开“慢放”。",
		"应看到：按住时滑块变大并变成玻璃，透出下面的轨道。拖过一半时弹到另一边，拖回来再弹回，松开后变回白色。", create_switches, true},
	{"slider", "滑块", "操作：拖动滑钮，再点轨道的别处，也可以点住接着拖。“大小”只能停在刻度上。竖着的上下拖。",
		"应看到：点轨道时滑钮滑过去，数值立即改变。按住时变成玻璃。按在滑钮的边上时不会跳动。“平衡”从中间开始填充。", create_sliders, true},
	{"progress", "进度条", "操作：连续点“加 10%”。取消“转圈”再打开。再切换到别的应用。",
		"应看到：进度平滑地变长。不确定的来回移动，前端清楚，后面渐淡。取消后停下，最右边的一个消失。没有激活时变成灰色。", create_indicators, true},
	{"button", "按钮", "操作：依次点每个按钮，按住时移到外面再松开。按回车。点两次“粗体”。再切换到别的应用。",
		"应看到：“保存”为强调色，按回车等于点它。“粗体”点一下变成强调色，再点恢复。切换到别的应用后都没有强调色。", create_buttons, false},
	{"popup", "下拉选择", "操作：点一下，选择一项。再按住不放，滑到另一项上松开。“操作”也试一次。",
		"应看到：选中的一项正好盖在按钮上，文字对齐，前面有对勾。“操作”的菜单在按钮下面。换选项时按钮的宽度不变。", create_pop_ups, false},
	{"segmented", "分段选择", "操作：点每一段，再按住拖到别的段，也移到外面松开。第二行可以选几个。",
		"应看到：按住的一段变深，松开才选中，移到外面松开不改变。第二行相邻的两段选中时连成一块。第三行点完恢复。", create_segments, false},
	{"stepper", "步进器", "操作：点上下箭头，再按住不放，滑到另一半，再滑到外面。把“不循环”加到 5。在“分钟”里输入数字后按回车。",
		"应看到：按住半秒后连续改变，滑到另一半马上反过来，滑到外面暂停。“不循环”到头的一半变浅。“不连续”松开才改变。", create_steppers, false},
	{"search", "搜索框", "操作：输入几个字后停下，再点右边的叉或者按 Esc。在“有菜单”里按回车，再点放大镜。",
		"应看到：停下后马上搜索，下面显示次数。清空后叉消失。按过回车的在菜单的最上面，选一条立即搜索。", create_searches, false},
	{"combobox", "组合框", "操作：点箭头，选择一项。再按住箭头，滑到另一项上松开。点输入框，按下键打开，上下键移动，回车或 Esc。",
		"应看到：列表可以超出窗口。指针经过时变成强调色。按 Esc 时文字不变。在“补全”里输入 M，自动补上 enlo。", create_combos, false},
	{"secure", "密码框", "操作：输入密码，双击，再按拷贝的快捷键，粘贴到“对照”中。按住 Option（Ctrl）加左右键。",
		"应看到：每个字是一个圆点。双击全选，不能拷贝，可以粘贴。按词移动时每次只移动一个字。", create_passwords, false},
	{"token", "标签输入框", "操作：在第二个里输入几个字再打逗号，中文的逗号也可以。按回车，按删除键。点两个标签之间再输入，拖动选中几个，再撤销。粘贴 a,b,c。",
		"应看到：逗号和回车之后变成标签，一次删除一个，撤销可以恢复。放不下时换行，高度跟着变。点别的地方之后，剩下的文字也变成标签。", create_token_fields, false},
	{"level", "电量和星级", "操作：看前三条的颜色。拖动电量，点星级的每一颗，再点一次最后一颗。用键盘切换到它之后按左右键。",
		"应看到：达到 70 为黄色，达到 90 为红色。电量相反，4 格以下为黄色，2 格以下为红色。点到哪一颗就亮到哪一颗，再点一次清空。", create_levels, false},
	{"browser", "多栏浏览和路径栏", "操作：点“下载”，再点里面的一项。按上下左右方向键。点下面路径栏中的一层。",
		"应看到：有内容的右边有箭头，选中后右边出现一栏，放不下时滚动过去。左方向键回到前一栏。路径栏跟着改变。", create_browsers, false},
	{"split", "分栏", "操作：拖动细线，拖到很窄时继续往左，再从左边拖出来。点按钮收起和展开。下面的上下拖动圆点。看不清时打开“慢放”。",
		"应看到：靠近细线时指针变成箭头。窄到一半以下时侧边栏向左移出去，拖出来又展开。按钮展开后恢复原来的宽度。", create_splits, true},
	{"tab", "标签页", "操作：点每个标签，再按住一个滑到另一个上松开。在一页里勾选，切换之后再切回来。",
		"应看到：选中的标签下面是一块玻璃，平滑地滑过去，内容立即改变。松开才切换。勾选的状态还在。", create_tabs, true},
	{"disclosure", "折叠", "操作：点箭头展开，再点里面的“格式”。点标题。展开“带动画”。",
		"应看到：箭头变成向下，下面的内容让开。点标题没有反应，与系统相同。“带动画”展开时平滑地让开，内容淡入。", create_disclosures, true},
	{"box", "分组框", "操作：看第一个有标题的、第二个没有标题的，以及最下面一行。",
		"应看到：标题在框的上面，字小一些。第二个框里每项之间有横线，最下面一行之间是竖线。", create_boxes, false},
	{"dialog", "对话框和文件", "操作：依次点每个按钮，再选其中一项，也按回车和 Esc。打开“表单”后，点后面的窗口，改名字和日期，再点“新建”。打开和保存文件时，选一个文件，再取消一次。",
		"应看到：对话框从窗口的上方出现，后面的窗口变暗，不能点。回车等于默认按钮，Esc 等于“取消”，“删除”要用鼠标点。下面显示点了哪一个，或者选择的文件名。“保存为”只选择位置，不会写入文件。", create_dialogs, false},
	{"toolbar", "窗口工具栏", "操作：打开窗口，点每个按钮，在搜索框里打字。拖动空白处和标题，再双击。把窗口慢慢拖窄，点右边的“»”，选“搜索”。切换到别的应用，再进入全屏。",
		"应看到：工具栏与标题栏合为一体，左边让出三个按钮。相邻的图标在同一块玻璃上。拖动空白处时窗口跟着移动，拖动按钮不会。变窄时搜索框先变短，再从后面开始收进“»”，在那里选“搜索”后展开。没有激活时标题变淡。", create_toolbars, false},
	{"popover", "弹出框", "操作：点前四个按钮，再点旁边空白处或按 Esc 关闭。打开“里面有输入框”，直接打字，试试中文输入法。把窗口移到屏幕边缘再打开。打开“慢放”，在动画途中关闭和再次打开。",
		"应看到：箭头指着按钮，打开时从箭头的尖端放大，关闭时缩回去，可以超出窗口。输入框自动开始输入。放不下时换到另一边。动画途中可以随时关闭或者再打开，从现在的大小继续。“由应用关闭”点外面不会关闭。系统设置中打开“减弱动态效果”后不再放大和缩小，只有淡入淡出。", create_popovers, true},
	{"date", "日期选择", "操作：点年、月、日，输入数字，按上下左右键，点步进器。点第二个的日期弹出月历。",
		"应看到：点到的一段变成强调色。12 月 31 日加一天变成 1 月 1 日。月历里选的日期立即显示在上面，弹出时仍然可以直接输入。顺序与系统设置相同。", create_date_pickers, false},
	{"calendar", "月历和时钟", "操作：点一天，按方向键，点右上角的箭头和圆点。在第二个里拖动选择几天，再按住 Shift 点另一天。拖动时钟的三根针，转过 12 点，再点“上午”。",
		"应看到：有焦点时选中的日期为强调色，否则为灰色。今天的数字为强调色。圆点回到选中的月份。选中的几天连成一片。时针跟着分针慢慢移动，转过 12 点时进位，“上午”变成“下午”。", create_calendars, false},
	{"color", "颜色选择", "操作：点每一个颜色，在色板上滑动，点“显示颜色…”。在颜色面板里依次切换五页：拖动色轮，输入数值，搜索名称，在光谱上滑动，再把一张图片拖进去，指针划过铅笔。点吸管，点屏幕上任何地方。把左下角的颜色拖进右边的格子，拖到另一格，选中后按删除键。把一个颜色拖到另一个颜色上。打开面板后点色轮，再直接打字。拖动面板的边缘，在每一页都试一次。",
		"应看到：指针下面的颜色外面有一圈白边。拖动时颜色立即变化。使用颜色面板时，第一个的外圈变成强调色。几页一样高。指针下面的铅笔升高，上面显示名称。收藏的颜色点一下就能使用。面板一直在最前面，只有点里面的输入框时才接收键盘。面板变大时色轮、滑块和铅笔跟着变大，收藏的格子变多。", create_color_wells, false},
	{"table", "多列表格", "操作：点标题排序，拖动标题换位置，拖动分隔线改变宽度，双击分隔线。按住 Command 或 Shift 选择几行，双击一行。",
		"应看到：排序的一列有箭头，标题加粗。拖动时其他列平滑地让开。选中的几行连在一起。两千行滚动流畅。", create_tables, false},
	{"outline", "树形列表", "操作：点三角展开和收起，按住 Option 再点。选中一行后按左右方向键。",
		"应看到：展开时下面的行平滑地让开。收起再展开，里面还是原来的样子。左方向键先收起，再到外层。", create_outlines, true},
	{"text", "多行输入框", "操作：在第一个里打字，试试中文输入法。按上下键经过空行，双击选词再拖动，三击选一段，拖到边缘之外。载入五万行后滚动和输入。在第二个里打很多行，再按回车。选中几个字，按住一会儿再拖到别处，也拖到第二个里，再按住 Option 拖一次。右键点一个词，依次试查询、翻译、共享，以及“转换”和“语音”中的各项，转换之后撤销。在第一个里依次打 \"你好\"、a -- b、www.apple.com、I recieve it，每次后面打一个空格，再到右键菜单的“替换”和“拼写和语法”里关掉几项。",
		"应看到：选中几行时底色铺满到右边。光标总是看得见。五万行滚动和输入都流畅。拖动时指针下面是选中的文字，放下的地方有光标，在自己里面为移动，按住 Option 为复制，按一次撤销就能恢复。右键菜单与系统的输入框相同，弹出的内容指着选中的文字。转换大小写保留样式，按一次撤销就能恢复。打完空格后引号变成弯的，-- 变成破折号，网址变成链接，拼错的词改正，按一次撤销就能换回来。第二个的高度跟随内容，五行之后才滚动。最后一个可以选择，不能修改。", create_text_views, false},
	{"richtext", "富文本", "操作：选中几个字，点上面的按钮，或者按 Command-B、I、U，再试右键菜单“字体”里的高亮标记和显示颜色。在列表里回车、按 Tab。点链接和开关，把它们删掉再撤销。按住 Command 再选几处，按住 Option 拖动，然后打字。在下面的代码里打 return。",
		"应看到：样式立即改变，可以撤销。列表自动编号，空的一项再回车时结束。几处同时输入。代码的关键字有颜色，不换行，可以横向滚动。", create_rich_texts, false},
	{"texttable", "表格和断字", "操作：在表格中打字、按 Tab 和上下方向键，选中几格后删除，点上面的按钮，再撤销。拖动格子之间的线。点一格，再点“插入”，在里面的表格中打字。从网页、Word、备忘录或 Excel 拷贝一段，粘贴进来，再拷贝到其他应用。",
		"应看到：表格随内容变高，删除时格子保留。指针在线上时变成左右箭头，只有两边的两列改变宽度。格子里的表格让这一行变高，Tab 依次经过里外的每一格。粘贴后样式、列表、表格和图片都在，按 Command-Option-Shift-V 时只有文字。下面的英文单词在行尾断开，带连字符。", create_text_tables, false},
	{"find", "查找和拼写", "操作：点一下文字，按 Command-F，输入 fox，按回车和 Shift-回车，点放大镜换选项，按 Esc。再按 Command-G。按 Command-Option-F，换成 cat，点“替换”和“全部”，再撤销。点放大镜里的“插入匹配符”，选“任何字词的字符”，前面打 the 和空格。右键点有红点的词，选一个建议。在末尾打一个拼错的词，再按空格。",
		"应看到：边输入边查找，其他文字变暗，当前的一处为黄色，放大一下再缩回，右边显示一共几处。到末尾之后中间出现箭头，从头继续。关闭之后当前的一处被选中。全部替换只需要撤销一次。匹配符写成 ⟨任何字词的字符⟩，按一次删除键整个去掉。拼错的词下面有红点，语法有问题的为绿点，离开这个词之后才出现。", create_finders, false},
	{"article", "文章", "操作：点一下文字，按上下方向键，再按住不放。按 PageDown、End 和 Home，按住 Option 或 Command 再按上下。滚动的途中转动滚轮。",
		"应看到：每按一次平滑地移动一小段，按住时匀速滚动，松开后慢慢停下，到头时轻轻弹一下。滚轮立即接管。每一段的左右两边都对齐，最后一行除外。最上面的阿拉伯文和希伯来文靠右。", create_articles, false}
};

static void SDLCALL toggle_slow(Button *button, void *context) {
	(void)context;
	demo.slow = button_get_state(button) == CONTROL_STATE_ON;
}

static void show_page(const ControlPage *page) {
	View *detail = demo.detail;
	while (detail->first_child) view_destroy(detail->first_child);
	demo.changes = demo.panel_count = 0;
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
	if (page->animates) button_set_action(add_check_box(detail, "慢放 10 倍", CONTROL_STATE_OFF), toggle_slow, NULL, NULL);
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
	label_set_text(TO_VIEW(cell->first_child, Label), pages[row].title);
	return cell;
}

static void SDLCALL select_row(TableView *table, int row) {
	(void)table;
	show_page(&pages[row]);
}

static void SDLCALL note_closed(Window *window) {
	(void)window;
	demo.closed = true;
}

static Window *open_window(const char *name) {
	static const WindowDelegate delegate = {.will_close = note_closed};
	Window *window = window_create("组件", 880, 832, WINDOW_STYLE_TITLED | WINDOW_STYLE_RESIZABLE);
	if (!window) return NULL;
	window_set_delegate(window, &delegate, NULL, NULL);
	window_set_content_min_size(window, 780, 660);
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
	view_release(&list->base);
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
	return window;
}

// 慢放时，动画使用的时间走得更慢。关闭后直接回到现在的时间，正在播放的动画会立即结束。
static Uint64 get_shown_time(Uint64 now) {
	Uint64 passed = demo.real_time ? now - demo.real_time : 0;
	demo.shown_time = demo.slow ? demo.shown_time + passed / SLOWDOWN : now;
	demo.real_time = now;
	return demo.shown_time;
}

int control_demo_run(const char *name) {
	Window *window = SDL_Init(SDL_INIT_VIDEO) && font_manager_init() ? open_window(name) : NULL;
	if (!window) {
		SDL_Log("%s", SDL_GetError());
		return 1;
	}
	// 自己写主循环，才能改变动画使用的时间。一般使用 application_run。
	bool running = true;
	for (Uint64 next = 0; running && !demo.closed;) { // 颜色面板还开着时，关闭主窗口也退出
		Uint64 now = get_shown_time(renderer_wait_frame(window->renderer, next));
		SDL_Event event;
		while (SDL_PollEvent(&event)) {
			if (event.type == SDL_EVENT_QUIT) running = false;
			else application_send_event(&event);
		}
		next = VIEW_UPDATE_NEVER;
		application_update_windows(now, &next);
		if (next != VIEW_UPDATE_NEVER) next += demo.real_time - demo.shown_time;
	}
	window_close_all();
	font_manager_deinit();
	SDL_Quit();
	return 0;
}
