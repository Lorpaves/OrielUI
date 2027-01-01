#include "SegmentedControl.h"
#include "ControlDraw.h"
#include "Foundation/utils.h"
#include "Graphics/SystemColor.h"
#include "Label.h"
#include <stdlib.h>

// 以下从 macOS 27 的 NSSegmentedControl 的图层读取，其余与按钮相同。
#define LINE_INSET 5.0f               // 没有选中的两段之间，竖线到上下边缘的距离
#define JOINED_LINE_COLOR ((SDL_Color){0, 0, 0, 32}) // 相邻的两段都选中时，中间的线
#define DISABLED_OPACITY 0.5f         // 关闭后，选中的一段的不透明度

typedef struct Segment {
	View base;
	Label label;
	View *image; // 没有时为 NULL
	bool enabled, selected;
} Segment;

static Segment *get_segment(const SegmentedControl *control, int index) {
	View *view = index >= 0 ? control->base.first_child : NULL;
	while (view && index-- > 0) view = view->next_sibling;
	return view ? TO_VIEW(view, Segment) : NULL;
}

static int get_index(const Segment *segment) {
	int index = 0;
	for (const View *view = segment->base.prev_sibling; view; view = view->prev_sibling) index++;
	return index;
}

static bool is_pressed(const SegmentedControl *control, const Segment *segment) {
	return segment && get_segment(control, control->pressed_segment) == segment;
}

// MARK: ---一段---
static bool fills(const SegmentedControl *control, const Segment *segment) {
	return segment->selected || is_pressed(control, segment);
}

static bool draw_background(const SegmentedControl *control, const Segment *segment, ViewDrawContext *ctx) {
	const View *view = &segment->base;
	const float radius = control->base.corner_radius.top_left;
	const Segment *previous = view->prev_sibling ? TO_VIEW(view->prev_sibling, Segment) : NULL, *next = view->next_sibling ? TO_VIEW(view->next_sibling, Segment) : NULL;
	const bool pressed = is_pressed(control, segment), joins_left = previous && previous->selected && segment->selected, joins_right = next && next->selected && segment->selected;
	View part = {
		.x = view->x, .y = control->base.y, .width = view->width, .height = control->base.height, .opacity = control->enabled ? 1 : DISABLED_OPACITY,
		.corner_radius = {joins_left ? 0 : radius, joins_right ? 0 : radius, joins_left ? 0 : radius, joins_right ? 0 : radius}
	};
	if (segment->selected) {
		part.background = background_color(control_get_selected_color(pressed, view_window_is_active(ctx), ctx->dark));
		if (!view_draw_background(&part, ctx)) return false;
	} else if (pressed) { // 先再加一层底色
		part.background = background_color(COLOR_FILL);
		if (!view_draw_background(&part, ctx)) return false;
		part.background = background_color(COLOR_QUATERNARY_LABEL);
		if (!view_draw_background(&part, ctx)) return false;
	}
	if (!previous) return true;
	if (joins_left) return control_draw_shape((SDL_FRect){view->x, part.y, 1, part.height}, 0, JOINED_LINE_COLOR, ctx);
	if (fills(control, previous) || fills(control, segment)) return true;
	const SDL_Color line = ctx->dark ? (SDL_Color){255, 255, 255, 64} : (SDL_Color){0, 0, 0, 59}; // 系统用两层叠加，合成后的结果
	return control_draw_shape((SDL_FRect){view->x, part.y + LINE_INSET, 1, part.height - LINE_INSET * 2}, 0, line, ctx);
}

static bool SDLCALL draw_segment(const View *view, ViewDrawContext *ctx) {
	const Segment *segment = TO_VIEW(view, Segment);
	const SegmentedControl *control = TO_VIEW(view->parent, SegmentedControl);
	if (!draw_background(control, segment, ctx)) return false;
	// 只影响自己的文字和图标。
	const bool enabled = control->enabled && segment->enabled;
	if (segment->selected && view_window_is_active(ctx)) {
		ctx->label_color = control_get_mark_color((ControlFill){.accented = true, .enabled = true}, ctx->dark);
		if (!enabled) ctx->opacity *= DISABLED_OPACITY;
	} else {
		ctx->label_color = enabled ? COLOR_LABEL : COLOR_TERTIARY_LABEL;
	}
	return true;
}

