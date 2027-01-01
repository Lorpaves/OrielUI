#include "TabView.h"
#include "ControlDraw.h"
#include "Label.h"
#include <stdlib.h>

// 以下从 macOS 27 的 NSTabView 的图层和 contentRect 读取，其余与分段选择相同。
typedef struct Metrics {
	float gap;                       // 标签之间的距离
	float content_top, border_top;       // 标签在上面时，内容和边框到标签顶部的距离
	float content_bottom, border_bottom; // 标签在下面时，内容和边框到标签底部的距离
} Metrics;

static const Metrics all_metrics[CONTROL_SIZE_COUNT] = {
	[CONTROL_SIZE_REGULAR] = {5, 28.5f, 11.5f, 27.5f, 13.5f}, [CONTROL_SIZE_SMALL] = {5, 22.5f, 9.5f, 22.5f, 11.5f}, [CONTROL_SIZE_MINI] = {3, 17.5f, 8.5f, 17.5f, 7.5f},
	[CONTROL_SIZE_LARGE] = {5, 30.5f, 13.5f, 29.5f, 15.5f}, [CONTROL_SIZE_EXTRA_LARGE] = {5, 28.5f, 11.5f, 27.5f, 13.5f}
};

#define BAR_INSET 2.0f     // 标签到底色边缘的距离
#define CONTENT_INSET 3.0f // 内容到边框的距离
#define BORDER_RADIUS 4.5f
#define BORDER_WIDTH 0.5f
#define SLIDE_ANIMATION ANIMATION_SPRING(0.35f, 0)

typedef struct Tab {
	View base;
	Label label;
	View *view; // 没有时为 NULL
} Tab;

static const ControlBezelMetrics *get_bezel(const TabView *tabs) {
	return control_get_bezel_metrics(tabs->control_size == CONTROL_SIZE_EXTRA_LARGE ? CONTROL_SIZE_REGULAR : tabs->control_size);
}

static TabView *get_tabs(const View *bar) {
	return (TabView *)((char *)bar - offsetof(TabView, bar));
}

// pill 总是第一个子视图，之后依次为每个标签。
static Tab *get_tab(const TabView *tabs, int index) {
	View *view = index >= 0 ? tabs->pill.next_sibling : NULL;
	while (view && index-- > 0) view = view->next_sibling;
	return view ? TO_VIEW(view, Tab) : NULL;
}

// MARK: ---标签---
static void SDLCALL deinit_tab(View *view) {
	Tab *tab = TO_VIEW(view, Tab);
	view_release(tab->view);
	tab->view = NULL;
}

static void SDLCALL get_tab_accessibility(const View *view, AccessibilityElement *element) {
	const TabView *tabs = get_tabs(view->parent);
	int index = 0;
	for (const View *other = tabs->pill.next_sibling; other && other != view; other = other->next_sibling) index++;
	element->role = ACCESSIBILITY_ROLE_TAB;
	element->label = label_get_text(&TO_VIEW(view, Tab)->label);
	element->value = element->selected = index == tabs->selected_index;
}

static const ViewClass tab_class = {.get_accessibility = get_tab_accessibility, .deinit = deinit_tab};

static bool SDLCALL layout_bar(View *view, LayoutStep step) {
	TabView *tabs = get_tabs(view);
	view_default_layout_subviews(view, step, false, false);
	const Tab *selected = step == LAYOUT_POSITION ? get_tab(tabs, tabs->selected_index) : NULL;
	if (selected) view_layout_in(&tabs->pill, (SDL_FRect){selected->base.x, selected->base.y, selected->base.width, selected->base.height});
	return true;
}

static bool SDLCALL focus_ring_mask_bounds(const View *view, SDL_FRect *bounds, float *corner_radius) {
	const View *pill = &get_tabs(view)->pill;
	*bounds = (SDL_FRect){pill->x, pill->y, pill->width, pill->height};
	*corner_radius = pill->corner_radius.top_left;
	return true;
}

static void SDLCALL get_accessibility(const View *view, AccessibilityElement *element) {
	const TabView *tabs = get_tabs(view);
	element->role = ACCESSIBILITY_ROLE_TAB_GROUP;
	element->label = tab_view_get_label(tabs, tabs->selected_index);
	element->value = tabs->selected_index;
	element->enabled = true;
}

static const ViewClass bar_class = {
	.layout_subviews = layout_bar, .get_drawn_bounds = view_draws_nearby, .focus_ring_mask_bounds = focus_ring_mask_bounds, .get_accessibility = get_accessibility
};

