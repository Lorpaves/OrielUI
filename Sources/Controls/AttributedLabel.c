#include "AttributedLabel.h"
#include "Graphics/Renderer.h"
#include "View/TextDraw.h"
#include "Foundation/utils.h"
#include <float.h>
#include <stdlib.h>

// MARK: ---Layout---
static const char *get_string(const AttributedLabel *label) {
	return label->text ? attributed_text_get_string(label->text) : "";
}

// 内容、字体或附件的大小变化后重新测量，否则使用缓存。没有内容时返回 NULL。
static TextAttachmentSize measure_view(const View *view) {
	return (TextAttachmentSize){view->width, view->height, SDL_min(view->actual_min_width, view->width)};
}

static TextLayout *measure(AttributedLabel *label) {
	if (!*get_string(label) || !label->font) return NULL;
	label->layout = text_layout_measure(label->layout, NULL, label->text, label->font, measure_view);
	return label->layout;
}

static Size layout_lines(AttributedLabel *label, float width) {
	label->lines = NULL;
	label->line_nums = 0;
	label->text_height = 0;
	TextLayout *layout = measure(label);
	if (!layout) return (Size){0};
	label->lines = text_layout_wrap(layout, width, label->max_lines, label->line_spacing,
		&label->line_nums, &label->text_height);
	float widest = 0;
	for (int i = 0; i < label->line_nums; i++) {
		const TextLine *line = &label->lines[i];
		widest = SDL_max(widest, line->width + line->indent + line->tail_indent);
	}
	return (Size){.width = widest, .height = label->text_height};
}

static float SDLCALL get_min_width(View *view) {
	TextLayout *layout = measure(TO_VIEW(view, AttributedLabel));
	return layout ? text_layout_get_min_width(layout) : 0;
}

static Size SDLCALL fitting_size(View *view, float width, float height) {
	(void)height;
	AttributedLabel *label = TO_VIEW(view, AttributedLabel);
	if (width != FLT_MAX) return layout_lines(label, width);
	TextLayout *layout = measure(label); // 此时只需要宽度
	return (Size){.width = layout ? text_layout_get_natural_width(layout) : 0};
}

static Size get_content_size(const View *view) {
	return (Size){view->width - view->padding.left - view->padding.right, view->height - view->padding.top - view->padding.bottom};
}

// MARK: ---Attachment---
typedef struct AttachmentPlacement {
	View *view;      // 可能已经销毁，只与现在的子视图比较
	float alignment; // 所在的一行怎样对齐，0 为左侧，1 为右侧
} AttachmentPlacement;

static AttachmentPlacement *find_placement(const AttributedLabel *label, const View *view) {
	for (int i = 0; i < label->placement_count; i++) {
		if (label->placements[i].view == view) return &label->placements[i];
	}
	return NULL;
}

// view 或它之后的第一个附件。
static View *next_attachment(const AttributedLabel *label, View *view) {
	while (view && !find_placement(label, view)) view = view->next_sibling;
	return view;
}

static const TextStyleRun *get_style_runs(const AttributedLabel *label, int *count) {
	*count = 0;
	return label->text ? attributed_text_get_runs(label->text, count) : NULL;
}

static bool is_listed(const TextStyleRun *runs, int count, const View *view) {
	for (int i = 0; i < count; i++) {
		if (runs[i].attachment.view == view) return true;
	}
	return false;
}

// 让子视图与文字中的附件一致。
static void update_subviews(AttributedLabel *label) {
	View *view = &label->base;
	int count, views = 0;
	const TextStyleRun *runs = get_style_runs(label, &count);
	for (View *child = view->first_child, *next; child; child = next) {
		next = child->next_sibling;
		if (find_placement(label, child) && !is_listed(runs, count, child)) view_remove_from_superview(child);
	}
	for (int i = 0; i < count; i++) views += runs[i].attachment.view != NULL;
	AttachmentPlacement *placements = views ? SDL_calloc((size_t)views, sizeof *placements) : NULL;
	if (views && !placements) return;
	// 顺序也与文字相同，Tab 键按这个顺序切换。从第一个不同的位置开始，依次重新添加。
	View *expected = next_attachment(label, view->first_child);
	views = 0;
	for (int i = 0; i < count; i++) {
		View *item = runs[i].attachment.view;
		if (!item) continue;
		placements[views++].view = item;
		if (item == expected) {
			expected = next_attachment(label, item->next_sibling);
			continue;
		}
		expected = NULL;
		view_add_subview(view, item);
		item->follows_parent = true; // 换行时跟随文字，直接到位
	}
	SDL_free(label->placements);
	label->placements = placements;
	label->placement_count = views;
}