static void SDLCALL deinit_segment(View *view) {
	label_deinit(&TO_VIEW(view, Segment)->label); // 图标随子视图释放
}

static void SDLCALL get_segment_accessibility(const View *view, AccessibilityElement *element) {
	static const AccessibilityRole roles[] = {
		[SEGMENT_SWITCH_TRACKING_SELECT_ONE] = ACCESSIBILITY_ROLE_RADIO_BUTTON, [SEGMENT_SWITCH_TRACKING_SELECT_ANY] = ACCESSIBILITY_ROLE_CHECK_BOX, [SEGMENT_SWITCH_TRACKING_MOMENTARY] = ACCESSIBILITY_ROLE_BUTTON
	};
	const Segment *segment = TO_VIEW(view, Segment);
	const SegmentedControl *control = TO_VIEW(view->parent, SegmentedControl);
	const char *label = label_get_text(&segment->label);
	element->role = roles[control->tracking_mode];
	element->label = label && *label ? label : view->tool_tip; // 只有图标的一段
	element->value = segment->selected;
	element->selected = segment->selected;
	element->enabled = control->enabled && segment->enabled;
}

static const ViewClass segment_class = {.draw_content = draw_segment, .get_drawn_bounds = view_draws_nearby, .get_accessibility = get_segment_accessibility, .deinit = deinit_segment};

static void update_segment(Segment *segment, ControlSize size) {
	const ControlBezelMetrics *bezel = control_get_bezel_metrics(size);
	const char *title = label_get_text(&segment->label);
	const bool titled = title && *title;
	const float padding = titled ? bezel->padding : bezel->icon_padding;
	segment->base.padding = (EdgeInset){.left = padding, .right = padding};
	segment->base.min_height = bezel->height;
	segment->base.spacing = titled && segment->image ? CONTROL_ICON_GAP : 0;
	label_set_font(&segment->label, bezel->font_size, FONT_WEIGHT_REGULAR);
	if (segment->image) control_set_icon_size(segment->image, size);
}

// MARK: ---布局---
static bool SDLCALL layout_subviews(View *view, LayoutStep step) {
	const SegmentedControl *control = TO_VIEW(view, SegmentedControl);
	if (step == LAYOUT_WIDTH && control->segment_count) {
		float total = 0;
		for (const View *child = view->first_child; child; child = child->next_sibling) total += child->width;
		float extra = (view->width - total) / (float)control->segment_count; // 平均分给每一段
		for (View *child = view->first_child; child; child = child->next_sibling) child->width = SDL_max(0, child->width + extra);
	}
	float x = view->x;
	for (View *child = view->first_child; child; child = child->next_sibling) {
		if (step == LAYOUT_HEIGHT) child->height = view->height;
		if (step == LAYOUT_POSITION) child->x = x, child->y = view->y;
		x += child->width;
	}
	return true;
}

static bool SDLCALL focus_ring_mask_bounds(const View *view, SDL_FRect *bounds, float *corner_radius) {
	const SegmentedControl *control = TO_VIEW(view, SegmentedControl);
	const Segment *segment = get_segment(control, control->focused_segment);
	if (!segment) return false;
	*bounds = (SDL_FRect){segment->base.x, view->y, segment->base.width, view->height};
	*corner_radius = view->corner_radius.top_left;
	return true;
}

static void SDLCALL get_accessibility(const View *view, AccessibilityElement *element) {
	const SegmentedControl *control = TO_VIEW(view, SegmentedControl);
	const Segment *segment = get_segment(control, control->selected_segment);
	element->role = control->tracking_mode == SEGMENT_SWITCH_TRACKING_SELECT_ONE ? ACCESSIBILITY_ROLE_RADIO_GROUP : ACCESSIBILITY_ROLE_GROUP;
	element->label = segment && control->tracking_mode == SEGMENT_SWITCH_TRACKING_SELECT_ONE ? label_get_text(&segment->label) : NULL; // 其他的由每一段说明
	element->value = control->selected_segment;
	element->enabled = control->enabled;
}