// MARK: ---边框---
static bool draw_border_in(const View *border, SDL_FRect area, ViewDrawContext ctx) {
	const View part = {.x = area.x, .y = area.y, .width = area.w, .height = area.h};
	if (area.w <= 0 || area.h <= 0) return true;
	if (!view_clip_to_bounds(&part, &ctx)) return false;
	return SDL_RectEmpty(&ctx.clip) || view_draw_background(border, &ctx);
}

// 标签的圆角外面，进入边框的两个角。
static bool draw_corners(const TabView *tabs, SDL_Color color, ViewDrawContext *ctx) {
	static ControlSymbol corners[2][2] = { // 标签在上面时为左下和右下，在下面时为左上和右上
		{{.data = "M0 0V1H1A1 1 0 0 1 0 0Z", .size = {1, 1}}, {.data = "M1 0V1H0A1 1 0 0 0 1 0Z", .size = {1, 1}}},
		{{.data = "M0 1V0H1A1 1 0 0 0 0 1Z", .size = {1, 1}}, {.data = "M1 1V0H0A1 1 0 0 1 1 1Z", .size = {1, 1}}}
	};
	const View *bar = &tabs->bar;
	const bool bottom = tabs->position == TAB_POSITION_BOTTOM;
	const float radius = SDL_min(bar->corner_radius.top_left, bar->height / 2);
	for (int i = 0; i < 2 && radius > 0; i++) {
		const SDL_FRect rect = {i ? bar->x + bar->width - radius : bar->x, bottom ? bar->y : bar->y + bar->height - radius, radius, radius};
		if (!control_draw_symbol(&corners[bottom][i], rect, color, (struct PathCache **)&tabs->corner_caches[i], ctx)) return false;
	}
	return true;
}

// 边框的一边从标签的中间穿过。标签的底色是半透明的，所以不画在它下面。
static bool SDLCALL draw_content(const View *view, ViewDrawContext *ctx) {
	const TabView *tabs = TO_VIEW(view, TabView);
	if (!tabs->bordered) return true;
	const Metrics *m = &all_metrics[tabs->control_size];
	const View *bar = &tabs->bar;
	const bool top = tabs->position == TAB_POSITION_TOP, none = tabs->position == TAB_POSITION_NONE;
	const float offset = none ? 0 : top ? m->border_top : m->border_bottom, right = view->x + view->width;
	const SDL_Color fill = color_create_dynamic((SDL_Color){0, 0, 0, 8}, (SDL_Color){255, 255, 255, 8});
	const View border = {
		.x = view->x, .y = view->y + (top ? offset : 0), .width = view->width, .height = view->height - offset, .opacity = 1,
		.corner_radius = {BORDER_RADIUS, BORDER_RADIUS, BORDER_RADIUS, BORDER_RADIUS},
		.background = background_color(fill),
		.border = {.width = BORDER_WIDTH, .color = color_create_dynamic((SDL_Color){0, 0, 0, 11}, (SDL_Color){255, 255, 255, 31})}
	};
	if (border.height <= 0) return true;
	if (none) return view_draw_background(&border, ctx);
	const float start = top ? bar->y + bar->height : view->y, end = top ? view->y + view->height : bar->y;
	return draw_border_in(&border, (SDL_FRect){view->x, view->y, bar->x - view->x, view->height}, *ctx) &&
		draw_border_in(&border, (SDL_FRect){bar->x + bar->width, view->y, right - bar->x - bar->width, view->height}, *ctx) &&
		draw_border_in(&border, (SDL_FRect){bar->x, start, bar->width, end - start}, *ctx) && draw_corners(tabs, fill, ctx);
}

static void SDLCALL deinit_view(View *view) {
	tab_view_deinit(TO_VIEW(view, TabView));
}

static const ViewClass tab_view_class = {.draw_content = draw_content, .get_drawn_bounds = view_draws_nearby, .deinit = deinit_view};

// MARK: ---响应---
// location 处的标签，没有时为 -1。
static int find_tab(const TabView *tabs, SDL_FPoint location) {
	int index = 0;
	if (!view_contains(&tabs->bar, location)) return -1;
	for (const View *view = tabs->pill.next_sibling; view; view = view->next_sibling, index++) {
		if (location.x >= view->x && location.x < view->x + view->width) return index;
	}
	return -1;
}

// 之后不能再使用 tabs，on_select 中可能已经释放。
static void choose(TabView *tabs, int index) {
	if (index < 0 || index >= tabs->tab_count || index == tabs->selected_index) return;
	if (tabs->should_select && !tabs->should_select(tabs, index)) return;
	tab_view_select_index(tabs, index);
	if (tabs->on_select) tabs->on_select(tabs, index);
}

