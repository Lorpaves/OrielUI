#include "Box.h"
#include <stdlib.h>

// 以下从 macOS 27 的 NSBox 的图层读取。
#define TITLE_X 7.0f
#define TITLE_OVERLAP 2.0f // 标题的底部进入边框多少
#define TITLE_SIZE 11.0f
#define CORNER_RADIUS 12.0f
#define CONTENT_MARGIN 5.0f

static bool has_title(const Box *box) {
	const char *title = label_get_text(&box->title);
	return title && *title;
}

static void update_layout(Box *box) {
	const Size margins = box->content_margins;
	const bool titled = has_title(box);
	box->title.base.hidden = !titled;
	box->title.base.padding.left = SDL_max(0, TITLE_X - margins.width);
	box->base.padding = (EdgeInset){.top = titled ? 0 : margins.height, .bottom = margins.height, .left = margins.width, .right = margins.width};
	box->base.spacing = margins.height - TITLE_OVERLAP;
	view_set_needs_layout(&box->base);
}

// 分隔线的方向由外层的排列方向决定。
static bool SDLCALL layout_separator(View *view, LayoutStep step) {
	const bool vertical = view->parent && view->parent->axis == AXIS_HORIZONTAL;
	if (step != LAYOUT_PREPARE) return false;
	view->sizing_rule_horizontal = vertical ? SIZING_RULE_FIT : SIZING_RULE_GROW;
	view->sizing_rule_vertical = vertical ? SIZING_RULE_GROW : SIZING_RULE_FIT;
	return true;
}

static Size SDLCALL fit_separator(View *view, float width, float height) {
	(void)view, (void)width, (void)height;
	return (Size){1, 1};
}

static bool SDLCALL draw_box(const View *view, ViewDrawContext *ctx) {
	const Box *box = TO_VIEW(view, Box);
	const float top = has_title(box) ? SDL_max(0, box->title.base.height - TITLE_OVERLAP) : 0, radius = SDL_min(CORNER_RADIUS, (view->height - top) / 2);
	const View border = {
		.x = view->x, .y = view->y + top, .width = view->width, .height = view->height - top, .opacity = 1, .corner_radius = {radius, radius, radius, radius},
		.background = background_color(color_create_dynamic((SDL_Color){0, 0, 0, 8}, (SDL_Color){255, 255, 255, 8}))
	};
	return border.height <= 0 || view_draw_background(&border, ctx);
}

static void SDLCALL get_accessibility(const View *view, AccessibilityElement *element) {
	element->role = ACCESSIBILITY_ROLE_GROUP;
	element->label = box_get_title(TO_VIEW(view, Box));
	element->enabled = true;
}

static const ViewClass box_class = {.draw_content = draw_box, .get_drawn_bounds = view_draws_nearby, .get_accessibility = get_accessibility};
static const ViewClass separator_class = {.fitting_size = fit_separator, .layout_subviews = layout_separator, .draws_single_layer = true, .get_drawn_bounds = view_draws_nearby};

// MARK: ---内容---
bool box_set_title(Box *box, const char *title) {
	if (box->is_separator || !label_set_text(&box->title, title)) return false;
	update_layout(box);
	return true;
}

const char *box_get_title(const Box *box) {
	return box->is_separator ? NULL : label_get_text(&box->title);
}

View *box_get_content_view(const Box *box) {
	return box ? box->content : NULL;
}

void box_set_content_view(Box *box, View *content) {
	if (box->is_separator || content == box->content) return;
	if (box->content) view_destroy(box->content);
	box->content = content;
	if (content) view_add_subview(&box->base, content);
}

void box_set_content_margins(Box *box, float horizontal, float vertical) {
	box->content_margins = (Size){horizontal, vertical};
	if (!box->is_separator) update_layout(box);
}

// MARK: ---LifeCycle---
bool box_init(Box *box, const char *title) {
	*box = (Box){.content_margins = {CONTENT_MARGIN, CONTENT_MARGIN}};
	View *base = &box->base;
	view_init(base);
	base->view_class = &box_class;
	const bool copied = label_init(&box->title, title);
	label_set_font(&box->title, TITLE_SIZE, FONT_WEIGHT_REGULAR);
	box->title.text_color = COLOR_LABEL;
	box->title.max_lines = 1;
	view_add_subview(base, &box->title.base);
	View *content = view_create();
	if (content) {
		content->spacing = 8;
		content->sizing_rule_horizontal = content->sizing_rule_vertical = SIZING_RULE_GROW;
		box_set_content_view(box, content);
		view_release(content);
	}
	update_layout(box);
	return copied && content;
}

void box_init_separator(Box *box) {
	*box = (Box){.is_separator = true};
	view_init(&box->base);
	box->base.view_class = &separator_class;
	box->base.background = background_color(COLOR_SEPARATOR);
	box->base.sizing_rule_horizontal = SIZING_RULE_GROW;
}

Box *box_create(const char *title) {
	Box *box = calloc(1, sizeof *box);
	if (!box) return NULL;
	const bool ok = box_init(box, title);
	view_manage_allocation(&box->base);
	if (ok) return box;
	view_release(&box->base);
	return NULL;
}

Box *box_create_separator(void) {
	Box *box = calloc(1, sizeof *box);
	if (!box) return NULL;
	box_init_separator(box);
	view_manage_allocation(&box->base);
	return box;
}