static const ViewClass control_class = {
	.layout_subviews = layout_subviews, .get_drawn_bounds = view_draws_nearby, .focus_ring_mask_bounds = focus_ring_mask_bounds, .get_accessibility = get_accessibility
};

// MARK: ---响应---
// location 处可以点击的一段，没有时为 -1。
static int find_segment(const SegmentedControl *control, SDL_FPoint location) {
	const View *view = &control->base;
	int index = 0;
	if (!view_contains(view, location)) return -1;
	for (const View *child = view->first_child; child; child = child->next_sibling, index++) {
		if (location.x >= child->x && location.x < child->x + child->width) return TO_VIEW(child, Segment)->enabled ? index : -1;
	}
	return -1;
}

static void set_pressed(SegmentedControl *control, int index) {
	if (index == control->pressed_segment) return;
	control->pressed_segment = index;
	view_set_needs_display(&control->base);
}

static void click(SegmentedControl *control, int index) {
	const Segment *segment = get_segment(control, index);
	if (!segment || !segment->enabled) return;
	if (control->tracking_mode == SEGMENT_SWITCH_TRACKING_SELECT_ONE) segmented_control_set_selected(control, index, true);
	if (control->tracking_mode == SEGMENT_SWITCH_TRACKING_SELECT_ANY) segmented_control_set_selected(control, index, !segment->selected);
	control->focused_segment = index;
	if (control->on_change) control->on_change(control, index); // 里面可能释放 control
}

static bool SDLCALL touch_began(View *view, Touch *touch) {
	SegmentedControl *control = TO_VIEW(view, SegmentedControl);
	control->tracking = control->enabled;
	if (control->enabled) set_pressed(control, find_segment(control, touch_get_location(touch, view)));
	return true; // 关闭后仍然挡住后面的视图
}

static void SDLCALL touch_moved(View *view, Touch *touch) {
	SegmentedControl *control = TO_VIEW(view, SegmentedControl);
	if (control->tracking) set_pressed(control, find_segment(control, touch_get_location(touch, view)));
}

static void SDLCALL touch_cancelled(View *view, Touch *touch) {
	(void)touch;
	SegmentedControl *control = TO_VIEW(view, SegmentedControl);
	control->tracking = false;
	set_pressed(control, -1);
}

static void SDLCALL touch_ended(View *view, Touch *touch) {
	SegmentedControl *control = TO_VIEW(view, SegmentedControl);
	touch_moved(view, touch);
	int index = control->pressed_segment;
	touch_cancelled(view, touch);
	click(control, index);
}

// 手指竖直移动时改为滚动，横向时继续换段。
static bool SDLCALL can_cancel_tracking(View *view, const Touch *touch, bool vertical) {
	(void)view;
	(void)touch;
	return vertical;
}

static bool SDLCALL press_began(View *view, const KeyPress *press) {
	SegmentedControl *control = TO_VIEW(view, SegmentedControl);
	if (!view->is_first_responder || !control->enabled || control->tracking || press->modifiers & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI)) return false;
	if (press->key == SDLK_SPACE) {
		if (!press->repeats) click(control, control->focused_segment);
		return true;
	}
	if (press->key != SDLK_LEFT && press->key != SDLK_RIGHT) return false;
	int step = press->key == SDLK_RIGHT ? 1 : -1, index = control->focused_segment + step;
	while (index >= 0 && index < control->segment_count && !get_segment(control, index)->enabled) index += step; // 跳过关闭的
	if (index < 0 || index >= control->segment_count) return true;
	control->focused_segment = index;
	view_set_needs_display(view);
	if (control->tracking_mode == SEGMENT_SWITCH_TRACKING_SELECT_ONE) click(control, index);
	return true;
}

static bool SDLCALL can_become_first_responder(const View *view) {
	const SegmentedControl *control = TO_VIEW(view, SegmentedControl);
	return control->enabled && control->segment_count;
}

static const ViewResponder responder = {
	.touch_began = touch_began, .touch_moved = touch_moved, .touch_ended = touch_ended, .touch_cancelled = touch_cancelled, .can_cancel_tracking = can_cancel_tracking,
	.accepts_first_mouse = view_always_accepts_first_mouse, .press_began = press_began, .can_become_first_responder = can_become_first_responder
};