static bool SDLCALL touch_began(View *view, Touch *touch) {
	TabView *tabs = get_tabs(view);
	tabs->tracking = true;
	tabs->pressed_index = find_tab(tabs, touch_get_location(touch, view));
	return true;
}

static void SDLCALL touch_moved(View *view, Touch *touch) {
	TabView *tabs = get_tabs(view);
	if (tabs->tracking) tabs->pressed_index = find_tab(tabs, touch_get_location(touch, view));
}

static void SDLCALL touch_cancelled(View *view, Touch *touch) {
	(void)touch;
	get_tabs(view)->tracking = false;
}

static void SDLCALL touch_ended(View *view, Touch *touch) {
	TabView *tabs = get_tabs(view);
	if (!tabs->tracking) return;
	touch_moved(view, touch);
	tabs->tracking = false;
	choose(tabs, tabs->pressed_index);
}

// 手指竖直移动时改为滚动，横向时继续换标签。
static bool SDLCALL can_cancel_tracking(View *view, const Touch *touch, bool vertical) {
	(void)view, (void)touch;
	return vertical;
}

static bool SDLCALL press_began(View *view, const KeyPress *press) {
	TabView *tabs = get_tabs(view);
	if (!view->is_first_responder || tabs->tracking || press->modifiers & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI)) return false;
	if (press->key != SDLK_LEFT && press->key != SDLK_RIGHT) return false;
	choose(tabs, tabs->selected_index + (press->key == SDLK_RIGHT ? 1 : -1));
	return true;
}

static bool SDLCALL can_become_first_responder(const View *view) {
	return get_tabs(view)->tab_count > 0;
}

static const ViewResponder bar_responder = {
	.touch_began = touch_began, .touch_moved = touch_moved, .touch_ended = touch_ended, .touch_cancelled = touch_cancelled, .can_cancel_tracking = can_cancel_tracking,
	.accepts_first_mouse = view_always_accepts_first_mouse, .press_began = press_began, .can_become_first_responder = can_become_first_responder
};

// MARK: ---内容---
static void update_tab(const TabView *tabs, Tab *tab) {
	const ControlBezelMetrics *bezel = get_bezel(tabs);
	tab->base.padding = (EdgeInset){.left = bezel->padding, .right = bezel->padding};
	tab->base.min_height = tab->base.max_height = bezel->height - BAR_INSET * 2; // 有的字体行高更大
	label_set_font(&tab->label, bezel->font_size, FONT_WEIGHT_REGULAR);
}

// 换掉显示的一页，不带动画。
static void show_page(TabView *tabs) {
	const Tab *tab = get_tab(tabs, tabs->selected_index);
	View *shown = tabs->page.first_child, *next = tab ? tab->view : NULL;
	if (shown == next) return;
	animation_begin(&tabs->base, ANIMATION_NONE);
	if (shown) view_remove_from_superview(shown);
	if (next) view_add_subview(&tabs->page, next);
	animation_end();
}

int tab_view_add_tab(TabView *tabs, const char *label, View *view) {
	Tab *tab = calloc(1, sizeof *tab);
	if (!tab) return -1;
	View *base = &tab->base;
	view_init(base);
	view_manage_allocation(base);
	base->view_class = &tab_class;
	base->axis = AXIS_HORIZONTAL;
	base->alignment_x = base->alignment_y = 0.5f;
	const bool copied = label_init(&tab->label, label);
	tab->label.text_color = COLOR_LABEL;
	tab->label.max_lines = 1;
	view_add_subview(base, &tab->label.base);
	if (!copied) {
		view_release(base);
		return -1;
	}
	tab->view = view;
	view_retain(view);
	update_tab(tabs, tab);
	view_add_subview(&tabs->bar, base);
	view_release(base);
	const int index = tabs->tab_count++;
	if (tabs->selected_index < 0) tab_view_select_index(tabs, index);
	return index;
}

void tab_view_remove_tab(TabView *tabs, int index) {
	Tab *tab = get_tab(tabs, index);
	if (!tab) return;
	const int selected = tabs->selected_index;
	if (tab->view && tabs->page.first_child == tab->view) view_remove_from_superview(tab->view);
	view_destroy(&tab->base);
	tabs->tab_count--;
	tabs->selected_index = selected > index || selected == tabs->tab_count ? selected - 1 : selected;
	show_page(tabs);
	tabs->pill.hidden = tabs->selected_index < 0;
	view_set_needs_layout(&tabs->bar);
}

