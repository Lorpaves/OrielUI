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
	bool slow;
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
	{"split", "分栏", "操作：拖动细线，拖到很窄时继续往左，再从左边拖出来。点按钮收起和展开。下面的上下拖动圆点。看不清时打开“慢放”。",
		"应看到：靠近细线时指针变成箭头。窄到一半以下时侧边栏向左移出去，拖出来又展开。按钮展开后恢复原来的宽度。", create_splits, true},
	{"tab", "标签页", "操作：点每个标签，再按住一个滑到另一个上松开。在一页里勾选，切换之后再切回来。",
		"应看到：选中的标签下面是一块玻璃，平滑地滑过去，内容立即改变。松开才切换。勾选的状态还在。", create_tabs, true},
	{"disclosure", "折叠", "操作：点箭头展开，再点里面的“格式”。点标题。展开“带动画”。",
		"应看到：箭头变成向下，下面的内容让开。点标题没有反应，与系统相同。“带动画”展开时平滑地让开，内容淡入。", create_disclosures, true},
	{"box", "分组框", "操作：看第一个有标题的、第二个没有标题的，以及最下面一行。",
		"应看到：标题在框的上面，字小一些。第二个框里每项之间有横线，最下面一行之间是竖线。", create_boxes, false}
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

static bool open_window(const char *name) {
	Window *window = window_create("组件", 800, 660, WINDOW_STYLE_TITLED | WINDOW_STYLE_RESIZABLE);
	if (!window) return false;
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