static void size_attachments(AttributedLabel *label) {
	int count;
	const TextStyleRun *runs = get_style_runs(label, &count);
	float width = get_content_size(&label->base).width;
	for (int i = 0; i < count; i++) {
		View *item = runs[i].attachment.view;
		if (!item || item->parent != &label->base) continue;
		const ParagraphStyle *paragraph = &runs[i].paragraph;
		float available = width - SDL_max(paragraph->first_line_indent, paragraph->indent) - paragraph->tail_indent;
		available = SDL_floorf(SDL_max(0, available));
		bool grows = item->sizing_rule_horizontal == SIZING_RULE_GROW;
		if (grows && item->max_width > 0) available = SDL_min(available, item->max_width);
		if (grows || item->width > available) item->width = SDL_max(item->actual_min_width, available);
	}
}

static void place_attachments(AttributedLabel *label) {
	View *view = &label->base;
	float left = view->x + view->padding.left, top = view->y + view->padding.top;
	Size size = label->placed_size = get_content_size(view);
	for (View *child = view->first_child; child; child = child->next_sibling) {
		child->x = left;
		child->y = top;
		child->omitted = find_placement(label, child) != NULL;
	}
	top += (size.height - label->text_height) * view->alignment_y;
	for (int i = 0; i < label->line_nums; i++) {
		const TextLine *line = &label->lines[i];
		int count;
		const TextRun *runs = text_layout_get_runs(label->layout, line, &count);
		const TextExpansion expansion = text_line_get_expansion(line, line->width - line->natural_width, line->gap_size);
		float alignment = text_line_get_alignment(line, view->alignment_x);
		float x = left + line->indent + (size.width - line->indent - line->tail_indent - line->width) * alignment;
		for (int j = 0; runs && j < count; j++) {
			const TextRunStyle *style = runs[j].style;
			View *item = style->run.attachment.view;
			if (runs[j].is_attachment && item && item->parent == view) {
				item->x = x;
				item->y = top + line->y + line->ascent - style->raise - style->ascent;
				item->omitted = label->text_height > size.height + 0.5f &&
					(item->y >= view->y + view->padding.top + size.height || item->y + item->height <= view->y + view->padding.top);
				find_placement(label, item)->alignment = alignment;
				item->shift = (SDL_FPoint){0};
			}
			x += (float)runs[j].width + text_expansion_get_distance(expansion, runs[j].gaps);
		}
	}
}

static bool SDLCALL layout_subviews(View *view, LayoutStep step) {
	AttributedLabel *label = TO_VIEW(view, AttributedLabel);
	if (step == LAYOUT_PREPARE) update_subviews(label);
	// 高度固定时不会按最终的宽度测量，在这里换行，附件的大小已经确定。
	if (step == LAYOUT_HEIGHT && view->sizing_rule_vertical == SIZING_RULE_FIXED)
		layout_lines(label, SDL_max(0, get_content_size(view).width));
	if (!next_attachment(label, view->first_child)) return false;
	if (step == LAYOUT_WIDTH) size_attachments(label);
	if (step == LAYOUT_POSITION) place_attachments(label);
	return true; // 高度已经在换行之前确定
}

bool attributed_label_clips_attachments(const AttributedLabel *label) {
	const View *view = &label->base;
	return next_attachment(label, view->first_child) && !animation_is_resizing(view) &&
		label->text_height > get_content_size(view).height + 0.5f;
}

static bool is_child(const View *view, const View *item) {
	const View *child = view->first_child;
	while (child && child != item) child = child->next_sibling;
	return child != NULL;
}

// 动画途中，附件跟随文字移动。ratio 为文字缩放的比例。
static void shift_attachments(const View *view, float ratio) {
	const AttributedLabel *label = TO_VIEW(view, AttributedLabel);
	SDL_FPoint moved = animation_get_shift(view);
	Size size = get_content_size(view), placed = label->placed_size;
	for (int i = 0; i < label->placement_count; i++) {
		View *child = label->placements[i].view;
		if (!is_child(view, child)) continue;
		float x = child->x + child->width / 2 - (view->x - moved.x + view->padding.left);
		float y = child->y + child->height / 2 - (view->y - moved.y + view->padding.top);
		child->shift = (SDL_FPoint){
			(x + (size.width / ratio - placed.width) * label->placements[i].alignment) * ratio - x,
			(y + (size.height / ratio - placed.height) * view->alignment_y) * ratio - y
		};
	}
}