bool tab_view_set_label(TabView *tabs, int index, const char *label) {
	Tab *tab = get_tab(tabs, index);
	return tab && label_set_text(&tab->label, label);
}

const char *tab_view_get_label(const TabView *tabs, int index) {
	const Tab *tab = get_tab(tabs, index);
	return tab ? label_get_text(&tab->label) : NULL;
}

View *tab_view_get_tab_view(const TabView *tabs, int index) {
	const Tab *tab = get_tab(tabs, index);
	return tab ? tab->view : NULL;
}

void tab_view_select_index(TabView *tabs, int index) {
	if (index < 0 || index >= tabs->tab_count || index == tabs->selected_index) return;
	tabs->selected_index = index;
	tabs->pill.hidden = false;
	show_page(tabs);
	animation_begin(&tabs->bar, SLIDE_ANIMATION);
	view_set_needs_layout(&tabs->bar);
	animation_end();
}

// MARK: ---样式---
static void update_style(TabView *tabs) {
	const ControlBezelMetrics *bezel = get_bezel(tabs);
	const Metrics *m = &all_metrics[tabs->control_size];
	View *base = &tabs->base, *bar = &tabs->bar;
	const float radius = bezel->corner_radius, inner = SDL_max(0, radius - BAR_INSET), inset = tabs->bordered ? CONTENT_INSET : 0;
	const bool top = tabs->position == TAB_POSITION_TOP, bottom = tabs->position == TAB_POSITION_BOTTOM;
	bar->hidden = !top && !bottom;
	bar->spacing = m->gap;
	bar->corner_radius = (CornerRadii){radius, radius, radius, radius};
	tabs->pill.corner_radius = (CornerRadii){inner, inner, inner, inner};
	base->padding = (EdgeInset){.top = top ? 0 : inset, .bottom = bottom ? 0 : inset, .left = inset, .right = inset};
	base->spacing = (top ? m->content_top : m->content_bottom) - bezel->height;
	for (View *view = tabs->pill.next_sibling; view; view = view->next_sibling) update_tab(tabs, TO_VIEW(view, Tab));
	view_add_subview(base, bottom ? bar : &tabs->page); // 移到最后
	view_set_needs_layout(base);
}

void tab_view_set_position(TabView *tabs, TabPosition position) {
	tabs->position = position;
	update_style(tabs);
}

void tab_view_set_bordered(TabView *tabs, bool bordered) {
	tabs->bordered = bordered;
	update_style(tabs);
}

void tab_view_set_control_size(TabView *tabs, ControlSize size) {
	tabs->control_size = size;
	update_style(tabs);
}

// MARK: ---LifeCycle---
void tab_view_deinit(TabView *tabs) {
	if (!tabs) return;
	for (int i = 0; i < 2; i++) control_clear_symbol(&tabs->corner_caches[i]);
}

void tab_view_init(TabView *tabs) {
	static const GlassEffect glass = {.style = GLASS_STYLE_REGULAR, .tint_amount = GLASS_TINT_SYSTEM};
	*tabs = (TabView){.selected_index = -1, .bordered = true, .pressed_index = -1};
	View *base = &tabs->base, *bar = &tabs->bar, *pill = &tabs->pill, *page = &tabs->page;
	view_init(base);
	base->view_class = &tab_view_class;
	base->alignment_x = 0.5f;
	base->sizing_rule_horizontal = base->sizing_rule_vertical = SIZING_RULE_GROW;
	view_init(bar);
	bar->view_class = &bar_class;
	bar->responder = &bar_responder;
	bar->focus_rule = FOCUS_SYSTEM;
	bar->axis = AXIS_HORIZONTAL;
	bar->padding = (EdgeInset){BAR_INSET, BAR_INSET, BAR_INSET, BAR_INSET};
	bar->background = background_color(COLOR_FILL);
	view_init(pill);
	pill->floating = true; // 不参与排列，位置由 layout_bar 决定
	pill->hidden = true;
	pill->user_interaction_enabled = false;
	pill->background = background_glass(&glass);
	view_init(page);
	page->sizing_rule_horizontal = page->sizing_rule_vertical = SIZING_RULE_GROW;
	view_add_subview(bar, pill);
	view_add_subview(base, bar);
	view_add_subview(base, page);
	update_style(tabs);
}

TabView *tab_view_create(void) {
	TabView *tabs = calloc(1, sizeof *tabs);
	if (!tabs) return NULL;
	tab_view_init(tabs);
	view_manage_allocation(&tabs->base);
	return tabs;
}
