#include "Toolbar.h"
#include "Foundation/utils.h"
#include "GlassEffectView.h"
#include "Graphics/Path.h"
#include "Platform/SystemToolbar.h"
#include "Shape.h"
#include "View/Window.h"
#include <stdlib.h>

// 以下从 macOS 27 的 NSToolbarView 中读取。
#define HEIGHT 52.0f
#define ITEM_HEIGHT 36.0f
#define ITEM_MARGIN 8.0f       // 上下左右
#define ITEM_GAP 8.0f          // 两块玻璃之间
#define NAVIGATIONAL_GAP 4.0f  // 左上角的按钮到导航的按钮
#define TITLE_MARGIN 16.0f     // 左上角的按钮到标题
#define NAVIGATIONAL_TITLE_MARGIN 12.0f // 导航的按钮到标题
#define TITLE_TRAILING 8.0f    // 标题到后面的按钮，除了 ITEM_GAP 之外
#define TITLE_MIN_WIDTH 160.0f // 更窄时开始收起
#define TEXT_PADDING 12.0f     // 文字按钮
#define SEARCH_MIN_WIDTH 120.0f
#define SEARCH_MAX_WIDTH 325.0f

struct Toolbar {
	View base;
	Label title, subtitle;
	char *own_title; // 没有设置时为 NULL，使用窗口的
	ToolbarItem *first, *last;
	Button *overflow;
	View *overflow_platter;
	Menu *overflow_menu;
	ToolbarItem *expanded; // 收起之后点开的搜索框，占据标题和其他按钮的位置，不再输入时恢复
	float expanded_max_width; // 它原来的 max_width
	SDL_Window *window; // 正在与哪个窗口的标题栏合在一起
	bool merges;
};

static const ViewClass toolbar_class;

static Toolbar *to_toolbar(const View *view) {
	return TO_VIEW(view, Toolbar);
}

View *toolbar_as_view(Toolbar *toolbar) {
	return toolbar ? &toolbar->base : NULL;
}

// MARK: ---标题---
static void update_title(Toolbar *toolbar) {
	const char *title = toolbar->own_title ? toolbar->own_title : toolbar->window ? SDL_GetWindowTitle(toolbar->window) : "";
	const bool has_subtitle = *label_get_text(&toolbar->subtitle);
	label_set_text(&toolbar->title, title);
	label_set_font(&toolbar->title, has_subtitle ? 13 : 15, has_subtitle ? FONT_WEIGHT_BOLD : FONT_WEIGHT_BOLD);
}

void toolbar_set_title(Toolbar *toolbar, const char *title) {
	char *copied = title ? SDL_strdup(title) : NULL;
	SDL_free(toolbar->own_title);
	toolbar->own_title = copied;
	view_set_needs_layout(&toolbar->base);
}

void toolbar_set_subtitle(Toolbar *toolbar, const char *subtitle) {
	label_set_text(&toolbar->subtitle, subtitle);
	view_set_needs_layout(&toolbar->base);
}

// 窗口没有激活时变淡。
static void update_colors(Toolbar *toolbar) {
	const bool active = toolbar->window && SDL_GetKeyboardFocus() == toolbar->window;
	label_set_text_color(&toolbar->title, active ? COLOR_LABEL : COLOR_TERTIARY_LABEL);
	label_set_text_color(&toolbar->subtitle, active ? COLOR_SECONDARY_LABEL : COLOR_TERTIARY_LABEL);
}

// MARK: ---排列---
static bool is_button(const ToolbarItem *item) {
	return item->bordered && item->type == TOOLBAR_ITEM_VIEW && !item->max_width;
}

// 搜索框，收起之后点开仍然可以使用。
static bool is_expandable(const ToolbarItem *item) {
	return item->bordered && item->max_width;
}

// 与前面一项合在同一块玻璃上。
static bool joins(const ToolbarItem *previous, const ToolbarItem *item) {
	return previous && is_button(previous) && is_button(item) && previous->is_navigational == item->is_navigational;
}

static const ToolbarItem *find_shown(const ToolbarItem *item, bool navigational) {
	while (item && (item->clipped || item->is_navigational != navigational)) item = item->next;
	return item;
}