// MARK: ---Click---
typedef struct ClickArea {
	size_t id;       // 在文字中的位置加 1
	SDL_FRect rect;  // 相对于视图的左上角
	bool shows_hand; // 链接显示为手形指针，附件不改变指针
} ClickArea;

static void add_area(void *context, const TextRun *run, SDL_FRect rect) {
	AttributedLabel *label = context;
	const TextStyleRun *style = &run->style->run;
	bool clickable = run->is_attachment && style->attachment.on_click;
	if (!clickable && !text_style_is_link(&style->style)) return;
	ClickArea *areas = render_list_reserve(label->areas, (Uint32)label->area_count + 1, (Uint32 *)&label->area_capacity, sizeof *areas);
	if (!areas) return; // 内存不足时只是不能点击
	label->areas = areas;
	areas[label->area_count++] = (ClickArea){style->start + 1, rect, !clickable};
}

static void click(AttributedLabel *label, size_t id) {
	int count;
	const TextStyleRun *runs = get_style_runs(label, &count);
	for (int i = 0; i < count; i++) {
		if (runs[i].start + 1 != id) continue;
		TextAttachment attachment = runs[i].attachment; // 里面可能会修改文字
		if (attachment.on_click) {
			size_t end = i + 1 < count ? runs[i + 1].start : SDL_strlen(get_string(label));
			attachment.on_click(label, &attachment, (StringRange){runs[i].start, end - runs[i].start});
		} else if (text_style_is_link(&runs[i].style)) {
			if (label->on_link) label->on_link(label, runs[i].style.link);
			else SDL_OpenURL(runs[i].style.link);
		}
		return;
	}
}

static const ClickArea *find_area(const AttributedLabel *label, SDL_FPoint location) {
	const ClickArea *found = NULL;
	SDL_FPoint point = {location.x - label->base.x, location.y - label->base.y};
	for (int i = 0; i < label->area_count; i++) {
		if (SDL_PointInRectFloat(&point, &label->areas[i].rect)) found = &label->areas[i];
	}
	return found;
}

// 只响应链接和可以点击的附件，其他地方交给外层。
static bool SDLCALL touch_began(View *view, Touch *touch) {
	AttributedLabel *label = TO_VIEW(view, AttributedLabel);
	const ClickArea *area = find_area(label, touch_get_location(touch, view));
	label->pressed = area ? area->id : 0;
	return area != NULL;
}

static bool SDLCALL accepts_first_mouse(View *view, SDL_FPoint location) {
	return find_area(TO_VIEW(view, AttributedLabel), location) != NULL;
}

static void SDLCALL touch_ended(View *view, Touch *touch) {
	AttributedLabel *label = TO_VIEW(view, AttributedLabel);
	const ClickArea *area = find_area(label, touch_get_location(touch, view));
	size_t pressed = label->pressed;
	label->pressed = 0;
	view_set_needs_display(view);
	if (area && area->id == pressed) click(label, pressed);
}

static SDL_SystemCursor SDLCALL cursor_for_location(View *view, SDL_FPoint location) {
	const ClickArea *area = find_area(TO_VIEW(view, AttributedLabel), location);
	return area && area->shows_hand ? SDL_SYSTEM_CURSOR_POINTER : view->cursor;
}

static const ViewResponder responder = {
	.touch_began = touch_began, .touch_ended = touch_ended, .accepts_first_mouse = accepts_first_mouse, .cursor_for_location = cursor_for_location
};

// MARK: ---Draw---
static bool SDLCALL draw(const View *view, ViewDrawContext *ctx) {
	AttributedLabel *label = TO_VIEW(view, AttributedLabel);
	label->area_count = 0;
	if (!*get_string(label)) return true;
	const TextBlock block = {
		.text = get_string(label), .attributed = label->text, .layout = label->layout, .lines = label->lines,
		.line_count = label->line_nums, .height = label->text_height, .font = label->font,
		.color = label->text_color, .link_color = label->link_color,
		.shown_size = label->shown_size, .shown_weight = label->shown_weight, .on_run = add_area, .context = label
	};
	float ratio = text_block_get_scale(&block, view);
	if (ratio > 0) shift_attachments(view, ratio);
	if (!text_block_draw(&block, view, ctx)) return false;
	if (!attributed_label_clips_attachments(label)) return true;
	// 放不下全部文字时，附件与文字一起裁剪。ctx 之后用于子视图。
	Size size = get_content_size(view);
	const View content = {
		.x = view->x + view->padding.left, .y = view->y + view->padding.top, .width = size.width, .height = size.height
	};
	return view_clip_to_bounds(&content, ctx);
}

