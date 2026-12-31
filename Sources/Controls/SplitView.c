#include "SplitView.h"
#include "ControlDraw.h"
#include <float.h>
#include <stdlib.h>

// 以下从 macOS 27 的 NSSplitView 和 NSSplitViewItem 中读取。
#define THIN_WIDTH 1.0f
#define THICK_WIDTH 9.0f
#define THIN_OUTSET 2.0f // 细线两边多宽以内也可以拖动，见 _effectiveFrameForDrawnFrame:ofDividerAtIndex:
#define DOT_SIZE 6.0f
#define DEFAULT_PRIORITY 250.0f
#define SIDEBAR_PRIORITY 260.0f
#define SIDEBAR_MINIMUM 144.0f
#define COLLAPSE_TIME 0.25f
#define COLLAPSE_ANIMATION ANIMATION_EASE_IN_OUT(COLLAPSE_TIME)
// 以下没有公开的数值。
#define EDGE_WIDTH 5.0f    // 收起之后，从边上多宽以内可以拖出来，与细线可以拖动的宽度相同
#define FINGER_OUTSET 10.0f

static const char item_key; // 只使用地址

// MARK: ---每一栏---
static SplitItem *find_item(View *view) {
	return view ? view_get_associated_object(view, &item_key) : NULL;
}

// 没有时创建，如直接用 view_add_subview 添加的视图。
static SplitItem *prepare_item(View *view) {
	SplitItem *item = find_item(view);
	if (item) return item;
	item = SDL_calloc(1, sizeof *item);
	if (!item) return NULL;
	*item = (SplitItem){.view = view, .holding_priority = DEFAULT_PRIORITY};
	view->clip_to_bounds = true;
	return view_set_associated_object(view, &item_key, item, SDL_free) ? item : NULL;
}

static bool is_shown(const View *view) {
	const SplitItem *item = view_get_associated_object(view, &item_key);
	return !view->hidden && !(item && item->collapsed);
}

static View *next_shown(View *view) {
	while (view && !is_shown(view)) view = view->next_sibling;
	return view;
}

static View *previous_shown(View *view) {
	while (view && !is_shown(view)) view = view->prev_sibling;
	return view;
}

// MARK: ---方向---
static bool is_horizontal(const SplitView *split) {
	return split->base.axis == AXIS_HORIZONTAL;
}

static float get_divider(const SplitView *split) {
	return split->divider_style == SPLIT_DIVIDER_THICK ? THICK_WIDTH : THIN_WIDTH;
}

static float get_length(const SplitView *split) {
	const View *view = &split->base;
	return is_horizontal(split) ? view->width - view->padding.left - view->padding.right : view->height - view->padding.top - view->padding.bottom;
}

// 第一栏的起点，坐标与子视图的 x 或 y 相同。
static float get_start(const SplitView *split) {
	const View *view = &split->base;
	return is_horizontal(split) ? view->x + view->padding.left : view->y + view->padding.top;
}

static float along(const SplitView *split, SDL_FPoint point) {
	return is_horizontal(split) ? point.x : point.y;
}

static float get_position(const SplitView *split, const View *view) {
	return is_horizontal(split) ? view->x : view->y;
}

// MARK: ---分配大小---
static float clamp_thickness(const SplitItem *item, float thickness) {
	if (item->maximum_thickness > 0) thickness = SDL_min(thickness, item->maximum_thickness);
	return SDL_max(thickness, SDL_max(item->minimum_thickness, 0));
}

static bool can_change(const SplitItem *item, float delta) {
	return !item->pinned && (delta > 0 ? item->maximum_thickness <= 0 || item->thickness < item->maximum_thickness - 0.01f : item->thickness > item->minimum_thickness + 0.01f);
}

// 把 delta 分给数值最小的一组，返回还剩下多少。
static float change_group(SplitView *split, float delta) {
	float priority = FLT_MAX, total = 0, rest = delta;
	int count = 0;
	for (View *view = next_shown(split->base.first_child); view; view = next_shown(view->next_sibling)) {
		const SplitItem *item = find_item(view);
		if (item && can_change(item, delta)) priority = SDL_min(priority, item->holding_priority);
	}
	for (View *view = next_shown(split->base.first_child); view; view = next_shown(view->next_sibling)) {
		const SplitItem *item = find_item(view);
		if (!item || !can_change(item, delta) || item->holding_priority > priority) continue;
		total += item->thickness;
		count++;
	}
	if (!count) return delta;
	for (View *view = next_shown(split->base.first_child); view; view = next_shown(view->next_sibling)) {
		SplitItem *item = find_item(view);
		if (!item || !can_change(item, delta) || item->holding_priority > priority) continue;
		const float before = item->thickness;
		item->thickness = clamp_thickness(item, before + delta * (total > 0 ? before / total : 1 / (float)count));
		rest -= item->thickness - before;
	}
	return rest;
}