// 一组的总宽度，包括中间的间隔。空白没有宽度，只让两边分开。
static float measure(const Toolbar *toolbar, bool navigational, bool shrinks) {
	float width = 0;
	const ToolbarItem *previous = NULL;
	bool any = false;
	for (const ToolbarItem *item = find_shown(toolbar->first, navigational); item; previous = item, item = find_shown(item->next, navigational)) {
		if (item->type != TOOLBAR_ITEM_VIEW) continue;
		if (any && !joins(previous, item)) width += ITEM_GAP;
		width += shrinks && item->max_width ? item->min_width : item->width;
		any = true;
	}
	return width;
}

static void measure_items(Toolbar *toolbar) {
	for (ToolbarItem *item = toolbar->first; item; item = item->next) {
		item->clipped = false;
		if (item->type != TOOLBAR_ITEM_VIEW) continue;
		if (!item->max_width) view_fit_width(item->view);
		item->width = item->max_width ? item->max_width : SDL_max(item->view->width, item->min_width);
	}
}

// 收起一项，优先级最低的，相同时为最后的。导航的按钮始终显示。
static bool clip_one(Toolbar *toolbar) {
	ToolbarItem *chosen = NULL;
	for (ToolbarItem *item = toolbar->first; item; item = item->next) {
		if (item->clipped || item->is_navigational || item->type != TOOLBAR_ITEM_VIEW) continue;
		if (!chosen || item->visibility_priority <= chosen->visibility_priority) chosen = item;
	}
	if (chosen) chosen->clipped = true;
	return chosen;
}

// 可以变窄的几项按能变窄的多少分担，返回还差多少。
static float shrink(Toolbar *toolbar, float excess) {
	float total = 0;
	for (ToolbarItem *item = toolbar->first; item; item = item->next) if (!item->clipped && item->max_width) total += item->max_width - item->min_width;
	const float ratio = total > 0 ? SDL_clamp(excess / total, 0, 1) : 0;
	for (ToolbarItem *item = toolbar->first; item; item = item->next) if (item->max_width) item->width = item->max_width - (item->max_width - item->min_width) * ratio;
	return excess - total * ratio;
}

static int count_flexible_spaces(const Toolbar *toolbar) {
	int count = 0;
	for (const ToolbarItem *item = toolbar->first; item; item = item->next) count += item->type == TOOLBAR_ITEM_FLEXIBLE_SPACE;
	return count;
}

// 从 x 开始放一组，返回末尾。flexible 为每个可以变宽的空白的宽度。
static float place(Toolbar *toolbar, bool navigational, float x, float flexible) {
	const View *base = &toolbar->base;
	const float y = base->y + ITEM_MARGIN;
	ToolbarItem *previous = NULL, *head = NULL;
	bool any = false;
	for (ToolbarItem *item = toolbar->first; item; item = item->next) {
		if (item->is_navigational != navigational) continue;
		if (item->platter) item->platter->hidden = true;
		if (item->view) item->view->hidden = item->clipped;
		if (item->clipped) continue;
		if (item->type != TOOLBAR_ITEM_VIEW) {
			if (item->type == TOOLBAR_ITEM_FLEXIBLE_SPACE) x += flexible;
			previous = item;
			continue;
		}
		const bool joined = joins(previous, item);
		if (any && !joined) x += ITEM_GAP;
		const float height = item->bordered ? ITEM_HEIGHT : SDL_min(item->view->height, HEIGHT);
		if (!item->bordered) view_fit_height(item->view);
		view_layout_in(item->view, (SDL_FRect){x, item->bordered ? y : base->y + (HEIGHT - item->view->height) / 2, item->width, item->bordered ? height : item->view->height});
		if (!joined) head = item;
		if (head->platter) {
			head->platter->hidden = false;
			view_layout_in(head->platter, (SDL_FRect){head->view->x, y, x + item->width - head->view->x, ITEM_HEIGHT});
		}
		x += item->width;
		previous = item;
		any = true;
	}
	return x;
}

