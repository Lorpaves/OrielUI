#include "PathControl.h"
#include "ControlDraw.h"
#include "Label.h"
#include <stdlib.h>

// 以下从 macOS 27 的 NSPathCell 中读取。
#define HEIGHT 22.0f
#define MARGIN 8.0f
#define ICON_SIZE 16.0f
#define ICON_GAP 4.0f
#define ARROW_SPACE 15.0f // 两层之间，中间为箭头

typedef struct PathItem {
	View base; // 里面依次为图标和名称
	Label label;
	View *image; // 没有时为 NULL
	struct PathCache *arrow_cache;
} PathItem;

static PathControl *to_control(const View *view) {
	return TO_VIEW(view, PathControl);
}

static PathItem *get_item(const PathControl *control, int index) {
	View *view = index >= 0 && index < control->item_count ? control->base.first_child : NULL;
	while (view && index-- > 0) view = view->next_sibling;
	return view ? TO_VIEW(view, PathItem) : NULL;
}

static int get_index(const PathControl *control, const View *item) {
	int index = 0;
	for (const View *view = control->base.first_child; view; view = view->next_sibling, index++) if (view == item) return index;
	return -1;
}

// MARK: ---一层---
static float get_icon_width(const PathItem *item) {
	return item->image ? ICON_SIZE + (*label_get_text(&item->label) ? ICON_GAP : 0) : 0;
}

static bool SDLCALL layout_item(View *view, LayoutStep step) {
	PathItem *item = TO_VIEW(view, PathItem);
	if (step != LAYOUT_POSITION) return true;
	if (item->image) view_layout_in(item->image, (SDL_FRect){view->x, view->y + (view->height - ICON_SIZE) / 2, ICON_SIZE, ICON_SIZE});
	const float left = get_icon_width(item);
	view_layout_in(&item->label.base, (SDL_FRect){view->x + left, view->y, SDL_max(view->width - left, 0), -1});
	view_layout_in(&item->label.base, (SDL_FRect){view->x + left, view->y + (view->height - item->label.base.height) / 2, SDL_max(view->width - left, 0), item->label.base.height});
	return true;
}

// 后面的箭头，最后一层没有。
static bool SDLCALL draw_item(const View *view, ViewDrawContext *ctx) {
	static ControlSymbol arrow = {.data = "M1 1L4 4L1 7", .size = {5, 8}, .stroke = 1.5f};
	if (!view->next_sibling) return true;
	const SDL_FRect rect = {view->x + view->width + (ARROW_SPACE - 5) / 2, view->y + (view->height - 8) / 2, 5, 8};
	return control_draw_symbol(&arrow, rect, COLOR_SECONDARY_LABEL, &TO_VIEW(view, PathItem)->arrow_cache, ctx);
}

static void SDLCALL get_item_accessibility(const View *view, AccessibilityElement *element) {
	element->role = ACCESSIBILITY_ROLE_BUTTON;
	element->label = label_get_text(&TO_VIEW(view, PathItem)->label);
	element->enabled = to_control(view->parent)->enabled;
}

static void SDLCALL deinit_item(View *view) {
	PathItem *item = TO_VIEW(view, PathItem);
	label_deinit(&item->label);
	control_clear_symbol(&item->arrow_cache);
}

static const ViewClass item_class = {.layout_subviews = layout_item, .draw_content = draw_item, .get_drawn_bounds = view_draws_nearby, .get_accessibility = get_item_accessibility, .deinit = deinit_item};

// MARK: ---排列---
static bool SDLCALL layout_subviews(View *view, LayoutStep step) {
	PathControl *control = to_control(view);
	if (step != LAYOUT_POSITION || !control->item_count) return true;
	float *widths = SDL_malloc((size_t)control->item_count * sizeof *widths);
	if (!widths) return true;
	float total = 0, flexible = 0;
	int i = 0;
	for (View *child = view->first_child; child; child = child->next_sibling, i++) {
		PathItem *item = TO_VIEW(child, PathItem);
		view_fit_width(&item->label.base);
		widths[i] = get_icon_width(item) + item->label.base.width;
		total += widths[i] + (child->next_sibling ? ARROW_SPACE : 0);
		if (child->next_sibling) flexible += item->label.base.width;
	}
	const float available = view->width - MARGIN * 2, excess = SDL_max(total - available, 0), ratio = flexible > 0 ? SDL_min(excess / flexible, 1) : 0;
	float x = view->x + MARGIN;
	i = 0;
	for (View *child = view->first_child; child; child = child->next_sibling, i++) {
		const PathItem *item = TO_VIEW(child, PathItem);
		if (child->next_sibling) widths[i] -= (widths[i] - get_icon_width(item)) * ratio;
		else widths[i] = SDL_max(SDL_min(widths[i], view->x + view->width - MARGIN - x), 0);
		view_layout_in(child, (SDL_FRect){x, view->y, widths[i], view->height});
		x += widths[i] + ARROW_SPACE;
	}
	SDL_free(widths);
	return true;
}

static Size SDLCALL fitting_size(View *view, float width, float height) {
	(void)width;
	(void)height;
	float total = MARGIN * 2;
	for (View *child = view->first_child; child; child = child->next_sibling) {
		PathItem *item = TO_VIEW(child, PathItem);
		view_fit_width(&item->label.base);
		total += get_icon_width(item) + item->label.base.width + (child->next_sibling ? ARROW_SPACE : 0);
	}
	return (Size){total, HEIGHT};
}

static float SDLCALL get_min_width(View *view) {
	(void)view;
	return MARGIN * 2;
}

static float SDLCALL get_opacity(const View *view) {
	return to_control(view)->enabled ? 1 : 0.5f;
}

