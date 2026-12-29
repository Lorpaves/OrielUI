#include "Label.h"
#include "View/TextDraw.h"
#include "View/View.h"
#include "Foundation/utils.h"
#include <float.h>
#include <stdlib.h>

// MARK: ---Layout---

// 文字或字体变化后重新测量，否则使用缓存。没有内容时返回 NULL。
static TextLayout *measure(Label *label) {
	if (!label->text || !*label->text || !label->font) return NULL;
	label->layout = text_layout_measure(label->layout, label->text, NULL, label->font, NULL);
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

static Size fitting_size(View *view, float width, float height) {
	(void)height;
	Label *label = TO_VIEW(view, Label);
	if (width != FLT_MAX) return layout_lines(label, width);
	TextLayout *layout = measure(label); // 此时只需要宽度
	return (Size){.width = layout ? text_layout_get_natural_width(layout) : 0};
}

void label_wrap_lines(Label *label, float width) {
	if (label) label->base.height = layout_lines(label, width).height;
}

static float view_get_min_width(View* view) {
	if (view == NULL) {
		return 0;
	}
	Label *label = TO_VIEW(view, Label);
	if (label) {
		return label_get_min_width(label);
	}
	return 0;
}

// MARK: ---Draw---
static bool SDLCALL label_draw(const View *view, ViewDrawContext *ctx) {
	const Label *label = TO_VIEW(view, Label);
	if (!label->text || !*label->text || (!label->text_color.a && !label->text_gradient)) return true;
	const TextBlock block = {
		.text = label->text, .layout = label->layout, .lines = label->lines, .line_count = label->line_nums,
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
Label *label_create(char *text) {

	Label *label = calloc(1, sizeof(Label));

	if (!label) { return NULL; }
	label_init(label, text);
	label->base.allocated = true;
	return label;
}
static void deinit_view(View *view) {
	label_deinit(TO_VIEW(view, Label));
}

void label_deinit(Label *label) {
	if (!label) return;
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

void label_init(Label *label, char *text) {
	*label = (Label){.text = text, .text_color = {0, 0, 0, 255}};
	view_init(&label->base);
	label_set_font(label, 16.0f, FONT_WEIGHT_REGULAR);
	label->base.deinit = deinit_view;
	label->base.draw_content = label_draw;
	label->base.animatable = animatable;
	label->base.get_min_width = view_get_min_width;
	label->base.get_drawn_bounds = view_draws_nearby;
	label->base.wraps_content = label->base.draws_single_layer = true;
	label->base.sizing_rule_horizontal = SIZING_RULE_FIT;
	label->base.sizing_rule_vertical = SIZING_RULE_FIT;
	label->base.fitting_size = fitting_size;
}
