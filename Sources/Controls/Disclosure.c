#include "Disclosure.h"
#include "ControlDraw.h"
#include <stdlib.h>

// 以下从 macOS 27 的 DisclosureGroup 的图层读取。
#define HEADER_HEIGHT 24.0f
#define TITLE_X 12.0f
#define FONT_SIZE 13.0f
#define ARROW_CENTER 4.25f // 箭头的中心到左边的距离
#define ARROW_AREA 13.0f   // NSButton 的大小，点击和焦点框的范围
#define FOCUS_RADIUS 3.0f
#define TOGGLE_ANIMATION ANIMATION_EASE_IN_OUT(0.25f) // 与 NSAnimationContext 默认的时间相同

static SDL_FRect get_arrow_area(const Disclosure *disclosure) {
	const View *header = &disclosure->header;
	return (SDL_FRect){header->x + ARROW_CENTER - ARROW_AREA / 2, header->y + (header->height - ARROW_AREA) / 2, ARROW_AREA, ARROW_AREA};
}

// MARK: ---绘制---
static bool SDLCALL draw_header(const View *view, ViewDrawContext *ctx) {
	// 系统图标 chevron.right 和 chevron.down 的轮廓，9.5 磅，粗体，坐标为两倍。
	static ControlSymbol arrows[2] = {
		{.data = "M10.077 8.489C10.072 8.025 9.912 7.652 9.531 7.278L2.519 .418C2.238 .132 1.902 0 1.495 0C.671 0 0 .659 0 1.473C0 1.875 .171 2.253 .477 2.56L6.591 8.483L.477 14.417C.176 14.724 0 15.097 0 15.51"
			"C0 16.324 .671 16.983 1.495 16.983C1.897 16.983 2.238 16.851 2.519 16.565L9.531 9.699C9.917 9.325 10.077 8.947 10.077 8.489Z", .size = {10.077f, 16.983f}},
		{.data = "M8.501 10.084C8.965 10.079 9.346 9.91 9.717 9.534L16.572 2.517C16.853 2.236 16.991 1.902 16.991 1.495C16.991 .67 16.331 0 15.518 0C15.116 0 14.732 .169 14.429 .477L8.5 6.6L2.567 .477C2.265 .174 1.89 0 1.478 0"
			"C.665 0 0 .67 0 1.495C0 1.897 .145 2.23 .42 2.518L7.286 9.535C7.661 9.916 8.036 10.084 8.501 10.084Z", .size = {16.991f, 10.084f}}
	};
	const Disclosure *disclosure = (const Disclosure *)((const char *)view - offsetof(Disclosure, header));
	ControlSymbol *arrow = &arrows[disclosure->expanded];
	const Uint8 light = !disclosure->enabled ? 229 : disclosure->pressed ? 127 : 191, dark = !disclosure->enabled ? 64 : disclosure->pressed ? 230 : 128;
	const Uint8 level = ctx->dark ? dark : light;
	const float width = arrow->size.width / 2, height = arrow->size.height / 2;
	const SDL_FRect rect = {view->x + ARROW_CENTER - width / 2, view->y + (view->height - height) / 2, width, height};
	return control_draw_symbol(arrow, rect, (SDL_Color){level, level, level, 255}, (struct PathCache **)&disclosure->arrow_caches[disclosure->expanded], ctx);
}

static const ViewClass header_class = {.draw_content = draw_header, .get_drawn_bounds = view_draws_nearby};

static bool SDLCALL focus_ring_mask_bounds(const View *view, SDL_FRect *bounds, float *corner_radius) {
	*bounds = get_arrow_area(TO_VIEW(view, Disclosure));
	*corner_radius = FOCUS_RADIUS;
	return true;
}

static void SDLCALL get_accessibility(const View *view, AccessibilityElement *element) {
	const Disclosure *disclosure = TO_VIEW(view, Disclosure);
	element->role = ACCESSIBILITY_ROLE_DISCLOSURE_TRIANGLE;
	element->label = disclosure_get_title(disclosure);
	element->value = disclosure->expanded;
	element->enabled = disclosure->enabled;
}

// MARK: ---响应---
static bool is_inside(const Disclosure *disclosure, const Touch *touch) {
	const SDL_FPoint location = touch_get_location(touch, &disclosure->base);
	const SDL_FRect area = get_arrow_area(disclosure);
	return SDL_PointInRectFloat(&location, &area) || (touch->type == TOUCH_DIRECT && view_contains(&disclosure->header, location));
}

static void set_pressed(Disclosure *disclosure, bool pressed) {
	if (pressed != disclosure->pressed) view_set_needs_display(&disclosure->base);
	disclosure->pressed = pressed;
}

// 之后不能再使用 disclosure，on_change 中可能已经释放。
static void toggle(Disclosure *disclosure) {
	if (disclosure->animates) animation_begin(&disclosure->base, TOGGLE_ANIMATION);
	disclosure_set_expanded(disclosure, !disclosure->expanded);
	if (disclosure->animates) animation_end();
	if (disclosure->on_change) disclosure->on_change(disclosure);
}