// MARK: ---响应---
static void update_colors(PathControl *control) {
	int index = 0;
	for (View *view = control->base.first_child; view; view = view->next_sibling, index++) label_set_text_color(&TO_VIEW(view, PathItem)->label, index == control->pressed ? COLOR_LABEL : COLOR_SECONDARY_LABEL);
}

static int find_item(const PathControl *control, SDL_FPoint location) {
	for (const View *view = control->base.first_child; view; view = view->next_sibling) {
		if (view_contains(&control->base, location) && location.x >= view->x - ARROW_SPACE / 2 && location.x < view->x + view->width + ARROW_SPACE / 2) return get_index(control, view);
	}
	return -1;
}

static void set_pressed(PathControl *control, int index) {
	if (control->pressed == index) return;
	control->pressed = index;
	update_colors(control);
}

static bool SDLCALL touch_began(View *view, Touch *touch) {
	PathControl *control = to_control(view);
	if (control->enabled) set_pressed(control, find_item(control, touch_get_location(touch, view)));
	return true;
}

static void SDLCALL touch_moved(View *view, Touch *touch) {
	PathControl *control = to_control(view);
	const int index = find_item(control, touch_get_location(touch, view));
	if (control->pressed >= 0) set_pressed(control, index); // 移到另一层上时按下另一层，与 NSPathControl 相同
}

static void SDLCALL touch_ended(View *view, Touch *touch) {
	PathControl *control = to_control(view);
	const int index = control->pressed;
	set_pressed(control, -1);
	if (index < 0) return;
	void (SDLCALL *action)(PathControl *, int) = touch->tap_count == 2 && control->on_double_click ? control->on_double_click : control->on_select;
	if (action) action(control, index); // 里面可能释放 control
}

static void SDLCALL touch_cancelled(View *view, Touch *touch) {
	(void)touch;
	set_pressed(to_control(view), -1);
}

static const ViewResponder responder = {.touch_began = touch_began, .touch_moved = touch_moved, .touch_ended = touch_ended, .touch_cancelled = touch_cancelled};

// MARK: ---内容---
bool path_control_add_item(PathControl *control, const char *title, View *image) {
	PathItem *item = calloc(1, sizeof *item);
	if (!item) return false;
	View *base = &item->base;
	view_init(base);
	view_manage_allocation(base);
	base->view_class = &item_class;
	label_init(&item->label, title);
	label_set_font(&item->label, 13, FONT_WEIGHT_REGULAR);
	item->label.max_lines = 1;
	view_add_subview(base, &item->label.base);
	view_add_subview(&control->base, base);
	view_release(base);
	control->item_count++;
	path_control_set_image(control, control->item_count - 1, image);
	update_colors(control);
	view_set_needs_layout(&control->base);
	return true;
}

void path_control_set_image(PathControl *control, int index, View *image) {
	PathItem *item = get_item(control, index);
	if (!item || item->image == image) return;
	if (item->image) view_remove_from_superview(item->image);
	item->image = image;
	if (image) {
		control_set_icon_size(image, CONTROL_SIZE_REGULAR);
		view_add_subview(&item->base, image);
	}
	view_set_needs_layout(&control->base);
}

const char *path_control_get_title(const PathControl *control, int index) {
	const PathItem *item = get_item(control, index);
	return item ? label_get_text(&item->label) : NULL;
}

void path_control_remove_all_items(PathControl *control) {
	while (control->base.first_child) view_destroy(control->base.first_child);
	control->item_count = 0;
	control->pressed = -1;
	control->has_root = false;
	view_set_needs_layout(&control->base);
}

static bool is_separator(char c) {
#ifdef SDL_PLATFORM_WINDOWS
	return c == '/' || c == '\\';
#else
	return c == '/';
#endif
}

bool path_control_set_path(PathControl *control, const char *path) {
	path_control_remove_all_items(control);
	control->has_root = path && is_separator(*path);
	for (const char *p = path ? path : ""; *p;) {
		const char *start = p;
		while (*p && !is_separator(*p)) p++;
		char *title = p > start ? SDL_strndup(start, (size_t)(p - start)) : NULL;
		const bool ok = p == start || (title && path_control_add_item(control, title, NULL));
		SDL_free(title);
		if (!ok) return false;
		if (*p) p++;
	}
	return true;
}

char *path_control_copy_path(const PathControl *control, int index) {
	if (index < 0 || index >= control->item_count) return NULL;
	size_t size = 2;
	for (int i = 0; i <= index; i++) size += SDL_strlen(path_control_get_title(control, i)) + 1;
	char *path = SDL_malloc(size);
	if (!path) return NULL;
	*path = 0;
	for (int i = 0; i <= index; i++) {
		if (i || control->has_root) SDL_strlcat(path, "/", size);
		SDL_strlcat(path, path_control_get_title(control, i), size);
	}
	return path;
}

static void SDLCALL get_accessibility(const View *view, AccessibilityElement *element) {
	element->role = ACCESSIBILITY_ROLE_GROUP;
	element->enabled = to_control(view)->enabled;
}

static const ViewClass control_class = {
	.fitting_size = fitting_size, .get_min_width = get_min_width, .layout_subviews = layout_subviews, .get_opacity = get_opacity, .get_accessibility = get_accessibility
};

PathControl *path_control_create(void) {
	PathControl *control = calloc(1, sizeof *control);
	if (!control) return NULL;
	View *base = &control->base;
	view_init(base);
	view_manage_allocation(base);
	base->view_class = &control_class;
	base->responder = &responder;
	base->sizing_rule_horizontal = SIZING_RULE_GROW;
	base->clip_to_bounds = true;
	control->enabled = true;
	control->pressed = -1;
	return control;
}