static void place_title(Toolbar *toolbar, float x, float width) {
	View *title = &toolbar->title.base, *subtitle = &toolbar->subtitle.base, *base = &toolbar->base;
	const bool shows = toolbar->merges && *label_get_text(&toolbar->title) && width > 0, has_subtitle = shows && *label_get_text(&toolbar->subtitle);
	title->hidden = !shows;
	subtitle->hidden = !has_subtitle;
	if (!shows) return;
	view_layout_in(title, (SDL_FRect){x, base->y, width, -1});
	if (has_subtitle) view_layout_in(subtitle, (SDL_FRect){x, base->y, width, -1});
	const float height = title->height + (has_subtitle ? subtitle->height : 0), y = base->y + (HEIGHT - height) / 2;
	view_layout_in(title, (SDL_FRect){x, y, width, title->height});
	if (has_subtitle) view_layout_in(subtitle, (SDL_FRect){x, y + title->height, width, subtitle->height});
}

static void arrange(Toolbar *toolbar) {
	const View *base = &toolbar->base;
	const float inset = toolbar->merges ? system_toolbar_get_leading_inset(toolbar->window) : 0;
	const bool has_title = !toolbar->expanded && (!toolbar->own_title || *toolbar->own_title); // 其他系统上不显示，仍然占据剩下的宽度
	measure_items(toolbar);
	for (ToolbarItem *item = toolbar->first; item && toolbar->expanded; item = item->next) item->clipped = item != toolbar->expanded && !item->is_navigational;
	const bool navigates = find_shown(toolbar->first, true);
	const float start = navigates ? place(toolbar, true, base->x + (inset > 0 ? inset + NAVIGATIONAL_GAP : ITEM_MARGIN), 0) : base->x + inset;
	const float title_margin = navigates ? NAVIGATIONAL_TITLE_MARGIN : TITLE_MARGIN;
	const float available = base->x + base->width - ITEM_MARGIN - start, title_space = has_title ? TITLE_MIN_WIDTH + ITEM_GAP : navigates ? ITEM_GAP : ITEM_MARGIN;
	float room = available - title_space;
	bool overflows = toolbar->expanded;
	if (overflows) toolbar->expanded->width = toolbar->expanded->max_width = SDL_max(room - ITEM_HEIGHT - ITEM_GAP, toolbar->expanded->min_width);
	while (!toolbar->expanded && shrink(toolbar, 0), measure(toolbar, false, true) > room - (overflows ? ITEM_HEIGHT + ITEM_GAP : 0)) {
		if (!clip_one(toolbar)) break;
		overflows = true;
	}
	if (overflows) room -= ITEM_HEIGHT + ITEM_GAP;
	shrink(toolbar, SDL_max(measure(toolbar, false, false) - room, 0));
	if (toolbar->expanded) toolbar->expanded->max_width = toolbar->expanded_max_width;
	const float width = measure(toolbar, false, false), spare = SDL_max(room - width, 0);
	const int spaces = count_flexible_spaces(toolbar);
	float x = start + title_space + (has_title ? spare : 0);
	if (has_title) place_title(toolbar, start + title_margin, x - ITEM_GAP - TITLE_TRAILING - start - title_margin);
	else place_title(toolbar, 0, 0);
	place(toolbar, false, x, has_title || !spaces ? 0 : spare / (float)spaces);
	View *const views[] = {&toolbar->overflow->base, toolbar->overflow_platter};
	for (int i = 0; i < 2; i++) {
		if (!views[i]) continue;
		views[i]->hidden = !overflows;
		if (overflows) view_layout_in(views[i], (SDL_FRect){base->x + base->width - ITEM_MARGIN - ITEM_HEIGHT, base->y + ITEM_MARGIN, ITEM_HEIGHT, ITEM_HEIGHT});
	}
}

static bool SDLCALL layout_subviews(View *view, LayoutStep step) {
	if (step == LAYOUT_PREPARE) update_title(to_toolbar(view));
	if (step == LAYOUT_POSITION) arrange(to_toolbar(view));
	return true;
}

static Size SDLCALL fitting_size(View *view, float width, float height) {
	(void)view;
	(void)width;
	(void)height;
	return (Size){TITLE_MIN_WIDTH, HEIGHT};
}

static float SDLCALL get_min_width(View *view) {
	(void)view;
	return TITLE_MIN_WIDTH;
}

// MARK: ---收起的菜单---
static void SDLCALL perform_item(MenuItem *menu_item) {
	const ToolbarItem *item = menu_item->userdata;
	button_perform_click(toolbar_item_get_button(item));
}