static void distribute(SplitView *split) {
	int count = 0, unsized = 0;
	float used = 0;
	for (View *view = next_shown(split->base.first_child); view; view = next_shown(view->next_sibling)) {
		SplitItem *item = prepare_item(view);
		if (!item) continue;
		count++;
		if (!item->sized && item->thickness <= 0) {
			const bool fixed = (is_horizontal(split) ? view->sizing_rule_horizontal : view->sizing_rule_vertical) == SIZING_RULE_FIXED;
			item->thickness = fixed ? is_horizontal(split) ? view->width : view->height : 0;
			if (!fixed) unsized++;
		}
		if (item->sized || item->thickness > 0) used += item->thickness = clamp_thickness(item, item->thickness);
	}
	if (!count) return;
	const float available = SDL_max(0, get_length(split) - get_divider(split) * (float)(count - 1));
	if (available <= 0) return; // 还没有大小
	const float share = unsized ? SDL_max(0, available - used) / (float)unsized : 0;
	for (View *view = next_shown(split->base.first_child); view; view = next_shown(view->next_sibling)) {
		SplitItem *item = find_item(view);
		if (!item) continue;
		if (!item->sized && item->thickness <= 0) used += item->thickness = clamp_thickness(item, share);
		item->sized = true;
	}
	float delta = available - used;
	for (int pass = 0; pass < count * 2 && SDL_fabsf(delta) > 0.01f; pass++) {
		const float rest = change_group(split, delta);
		if (rest == delta) break;
		delta = rest;
	}
	// 都到了限制，仍然放不下或者填不满：放不下时一起缩小，填不满时由最后一栏超出。
	View *last = previous_shown(split->base.last_child);
	for (View *view = next_shown(split->base.first_child); view; view = next_shown(view->next_sibling)) {
		SplitItem *item = find_item(view);
		if (!item) continue;
		if (delta < -0.01f && available - delta > 0) item->thickness *= available / (available - delta);
		if (delta > 0.01f && view == last) item->thickness += delta;
		item->pinned = false;
	}
}

// MARK: ---布局---
// 收起的一栏在哪一边的外面：-1 为开头，1 为末尾，0 为在中间，直接消失。
static int get_side(View *view) {
	if (!previous_shown(view->prev_sibling)) return -1;
	return next_shown(view->next_sibling) ? 0 : 1;
}

static bool SDLCALL layout_subviews(View *view, LayoutStep step) {
	SplitView *split = TO_VIEW(view, SplitView);
	const bool horizontal = is_horizontal(split);
	const EdgeInset *padding = &view->padding;
	if (step == LAYOUT_PREPARE) return true;
	if (step == (horizontal ? LAYOUT_WIDTH : LAYOUT_HEIGHT)) distribute(split);
	const float divider = get_divider(split), start = get_start(split);
	float position = start;
	for (View *child = view->first_child; child; child = child->next_sibling) {
		const SplitItem *item = find_item(child);
		const float thickness = item ? item->thickness : 0;
		if (step == LAYOUT_WIDTH) child->width = horizontal ? thickness : SDL_max(0, view->width - padding->left - padding->right);
		if (step == LAYOUT_HEIGHT) child->height = horizontal ? SDL_max(0, view->height - padding->top - padding->bottom) : thickness;
		if (step != LAYOUT_POSITION) continue;
		const bool shown = is_shown(child);
		const float at = shown ? position : get_side(child) > 0 ? start + get_length(split) + divider : start - divider - thickness;
		child->x = horizontal ? at : view->x + padding->left;
		child->y = horizontal ? view->y + padding->top : at;
		if (shown) position += thickness + divider;
	}
	return true;
}

// 可以比内容窄，只受每一栏的最小宽度限制。
static float get_minimum(View *view, bool horizontal) {
	SplitView *split = TO_VIEW(view, SplitView);
	if (is_horizontal(split) != horizontal) return -1;
	float total = 0;
	for (View *child = next_shown(view->first_child); child; child = next_shown(child->next_sibling)) {
		const SplitItem *item = find_item(child);
		total += (item ? item->minimum_thickness : 0) + (total > 0 ? get_divider(split) : 0);
	}
	return total;
}

static float SDLCALL get_min_width(View *view) {
	return get_minimum(view, true);
}