static bool SDLCALL touch_began(View *view, Touch *touch) {
	Disclosure *disclosure = TO_VIEW(view, Disclosure);
	if (!is_inside(disclosure, touch)) return false;
	disclosure->tracking = disclosure->enabled;
	set_pressed(disclosure, disclosure->enabled);
	return true; // 关闭后仍然挡住后面的视图
}

static void SDLCALL touch_moved(View *view, Touch *touch) {
	Disclosure *disclosure = TO_VIEW(view, Disclosure);
	if (disclosure->tracking) set_pressed(disclosure, is_inside(disclosure, touch));
}

static void SDLCALL touch_cancelled(View *view, Touch *touch) {
	(void)touch;
	Disclosure *disclosure = TO_VIEW(view, Disclosure);
	disclosure->tracking = false;
	set_pressed(disclosure, false);
}

static void SDLCALL touch_ended(View *view, Touch *touch) {
	Disclosure *disclosure = TO_VIEW(view, Disclosure);
	touch_moved(view, touch);
	const bool toggles = disclosure->pressed;
	touch_cancelled(view, touch);
	if (toggles) toggle(disclosure);
}

static bool SDLCALL press_began(View *view, const KeyPress *press) {
	Disclosure *disclosure = TO_VIEW(view, Disclosure);
	if (!view->is_first_responder || !disclosure->enabled || press->key != SDLK_SPACE || press->modifiers & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI)) return false;
	if (!press->repeats) toggle(disclosure);
	return true;
}

static bool SDLCALL can_become_first_responder(const View *view) {
	return TO_VIEW(view, Disclosure)->enabled;
}

static const ViewResponder responder = {
	.touch_began = touch_began, .touch_moved = touch_moved, .touch_ended = touch_ended, .touch_cancelled = touch_cancelled,
	.accepts_first_mouse = view_always_accepts_first_mouse, .press_began = press_began, .can_become_first_responder = can_become_first_responder
};

// MARK: ---内容---
bool disclosure_set_title(Disclosure *disclosure, const char *title) {
	return label_set_text(&disclosure->label, title);
}

const char *disclosure_get_title(const Disclosure *disclosure) {
	return label_get_text(&disclosure->label);
}

View *disclosure_get_content_view(const Disclosure *disclosure) {
	return disclosure ? disclosure->content : NULL;
}

void disclosure_set_expanded(Disclosure *disclosure, bool expanded) {
	if (disclosure->expanded == expanded) return;
	disclosure->expanded = expanded;
	if (expanded) view_add_subview(&disclosure->base, disclosure->content);
	else view_remove_from_superview(disclosure->content);
	view_set_needs_layout(&disclosure->base);
}

void disclosure_set_enabled(Disclosure *disclosure, bool enabled) {
	disclosure->enabled = enabled;
	if (!enabled) disclosure->tracking = disclosure->pressed = false;
	view_set_needs_display(&disclosure->base);
}

// MARK: ---LifeCycle---
void disclosure_deinit(Disclosure *disclosure) {
	if (!disclosure) return;
	for (int i = 0; i < 2; i++) control_clear_symbol(&disclosure->arrow_caches[i]);
	view_release(disclosure->content); // 展开时，视图树持有的一份已经归还
	disclosure->content = NULL;
}

static void SDLCALL deinit_view(View *view) {
	disclosure_deinit(TO_VIEW(view, Disclosure));
}

static const ViewClass disclosure_class = {
	.get_drawn_bounds = view_draws_nearby, .focus_ring_mask_bounds = focus_ring_mask_bounds, .get_accessibility = get_accessibility, .deinit = deinit_view
};

bool disclosure_init(Disclosure *disclosure, const char *title) {
	*disclosure = (Disclosure){.enabled = true, .content = view_create()};
	View *base = &disclosure->base, *header = &disclosure->header;
	view_init(base);
	base->view_class = &disclosure_class;
	base->responder = &responder;
	base->focus_rule = FOCUS_SYSTEM;
	view_init(header);
	header->view_class = &header_class;
	header->axis = AXIS_HORIZONTAL;
	header->alignment_y = 0.5f;
	header->min_height = HEADER_HEIGHT;
	header->padding.left = TITLE_X;
	header->sizing_rule_horizontal = SIZING_RULE_GROW;
	view_add_subview(base, header);
	const bool copied = label_init(&disclosure->label, title);
	label_set_font(&disclosure->label, FONT_SIZE, FONT_WEIGHT_REGULAR);
	disclosure->label.text_color = COLOR_LABEL;
	disclosure->label.max_lines = 1;
	view_add_subview(header, &disclosure->label.base);
	if (!disclosure->content) return false;
	disclosure->content->spacing = 8;
	disclosure->content->padding.left = TITLE_X;
	disclosure->content->sizing_rule_horizontal = SIZING_RULE_GROW;
	return copied;
}

Disclosure *disclosure_create(const char *title) {
	Disclosure *disclosure = calloc(1, sizeof *disclosure);
	if (!disclosure) return NULL;
	const bool ok = disclosure_init(disclosure, title);
	view_manage_allocation(&disclosure->base);
	if (ok) return disclosure;
	view_release(&disclosure->base);
	return NULL;
}