static void SDLCALL expand_item(MenuItem *menu_item) {
	ToolbarItem *item = menu_item->userdata;
	Toolbar *toolbar = to_toolbar(item->view->parent);
	toolbar->expanded = item;
	toolbar->expanded_max_width = item->max_width;
	arrange(toolbar); // 显示出来才能接收键盘
	view_become_first_responder(item->view);
	view_set_needs_layout(&toolbar->base);
}

// 不再输入之后收起。
static void update_expanded(Toolbar *toolbar) {
	if (!toolbar->expanded || toolbar->expanded->view->is_first_responder) return;
	toolbar->expanded = NULL;
	view_set_needs_layout(&toolbar->base);
}

static void SDLCALL open_overflow(Button *button, void *context) {
	Toolbar *toolbar = context;
	Menu *menu = toolbar->overflow_menu;
	for (MenuItem *item = menu->first_item; item; item = item->next) item->submenu = NULL; // 借用的，不能一起销毁
	menu_remove_all_items(menu);
	for (ToolbarItem *item = toolbar->first; item; item = item->next) {
		if (!item->clipped) continue;
		const Button *original = toolbar_item_get_button(item);
		MenuItem *added = menu_add_item(menu, item->label ? item->label : "", item->menu ? NULL : original ? perform_item : is_expandable(item) ? expand_item : NULL, 0);
		if (!added) continue;
		added->userdata = item;
		added->submenu = item->menu;
		added->enabled = item->menu || is_expandable(item) || (original && original->enabled);
		if (original && original->type != BUTTON_TYPE_PUSH) added->state = original->state == CONTROL_STATE_ON ? MENU_ITEM_ON : MENU_ITEM_OFF;
	}
	menu_pop_up(menu, &button->base, (SDL_FPoint){button->base.x, button->base.y + button->base.height + 4});
}

// MARK: ---窗口---
// 空白处，包括标题。按钮等控件不算，盖在上面的弹出框也不算。
static bool is_blank(SDL_Window *handle, SDL_FPoint location) {
	const Window *window = window_find(handle);
	const View *toolbar = window ? window->content_view->first_child : NULL;
	if (!toolbar || !view_is_kind_of(toolbar, &toolbar_class)) return false;
	if (!SDL_PointInRectFloat(&location, &(SDL_FRect){toolbar->x, toolbar->y, toolbar->width, toolbar->height})) return false;
	const View *view = view_hit_test(window->content_view, location);
	while (view && view != toolbar && !view->gestures && !(view->responder && view->responder->touch_began)) view = view->parent;
	return view == toolbar;
}

static void leave_window(Toolbar *toolbar) {
	if (toolbar->merges && SDL_GetWindowID(toolbar->window)) system_toolbar_detach(toolbar->window);
	toolbar->window = NULL;
	toolbar->merges = false;
}

static void SDLCALL did_move_to_window(View *view) {
	Toolbar *toolbar = to_toolbar(view);
	SDL_Window *window = view_get_window(view);
	if (window != toolbar->window) leave_window(toolbar);
	toolbar->window = window;
	// 只有窗口最上面的工具栏才能与标题栏合在一起。
	const Window *owner = window_find(window);
	toolbar->merges = owner && view->parent == owner->content_view && owner->content_view->first_child == view && system_toolbar_attach(window, is_blank);
	update_colors(toolbar);
	view_set_needs_layout(view);
}

// 全屏等操作会让 SDL 重新设置窗口的样式。
static bool SDLCALL update(View *view, Uint64 now, Uint64 *next) {
	(void)now;
	(void)next;
	Toolbar *toolbar = to_toolbar(view);
	if (toolbar->merges) system_toolbar_attach(toolbar->window, is_blank);
	update_expanded(toolbar);
	return false;
}

static void SDLCALL window_key_changed(View *view) {
	update_colors(to_toolbar(view));
}

// MARK: ---内容---
static ToolbarItem *append(Toolbar *toolbar, ToolbarItemType type, const char *label, View *view) {
	ToolbarItem *item = calloc(1, sizeof *item);
	char *copied = item && label ? SDL_strdup(label) : NULL;
	if (!item || (label && !copied)) {
		free(item);
		return NULL;
	}
	item->type = type;
	item->label = copied;
	item->view = view;
	if (toolbar->last) toolbar->last->next = item;
	else toolbar->first = item;
	toolbar->last = item;
	if (view) view_add_subview(&toolbar->base, view);
	view_set_needs_layout(&toolbar->base);
	return item;
}

