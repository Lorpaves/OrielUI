#include "ControlText.h"
#include "Label.h"
#include "View/TextDraw.h"
#include "View/View.h"
#include "Foundation/utils.h"
#include <float.h>
#include <stdlib.h>

// MARK: ---Layout---

// 文字或字体变化后重新测量，否则使用缓存。没有内容时返回 NULL。
static TextLayout *measure(Label *label) {
	if (!label->storage || !*label->storage || !label->font) return NULL;
	label->layout = text_layout_measure(label->layout, label->storage, NULL, label->font, NULL);
	return label->layout;
}

static Size layout_lines(Label *label, float width) {
	label->lines = NULL;
	label->line_nums = 0;
	label->text_height = 0;
	TextLayout *layout = measure(label);
	if (!layout) return (Size){0};
	label->lines = text_layout_wrap(layout, width, label->max_lines, label->line_spacing,
		&label->line_nums, &label->text_height);
	float widest = 0;
	for (int i = 0; i < label->line_nums; i++) widest = SDL_max(widest, label->lines[i].width);
	return (Size){.width = widest, .height = label->text_height};
}

float label_get_min_width(Label *label) {
	TextLayout *layout = label ? measure(label) : NULL;
	return layout ? text_layout_get_min_width(layout) : 0;
}

static Size SDLCALL fitting_size(View *view, float width, float height) {
	(void)height;
	Label *label = TO_VIEW(view, Label);
	if (width != FLT_MAX) return layout_lines(label, width);
	TextLayout *layout = measure(label); // 此时只需要宽度
	return (Size){.width = layout ? text_layout_get_natural_width(layout) : 0};
}

// 高度固定时不会按最终的宽度测量，在这里换行。
static bool SDLCALL layout_subviews(View *view, LayoutStep step) {
	if (step == LAYOUT_HEIGHT && view->sizing_rule_vertical == SIZING_RULE_FIXED)
		layout_lines(TO_VIEW(view, Label), SDL_max(0, view->width - view->padding.left - view->padding.right));
	return false;
}

void label_wrap_lines(Label *label, float width) {
	if (label) label->base.height = layout_lines(label, width).height;
}

static float SDLCALL get_min_width(View *view) {
	return label_get_min_width(TO_VIEW(view, Label));
}

// MARK: ---Draw---
static bool SDLCALL label_draw(const View *view, ViewDrawContext *ctx) {
	const Label *label = TO_VIEW(view, Label);
	if (!label->storage || !*label->storage || (!label->text_color.a && !label->text_gradient)) return true;
	const TextBlock block = {
		.text = label->storage, .layout = label->layout, .lines = label->lines, .line_count = label->line_nums,
		.height = label->text_height, .font = label->font, .color = label->text_color, .gradient = label->text_gradient,
		.shown_size = label->shown_size, .shown_weight = label->shown_weight
	};
	return text_block_draw(&block, view, ctx);
}

static void SDLCALL animatable(View *view, AnimatableList *list) {
	Label *label = TO_VIEW(view, Label);
	label->shown_size = label->font ? TTF_GetFontSize(label->font) : 0;
	animatable_add_layout_number(list, &label->shown_size);
	label->shown_weight = font_get_weight(label->font);
	animatable_add_layout_number(list, &label->shown_weight);
	animatable_add_color(list, &label->text_color);
	animatable_add_gradient(list, &label->text_gradient, label->text_color);
}

// MARK: ---LifeCycle---
Label *label_create(const char *text) {
	Label *label = calloc(1, sizeof *label);
	if (!label) return NULL;
	if (!label_init(label, text)) {
		free(label);
		return NULL;
	}
	view_manage_allocation(&label->base);
	return label;
}
static void SDLCALL deinit_view(View *view) {
	label_deinit(TO_VIEW(view, Label));
}

bool label_set_text(Label *label, const char *text) {
	if (!label || !control_copy_text(&label->storage, text)) return false;
	view_set_needs_layout(&label->base);
	return true;
}

const char *label_get_text(const Label *label) {
	return label ? label->storage : NULL;
}

void label_set_text_color(Label *label, SDL_Color text_color) {
	label->text_color = text_color;
	view_set_needs_display(&label->base);
}

void label_set_max_lines(Label *label, int max_lines) {
	label->max_lines = max_lines;
	view_set_needs_layout(&label->base);
}

void label_set_line_spacing(Label *label, float line_spacing) {
	label->line_spacing = line_spacing;
	view_set_needs_layout(&label->base);
}

void label_set_text_gradient(Label *label, const Gradient *gradient) {
	label->text_gradient = view_copy_associated_value(&label->base, &label->text_gradient, gradient, sizeof *gradient);
	view_set_needs_display(&label->base);
}

void label_deinit(Label *label) {
	if (!label) return;
	view_set_associated_object(&label->base, &label->text_gradient, NULL, NULL);
	label->text_gradient = NULL;
	SDL_free(label->storage);
	label->storage = NULL;
	text_layout_destroy(label->layout);
	label->layout = NULL;
	label->lines = NULL;
	label->line_nums = 0;
	label->text_height = 0;
}

bool label_set_font(Label *label, float size, FontWeight weight) {
	TTF_Font *font = font_manager_get_font(size, weight);
	if (!font) return false;
	label->font = font;
	view_set_needs_layout(&label->base);
	return true;
}

static void SDLCALL get_accessibility(const View *view, AccessibilityElement *element) {
	element->role = ACCESSIBILITY_ROLE_STATIC_TEXT;
	element->label = label_get_text(TO_VIEW(view, Label));
}

static const ViewClass label_class = {
	.get_accessibility = get_accessibility,
	.fitting_size = fitting_size, .get_min_width = get_min_width, .layout_subviews = layout_subviews,
	.draw_content = label_draw, .draws_single_layer = true, .get_drawn_bounds = view_draws_nearby,
	.animatable = animatable, .deinit = deinit_view
};

bool label_init(Label *label, const char *text) {
	*label = (Label){.text_color = COLOR_TEXT};
	view_init(&label->base);
	label->base.view_class = &label_class;
	label_set_font(label, 16.0f, FONT_WEIGHT_REGULAR);
	label->base.sizing_rule_horizontal = SIZING_RULE_FIT;
	label->base.sizing_rule_vertical = SIZING_RULE_FIT;
	return label_set_text(label, text);
}