// MARK: ---内容---
int segmented_control_add_segment(SegmentedControl *control, const char *label, View *image) {
	Segment *segment = calloc(1, sizeof *segment);
	if (!segment) return -1;
	View *base = &segment->base;
	view_init(base);
	view_manage_allocation(base);
	base->view_class = &segment_class;
	base->axis = AXIS_HORIZONTAL;
	base->alignment_x = base->alignment_y = 0.5f;
	segment->enabled = true;
	segment->image = image;
	if (!label_init(&segment->label, label)) {
		free(segment);
		return -1;
	}
	segment->label.text_color = COLOR_LABEL;
	segment->label.max_lines = 1;
	if (image) view_add_subview(base, image);
	view_add_subview(base, &segment->label.base);
	update_segment(segment, control->control_size);
	view_add_subview(&control->base, base);
	view_release(base);
	return control->segment_count++;
}

void segmented_control_remove_all_segments(SegmentedControl *control) {
	while (control->base.first_child) view_destroy(control->base.first_child);
	control->segment_count = control->focused_segment = 0;
	control->selected_segment = control->pressed_segment = -1;
}

void segmented_control_set_selected(SegmentedControl *control, int index, bool selected) {
	Segment *segment = get_segment(control, index);
	if (!segment || (selected && control->tracking_mode == SEGMENT_SWITCH_TRACKING_MOMENTARY)) return;
	for (View *view = control->base.first_child; view && selected && control->tracking_mode == SEGMENT_SWITCH_TRACKING_SELECT_ONE; view = view->next_sibling) {
		TO_VIEW(view, Segment)->selected = false;
	}
	segment->selected = selected;
	if (selected) control->selected_segment = control->focused_segment = index;
	else if (control->selected_segment == index) { // 改为还选中的一段
		control->selected_segment = -1;
		for (View *view = control->base.first_child; view; view = view->next_sibling) {
			if (TO_VIEW(view, Segment)->selected) control->selected_segment = get_index(TO_VIEW(view, Segment));
		}
	}
	view_set_needs_display(&control->base);
}

bool segmented_control_is_selected(const SegmentedControl *control, int index) {
	const Segment *segment = get_segment(control, index);
	return segment && segment->selected;
}

void segmented_control_set_enabled(SegmentedControl *control, bool enabled) {
	control->enabled = enabled;
	view_set_needs_display(&control->base);
}

void segmented_control_set_segment_enabled(SegmentedControl *control, int index, bool enabled) {
	Segment *segment = get_segment(control, index);
	if (segment) segment->enabled = enabled;
	view_set_needs_display(&control->base);
}

bool segmented_control_set_tool_tip(SegmentedControl *control, int index, const char *tool_tip) {
	Segment *segment = get_segment(control, index);
	return segment && view_set_tool_tip(&segment->base, tool_tip);
}

void segmented_control_set_control_size(SegmentedControl *control, ControlSize size) {
	const ControlBezelMetrics *bezel = control_get_bezel_metrics(size);
	const float radius = bezel->corner_radius;
	control->control_size = size;
	control->base.corner_radius = (CornerRadii){radius, radius, radius, radius};
	control->base.min_height = bezel->height;
	for (View *view = control->base.first_child; view; view = view->next_sibling) update_segment(TO_VIEW(view, Segment), size);
	view_set_needs_layout(&control->base);
}

// MARK: ---LifeCycle---
void segmented_control_init(SegmentedControl *control, SegmentSwitchTracking tracking_mode) {
	*control = (SegmentedControl){.tracking_mode = tracking_mode, .enabled = true, .selected_segment = -1, .pressed_segment = -1};
	View *base = &control->base;
	view_init(base);
	base->view_class = &control_class;
	base->responder = &responder;
	base->axis = AXIS_HORIZONTAL;
	base->background = background_color(COLOR_FILL);
	base->focus_rule = FOCUS_SYSTEM;
	segmented_control_set_control_size(control, CONTROL_SIZE_REGULAR);
}

SegmentedControl *segmented_control_create(SegmentSwitchTracking tracking_mode) {
	SegmentedControl *control = calloc(1, sizeof *control);
	if (!control) return NULL;
	segmented_control_init(control, tracking_mode);
	view_manage_allocation(&control->base);
	return control;
}