// 玻璃画在按钮的下面。
static View *create_platter(Toolbar *toolbar) {
	GlassEffectView *glass = glass_effect_view_create();
	if (!glass) return NULL;
	glass->base.corner_radius = (CornerRadii){ITEM_HEIGHT / 2, ITEM_HEIGHT / 2, ITEM_HEIGHT / 2, ITEM_HEIGHT / 2};
	glass->base.hidden = true;
	view_insert_subview_left(&toolbar->base, &glass->base, toolbar->base.first_child);
	view_release(&glass->base); // 由工具栏持有
	return &glass->base;
}

static void add_platter(Toolbar *toolbar, ToolbarItem *item) {
	item->bordered = true;
	item->platter = create_platter(toolbar);
}

ToolbarItem *toolbar_add_button(Toolbar *toolbar, const char *label, View *image, void (SDLCALL *action)(Button *button, void *context), void *context, void (SDLCALL *destroy_context)(void *context)) {
	Button *button = button_create(label);
	ToolbarItem *item = button ? append(toolbar, TOOLBAR_ITEM_VIEW, label, &button->base) : NULL;
	button_set_action(button, action, context, destroy_context);
	if (!item) {
		view_release(button_as_view(button));
		return NULL;
	}
	View *base = &button->base;
	button_set_bordered(button, false);
	if (image) button_set_image(button, image, IMAGE_POSITION_ONLY);
	base->sizing_rule_vertical = SIZING_RULE_FIXED;
	base->height = ITEM_HEIGHT;
	base->corner_radius = (CornerRadii){ITEM_HEIGHT / 2, ITEM_HEIGHT / 2, ITEM_HEIGHT / 2, ITEM_HEIGHT / 2};
	base->padding = (EdgeInset){0, 0, image ? 0 : TEXT_PADDING, image ? 0 : TEXT_PADDING};
	if (image) base->sizing_rule_horizontal = SIZING_RULE_FIXED, base->width = ITEM_HEIGHT;
	view_set_tool_tip(base, image ? label : NULL);
	add_platter(toolbar, item);
	view_release(base);
	return item;
}

ToolbarItem *toolbar_add_search_field(Toolbar *toolbar, const char *label, SearchField *search) {
	ToolbarItem *item = append(toolbar, TOOLBAR_ITEM_VIEW, label, &search->base);
	if (!item) return NULL;
	search_field_set_control_size(search, CONTROL_SIZE_EXTRA_LARGE);
	search->base.background = (Background){0};
	search->base.border.width = 0;
	search->base.corner_radius = (CornerRadii){ITEM_HEIGHT / 2, ITEM_HEIGHT / 2, ITEM_HEIGHT / 2, ITEM_HEIGHT / 2};
	search->base.shows_focus_ring = false;
	item->min_width = SEARCH_MIN_WIDTH;
	item->max_width = SEARCH_MAX_WIDTH;
	add_platter(toolbar, item);
	return item;
}

ToolbarItem *toolbar_add_view(Toolbar *toolbar, const char *label, View *view) {
	return append(toolbar, TOOLBAR_ITEM_VIEW, label, view);
}

ToolbarItem *toolbar_add_space(Toolbar *toolbar) {
	return append(toolbar, TOOLBAR_ITEM_SPACE, NULL, NULL);
}

ToolbarItem *toolbar_add_flexible_space(Toolbar *toolbar) {
	return append(toolbar, TOOLBAR_ITEM_FLEXIBLE_SPACE, NULL, NULL);
}

static void destroy_item(ToolbarItem *item) {
	SDL_free(item->label);
	free(item);
}

void toolbar_remove_item(Toolbar *toolbar, ToolbarItem *item) {
	ToolbarItem *previous = NULL;
	for (ToolbarItem *other = toolbar->first; other && other != item; other = other->next) previous = other;
	if (previous ? previous->next != item : toolbar->first != item) return;
	if (previous) previous->next = item->next;
	else toolbar->first = item->next;
	if (toolbar->last == item) toolbar->last = previous;
	if (toolbar->expanded == item) toolbar->expanded = NULL;
	if (item->view) view_remove_from_superview(item->view);
	if (item->platter) view_remove_from_superview(item->platter);
	destroy_item(item);
	view_set_needs_layout(&toolbar->base);
}