static void SDLCALL animatable(View *view, AnimatableList *list) {
	AttributedLabel *label = TO_VIEW(view, AttributedLabel);
	label->shown_size = label->font ? TTF_GetFontSize(label->font) : 0;
	animatable_add_layout_number(list, &label->shown_size);
	label->shown_weight = font_get_weight(label->font);
	animatable_add_layout_number(list, &label->shown_weight);
	animatable_add_color(list, &label->text_color);
	animatable_add_color(list, &label->link_color);
}

// MARK: ---LifeCycle---
static void SDLCALL deinit_view(View *view) {
	attributed_label_deinit(TO_VIEW(view, AttributedLabel));
}

void attributed_label_set_text_color(AttributedLabel *label, SDL_Color text_color) {
	label->text_color = text_color;
	view_set_needs_display(&label->base);
}

void attributed_label_set_link_color(AttributedLabel *label, SDL_Color link_color) {
	label->link_color = link_color;
	view_set_needs_display(&label->base);
}

void attributed_label_set_max_lines(AttributedLabel *label, int max_lines) {
	label->max_lines = max_lines;
	view_set_needs_layout(&label->base);
}

void attributed_label_set_line_spacing(AttributedLabel *label, float line_spacing) {
	label->line_spacing = line_spacing;
	view_set_needs_layout(&label->base);
}

static void SDLCALL release_text(void *text) {
	attributed_text_destroy(text);
}

void attributed_label_set_text(AttributedLabel *label, AttributedText *text) {
	label->text = view_set_associated_object(&label->base, &label->text, attributed_text_retain(text), release_text) ? text : NULL;
	label->pressed = 0;
	view_set_needs_layout(&label->base);
}

void attributed_label_deinit(AttributedLabel *label) {
	if (!label) return;
	view_set_associated_object(&label->base, &label->text, NULL, NULL);
	label->text = NULL;
	text_layout_destroy(label->layout);
	label->layout = NULL;
	label->lines = NULL;
	label->line_nums = 0;
	label->text_height = 0;
	SDL_free(label->placements);
	label->placements = NULL;
	label->placement_count = 0;
	SDL_free(label->areas);
	label->areas = NULL;
	label->area_count = label->area_capacity = 0;
}

bool attributed_label_set_font(AttributedLabel *label, float size, FontWeight weight) {
	TTF_Font *font = font_manager_get_font(size, weight);
	if (!font) return false;
	label->font = font;
	view_set_needs_layout(&label->base);
	return true;
}

static void SDLCALL get_accessibility(const View *view, AccessibilityElement *element) {
	element->role = ACCESSIBILITY_ROLE_STATIC_TEXT;
	element->label = get_string(TO_VIEW(view, AttributedLabel));
}

static const ViewClass attributed_label_class = {
	.get_accessibility = get_accessibility,
	.fitting_size = fitting_size, .get_min_width = get_min_width, .layout_subviews = layout_subviews,
	.draw_content = draw, .get_drawn_bounds = view_draws_nearby, .animatable = animatable, .deinit = deinit_view
};

void attributed_label_init(AttributedLabel *label, AttributedText *text) {
	*label = (AttributedLabel){.text_color = COLOR_TEXT, .link_color = COLOR_LINK};
	View *base = &label->base;
	view_init(base);
	base->view_class = &attributed_label_class;
	base->responder = &responder;
	attributed_label_set_text(label, text);
	attributed_label_set_font(label, 16, FONT_WEIGHT_REGULAR);
	base->sizing_rule_horizontal = SIZING_RULE_FIT;
	base->sizing_rule_vertical = SIZING_RULE_FIT;
}

AttributedLabel *attributed_label_create(AttributedText *text) {
	AttributedLabel *label = calloc(1, sizeof *label);
	if (!label) return NULL;
	attributed_label_init(label, text);
	view_manage_allocation(&label->base);
	return label;
}