static float SDLCALL get_min_height(View *view) {
	return get_minimum(view, false);
}

// MARK: ---绘制---
// 按动画途中看到的位置，画在每一栏的前面。收起后的在外面，被裁剪掉。
static bool SDLCALL draw_above(const View *view, ViewDrawContext *ctx) {
	const SplitView *split = TO_VIEW(view, SplitView);
	const bool horizontal = is_horizontal(split);
	const float size = get_divider(split);
	for (const View *child = view->first_child ? view->first_child->next_sibling : NULL; child; child = child->next_sibling) {
		if (child->hidden) continue;
		SDL_FRect rect = horizontal ? (SDL_FRect){child->x - size, view->y, size, view->height} : (SDL_FRect){view->x, child->y - size, view->width, size};
		if (split->divider_style == SPLIT_DIVIDER_THICK) {
			const SDL_FPoint center = {rect.x + rect.w / 2, rect.y + rect.h / 2};
			rect = (SDL_FRect){center.x - DOT_SIZE / 2, center.y - DOT_SIZE / 2, DOT_SIZE, DOT_SIZE};
			if (!control_draw_shape(rect, DOT_SIZE / 2, COLOR_QUATERNARY_LABEL, ctx)) return false;
		} else if (!control_draw_shape(rect, 0, split->divider_color.a ? split->divider_color : COLOR_SEPARATOR, ctx)) {
			return false;
		}
	}
	return true;
}

// MARK: ---收起---
static bool SDLCALL update(View *view, Uint64 now, Uint64 *next) {
	bool changed = false;
	for (View *child = view->first_child; child; child = child->next_sibling) {
		SplitItem *item = find_item(child);
		if (!item || !item->sliding) continue;
		if (!item->slide_end) item->slide_end = now + (Uint64)((double)COLLAPSE_TIME * SDL_NS_PER_SECOND) + SDL_MS_TO_NS(20); // 动画也从这次更新开始
		if (now < item->slide_end) {
			view_request_update(next, item->slide_end);
			continue;
		}
		item->sliding = false;
		child->hidden = changed = true; // 之后不再接收键盘
		view_set_needs_layout(view);
	}
	return changed;
}

void split_view_set_collapsed(SplitView *split, SplitItem *item, bool collapsed, bool animated) {
	if (!item || item->collapsed == collapsed) return;
	View *view = item->view;
	const int side = get_side(view);
	animated = animated && side && item->sized;
	if (!collapsed && view->hidden) {
		view->hidden = false;
		if (animated) { // 从外面移进来
			view_layout_in(view, (SDL_FRect){view->x, view->y, view->width, view->height});
			animation_start_from(view);
		}
	}
	if (animated) animation_begin(&split->base, COLLAPSE_ANIMATION);
	item->collapsed = collapsed;
	item->sliding = collapsed && animated;
	item->slide_end = 0;
	if (collapsed && !animated) view->hidden = true;
	view_set_needs_layout(&split->base);
	if (animated) animation_end();
}

// MARK: ---拖动---
typedef struct Divider {
	View *before, *after;
	float position; // 分隔线的起点
	float start, span; // before 的起点，以及两栏一共占据的长度，包括分隔线
} Divider;

static bool is_near(float value, float start, float length, float outset) {
	return value >= start - outset && value < start + length + outset;
}

// 收起的一栏可以从边上拖出来，after 在末尾时相反。
static bool can_pull(View *view) {
	const SplitItem *item = find_item(view);
	return item && item->collapsed && item->can_collapse;
}

static bool find_divider(const SplitView *split, SDL_FPoint location, Divider *found) {
	const View *base = &split->base;
	const float value = along(split, location), size = get_divider(split), start = get_start(split), end = start + get_length(split);
	const bool finger = view_get_touch_type() == TOUCH_DIRECT;
	const float outset = finger ? FINGER_OUTSET : split->divider_style == SPLIT_DIVIDER_THIN ? THIN_OUTSET : 0, edge_outset = finger ? FINGER_OUTSET : 0;
	View *first = next_shown(base->first_child), *last = previous_shown(base->last_child);
	if (!first) return false;
	for (View *before = first, *after; (after = next_shown(before->next_sibling)); before = after) {
		const SplitItem *a = find_item(before), *b = find_item(after);
		const float position = get_position(split, after) - size;
		if (!a || !b || !is_near(value, position, size, outset)) continue;
		*found = (Divider){before, after, position, get_position(split, before), a->thickness + size + b->thickness};
		return true;
	}
	if (can_pull(first->prev_sibling) && is_near(value, start, EDGE_WIDTH, edge_outset)) {
		*found = (Divider){first->prev_sibling, first, start, start, find_item(first)->thickness};
		return true;
	}
	if (can_pull(last->next_sibling) && is_near(value, end - EDGE_WIDTH, EDGE_WIDTH, edge_outset)) {
		*found = (Divider){last, last->next_sibling, end, get_position(split, last), find_item(last)->thickness};
		return true;
	}
	return false;
}