ToolbarItem *toolbar_get_first_item(const Toolbar *toolbar) {
	return toolbar->first;
}

Button *toolbar_item_get_button(const ToolbarItem *item) {
	return item && is_button(item) ? TO_VIEW(item->view, Button) : NULL;
}

// MARK: ---LifeCycle---
static void SDLCALL deinit_toolbar(View *view) {
	Toolbar *toolbar = to_toolbar(view);
	leave_window(toolbar);
	for (ToolbarItem *item = toolbar->first, *next; item; item = next) {
		next = item->next;
		destroy_item(item);
	}
	toolbar->first = toolbar->last = NULL;
	if (toolbar->overflow_menu) {
		for (MenuItem *item = toolbar->overflow_menu->first_item; item; item = item->next) item->submenu = NULL;
		menu_destroy(toolbar->overflow_menu);
	}
	SDL_free(toolbar->own_title);
	toolbar->own_title = NULL;
	toolbar->overflow_menu = NULL;
}

static void SDLCALL get_accessibility(const View *view, AccessibilityElement *element) {
	(void)view;
	element->role = ACCESSIBILITY_ROLE_TOOLBAR;
}

static const ViewClass toolbar_class = {
	.get_accessibility = get_accessibility, .fitting_size = fitting_size, .get_min_width = get_min_width, .layout_subviews = layout_subviews, .update = update, .did_move_to_window = did_move_to_window,
	.window_did_become_key = window_key_changed, .window_did_resign_key = window_key_changed, .deinit = deinit_toolbar
};

static View *create_chevrons(void) {
	static Path *path; // 一直保留
	if (!path) path = path_create_svg("M3.5 3.5L8 8L3.5 12.5M8.5 3.5L13 8L8.5 12.5");
	Shape *icon = path ? shape_create(path) : NULL;
	if (!icon) return NULL;
	icon->view_box = (SDL_FRect){0, 0, 16, 16};
	icon->fill_color.a = 0;
	icon->stroke_color = COLOR_LABEL;
	icon->stroke = (StrokeStyle){.width = 1.4f, .cap = LINE_CAP_ROUND, .join = LINE_JOIN_ROUND, .trim_end = 1};
	return &icon->base;
}

Toolbar *toolbar_create(void) {
	Toolbar *toolbar = calloc(1, sizeof *toolbar);
	if (!toolbar) return NULL;
	View *base = &toolbar->base;
	view_init(base);
	base->view_class = &toolbar_class;
	base->sizing_rule_horizontal = SIZING_RULE_GROW;
	base->sizing_rule_vertical = SIZING_RULE_FIXED;
	base->height = HEIGHT;
	label_init(&toolbar->title, "");
	label_init(&toolbar->subtitle, "");
	label_set_font(&toolbar->subtitle, 11, FONT_WEIGHT_REGULAR);
	toolbar->title.max_lines = toolbar->subtitle.max_lines = 1;
	view_add_subview(base, &toolbar->title.base);
	view_add_subview(base, &toolbar->subtitle.base);
	view_manage_allocation(base);
	toolbar->overflow = button_create(prefers_chinese() ? "更多工具栏项目" : "More Toolbar Items");
	toolbar->overflow_menu = menu_create();
	View *chevrons = create_chevrons();
	if (!toolbar->overflow || !toolbar->overflow_menu || !chevrons) {
		view_release(chevrons);
		view_release(button_as_view(toolbar->overflow));
		view_release(base);
		return NULL;
	}
	button_set_image(toolbar->overflow, chevrons, IMAGE_POSITION_ONLY);
	view_release(chevrons);
	button_set_bordered(toolbar->overflow, false);
	button_set_action(toolbar->overflow, open_overflow, toolbar, NULL);
	toolbar->overflow->base.corner_radius = (CornerRadii){ITEM_HEIGHT / 2, ITEM_HEIGHT / 2, ITEM_HEIGHT / 2, ITEM_HEIGHT / 2};
	toolbar->overflow->base.hidden = true;
	view_add_subview(base, &toolbar->overflow->base);
	view_release(&toolbar->overflow->base);
	toolbar->overflow_platter = create_platter(toolbar);
	return toolbar;
}