// before 的大小可以在什么范围，不包括收起。
static void get_range(const SplitItem *before, const SplitItem *after, float available, float *low, float *high) {
	*low = SDL_max(before->minimum_thickness, after->maximum_thickness > 0 ? available - after->maximum_thickness : 0);
	*high = available - after->minimum_thickness;
	if (before->maximum_thickness > 0) *high = SDL_min(*high, before->maximum_thickness);
	*high = SDL_max(*high, *low);
}

static bool collapses_at(const SplitItem *item, float thickness) {
	return item->can_collapse && thickness < item->minimum_thickness / 2;
}

// 让 before 的大小为 thickness，之后不能再使用 split。
static void move_divider(SplitView *split, float thickness) {
	SplitItem *before = find_item(split->drag.before), *after = find_item(split->drag.after);
	if (!before || !after) return;
	const float available = split->drag.span - get_divider(split);
	const bool hides_before = collapses_at(before, thickness), hides_after = !hides_before && collapses_at(after, available - thickness);
	const bool changes_before = before->collapsed != hides_before, changes_after = after->collapsed != hides_after;
	const float old = before->thickness;
	if (hides_before || hides_after) {
		// 收起的一栏恢复为拖动之前的大小，下次展开时使用。
		before->thickness = hides_before ? split->drag.thickness[0] : split->drag.span;
		after->thickness = hides_after ? split->drag.thickness[1] : split->drag.span;
	} else {
		float low, high;
		get_range(before, after, available, &low, &high);
		before->thickness = SDL_clamp(thickness, low, high);
		after->thickness = available - before->thickness;
	}
	split_view_set_collapsed(split, before, hides_before, true);
	split_view_set_collapsed(split, after, hides_after, true);
	if (!changes_before && !changes_after && before->thickness == old) return;
	view_set_needs_layout(&split->base);
	if (changes_before && split->on_collapse) split->on_collapse(split, before);
	if (changes_after && split->on_collapse) split->on_collapse(split, after);
	if (split->on_resize) split->on_resize(split);
}

static bool SDLCALL touch_began(View *view, Touch *touch) {
	SplitView *split = TO_VIEW(view, SplitView);
	const SDL_FPoint location = touch_get_location(touch, view);
	Divider divider;
	if (!find_divider(split, location, &divider)) return false;
	split->drag.before = divider.before;
	split->drag.after = divider.after;
	split->drag.start = divider.start;
	split->drag.span = divider.span;
	split->drag.grab = along(split, location) - divider.position;
	split->drag.thickness[0] = find_item(divider.before)->thickness;
	split->drag.thickness[1] = find_item(divider.after)->thickness;
	return true;
}

static void SDLCALL touch_moved(View *view, Touch *touch) {
	SplitView *split = TO_VIEW(view, SplitView);
	View *before = split->drag.before, *after = split->drag.after;
	// 途中可能已经移除。
	bool has_before = false, has_after = false;
	for (const View *child = view->first_child; child; child = child->next_sibling) has_before |= child == before, has_after |= child == after;
	if (!has_before || !has_after) return;
	move_divider(split, along(split, touch_get_location(touch, view)) - split->drag.grab - split->drag.start);
}

static void SDLCALL touch_ended(View *view, Touch *touch) {
	(void)touch;
	SplitView *split = TO_VIEW(view, SplitView);
	split->drag.before = split->drag.after = NULL;
}

// 手指沿着分隔线移动时改为滚动。
static bool SDLCALL can_cancel_tracking(View *view, const Touch *touch, bool vertical) {
	(void)touch;
	return vertical == is_horizontal(TO_VIEW(view, SplitView));
}

static View *SDLCALL hit_test(View *view, SDL_FPoint point) {
	Divider divider;
	if (!view_contains(view, point)) return NULL;
	return find_divider(TO_VIEW(view, SplitView), point, &divider) ? view : view_default_hit_test(view, point);
}

static bool SDLCALL accepts_first_mouse(View *view, SDL_FPoint location) {
	Divider divider;
	return find_divider(TO_VIEW(view, SplitView), location, &divider);
}

// 只能向一边移动时，箭头也只有一边。
static SDL_SystemCursor SDLCALL cursor_for_location(View *view, SDL_FPoint location) {
	const SplitView *split = TO_VIEW(view, SplitView);
	const bool horizontal = is_horizontal(split);
	Divider divider;
	if (!find_divider(split, location, &divider)) return SDL_SYSTEM_CURSOR_DEFAULT;
	const SplitItem *before = find_item(divider.before), *after = find_item(divider.after);
	float low, high;
	get_range(before, after, divider.span - get_divider(split), &low, &high);
	const bool shrinks = !before->collapsed && (before->can_collapse || after->collapsed || before->thickness > low + 0.01f);
	const bool grows = !after->collapsed && (after->can_collapse || before->collapsed || before->thickness < high - 0.01f);
	if (shrinks == grows) return horizontal ? SDL_SYSTEM_CURSOR_EW_RESIZE : SDL_SYSTEM_CURSOR_NS_RESIZE;
	if (horizontal) return grows ? SDL_SYSTEM_CURSOR_E_RESIZE : SDL_SYSTEM_CURSOR_W_RESIZE;
	return grows ? SDL_SYSTEM_CURSOR_S_RESIZE : SDL_SYSTEM_CURSOR_N_RESIZE;
}

static const ViewResponder responder = {
	.touch_began = touch_began, .touch_moved = touch_moved, .touch_ended = touch_ended, .touch_cancelled = touch_ended, .can_cancel_tracking = can_cancel_tracking,
	.hit_test = hit_test, .accepts_first_mouse = accepts_first_mouse, .cursor_for_location = cursor_for_location
};

// MARK: ---内容---
SplitItem *split_view_add_item(SplitView *split, View *view) {
	SplitItem *item = view ? prepare_item(view) : NULL;
	if (item) view_add_subview(&split->base, view);
	return item;
}

SplitItem *split_view_add_sidebar(SplitView *split, View *view) {
	SplitItem *item = split_view_add_item(split, view);
	if (!item) return NULL;
	item->minimum_thickness = SIDEBAR_MINIMUM;
	item->holding_priority = SIDEBAR_PRIORITY;
	item->can_collapse = true;
	return item;
}

SplitItem *split_view_get_item(const SplitView *split, int index) {
	View *view = index >= 0 ? split->base.first_child : NULL;
	while (view && index-- > 0) view = view->next_sibling;
	return view ? prepare_item(view) : NULL;
}

SplitItem *split_view_find_item(const SplitView *split, View *view) {
	return view && view->parent == &split->base ? prepare_item(view) : NULL;
}

void split_view_set_divider_style(SplitView *split, SplitDividerStyle style) {
	split->divider_style = style;
	split->base.spacing = get_divider(split); // 用于计算适合内容的大小
	view_set_needs_layout(&split->base);
}

void split_view_set_divider_color(SplitView *split, SDL_Color color) {
	split->divider_color = color;
	view_set_needs_display(&split->base);
}

void split_item_set_thickness(SplitItem *item, float thickness) {
	item->thickness = SDL_max(thickness, 0);
	item->pinned = true;
	view_set_needs_layout(item->view);
}

void split_item_set_minimum_thickness(SplitItem *item, float thickness) {
	item->minimum_thickness = SDL_max(thickness, 0);
	view_set_needs_layout(item->view);
}

void split_item_set_maximum_thickness(SplitItem *item, float thickness) {
	item->maximum_thickness = SDL_max(thickness, 0);
	view_set_needs_layout(item->view);
}

// MARK: ---LifeCycle---
static void SDLCALL get_accessibility(const View *view, AccessibilityElement *element) {
	(void)view;
	element->role = ACCESSIBILITY_ROLE_SPLIT_GROUP;
	element->enabled = true;
}

static const ViewClass split_class = {
	.get_min_width = get_min_width, .get_min_height = get_min_height, .layout_subviews = layout_subviews, .draw_above = draw_above, .update = update,
	.get_drawn_bounds = view_draws_nearby, .get_accessibility = get_accessibility
};

void split_view_init(SplitView *split) {
	*split = (SplitView){0};
	View *base = &split->base;
	view_init(base);
	base->view_class = &split_class;
	base->responder = &responder;
	base->axis = AXIS_HORIZONTAL;
	base->clip_to_bounds = true;
	base->sizing_rule_horizontal = base->sizing_rule_vertical = SIZING_RULE_GROW;
	split_view_set_divider_style(split, SPLIT_DIVIDER_THIN);
}

SplitView *split_view_create(void) {
	SplitView *split = calloc(1, sizeof *split);
	if (!split) return NULL;
	split_view_init(split);
	view_manage_allocation(&split->base);
	return split;
}
