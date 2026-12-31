#include "Button.h"
#include "ButtonMark.h"
#include "Foundation/utils.h"
#include "Graphics/Renderer.h"

// 以下数值与 macOS 27 的 NSButton 一致，由实测得到。
#define FONT_SIZE 13.0f
#define PADDING_X 12.0f
#define PADDING_Y 4.0f
#define MIN_HEIGHT 24.0f
#define CORNER_RADIUS 6.0f
#define DISABLED_OPACITY 0.5f      // 关闭后整个按钮的透明度
#define DISABLED_TEXT_OPACITY 0.6f // 文字更淡，与上面相乘
#define DISABLED_TITLE_OPACITY 0.292f // 复选框和单选按钮的标题，与 disabledControlTextColor 相同
#define FLASH_TIME SDL_MS_TO_NS(100) // 用按键触发时显示为按下的时间

// MARK: ---Draw---
static bool has_mark(const Button *button) {
	return button->type != BUTTON_TYPE_PUSH;
}

static float SDLCALL get_opacity(const View *view) {
	const Button *button = TO_VIEW(view, Button);
	return button->enabled || has_mark(button) ? 1 : DISABLED_OPACITY;
}

// 方框和圆圈的位置，padding 的左边留出了它们的空间。
static SDL_FRect get_mark_bounds(const Button *button) {
	const View *view = &button->base;
	float length = button_mark_get_metrics(button->control_size)->length;
	return (SDL_FRect){view->x, view->y + (view->height - length) / 2, length, length};
}

static bool draw_mark(const Button *button, ViewDrawContext *ctx) {
	SDL_FRect bounds = get_mark_bounds(button);
	const ButtonMark mark = {
		.size = button->control_size, .state = button->state, .round = button->type == BUTTON_TYPE_RADIO,
		.pressed = button->pressed || button->flash_end, .enabled = button->enabled
	};
	if (!button_mark_draw(&mark, (SDL_FPoint){bounds.x, bounds.y}, &((Button *)button)->check_cache, ctx)) return false;
	if (!button->enabled) ctx->opacity *= DISABLED_TITLE_OPACITY; // 只影响子视图，也就是标题
	return true;
}

static bool SDLCALL focus_ring_mask_bounds(const View *view, SDL_FRect *bounds, float *corner_radius) {
	const Button *button = TO_VIEW(view, Button);
	if (!has_mark(button)) return false;
	*bounds = get_mark_bounds(button);
	*corner_radius = button->type == BUTTON_TYPE_RADIO ? bounds->w / 2 : button_mark_get_metrics(button->control_size)->corner_radius;
	return true;
}

static bool SDLCALL can_become_first_responder(const View *view) {
	return TO_VIEW(view, Button)->enabled;
}

static bool SDLCALL button_draw(const View *view, ViewDrawContext *ctx) {
	const Button *button = TO_VIEW(view, Button);
	if (has_mark(button)) return draw_mark(button, ctx);
	if (!button->enabled) {
		ctx->opacity *= DISABLED_TEXT_OPACITY; // 背景已经画好，只影响子视图
		return true;
	}
	if (!button->pressed && !button->flash_end) return true;
	if (button->bezel_style == BEZEL_STYLE_GLASS && renderer_supports_liquid(ctx->renderer)) return true; // 玻璃自己会变暗或变亮
	View overlay = {
		.x = view->x, .y = view->y, .width = view->width, .height = view->height,
		.corner_radius = view->corner_radius, .background = background_color(button->pressed_color), .opacity = 1
	};
	return view_draw_background(&overlay, ctx);
}

// 换成现在的色调和文字颜色。文字是子视图，之后才比较变化，所以颜色也带动画。
static void update_glass(Button *button) {
	if (button->bezel_style != BEZEL_STYLE_GLASS) return;
	GlassPress press = button->shown_glass.press;
	button->shown_glass = glass_resolve(button->glass);
	button->shown_glass.press = press;
	button->shown_glass.dark |= view_is_dark(&button->base);
	button->shown_glass.tint_color = color_resolve(button->glass.tint_color, button->shown_glass.dark);
	button->label.text_color = button->content_tint_color.a ? button->content_tint_color : glass_get_content_color(&button->shown_glass);
}

static void SDLCALL prepare_draw(View *view) {
	update_glass(TO_VIEW(view, Button));
}

static void SDLCALL animatable(View *view, AnimatableList *list) {
	Button *button = TO_VIEW(view, Button);
	if (button->bezel_style != BEZEL_STYLE_GLASS) return;
	update_glass(button);
	animatable_add_glass(list, &button->shown_glass);
}

// pressed 或 flash_end 改变后调用。
static void update_press(Button *button, SDL_FPoint point) {
	bool pressed = button->bezel_style == BEZEL_STYLE_GLASS && (button->pressed || button->flash_end);
	if (pressed == button->glass_pressed) return;
	button->glass_pressed = pressed;
	view_press_glass(&button->base, &button->shown_glass, pressed, point, button->glass.dark || view_is_dark(&button->base) ? GLASS_PRESS_SHADE : -GLASS_PRESS_SHADE);
}

static SDL_FPoint get_center(const View *view) {
	return (SDL_FPoint){view->x + view->width / 2, view->y + view->height / 2};
}

// MARK: ---响应---
static void send_click(Button *button) {
	if (button->type == BUTTON_TYPE_RADIO) button_set_state(button, CONTROL_STATE_ON);
	else if (button->type == BUTTON_TYPE_SWITCH) button_set_state(button, button->state == CONTROL_STATE_ON ? CONTROL_STATE_OFF : CONTROL_STATE_ON);
	if (button->on_click) button->on_click(button); // 里面可能释放 button
}

static void set_pressed(Button *button, bool pressed, SDL_FPoint location) {
	if (pressed != button->pressed) view_set_needs_display(&button->base);
	button->pressed = pressed;
	update_press(button, location);
}

static bool SDLCALL touch_began(View *view, Touch *touch) {
	Button *button = TO_VIEW(view, Button);
	button->tracking = button->enabled;
	set_pressed(button, button->enabled, touch_get_location(touch, view));
	return true; // 关闭后仍然挡住后面的视图
}

static void SDLCALL touch_moved(View *view, Touch *touch) {
	Button *button = TO_VIEW(view, Button);
	SDL_FPoint location = touch_get_location(touch, view);
	set_pressed(button, button->tracking && button->enabled && view_contains(view, location), location);
}

static void SDLCALL touch_cancelled(View *view, Touch *touch) {
	Button *button = TO_VIEW(view, Button);
	button->tracking = false;
	set_pressed(button, false, touch_get_location(touch, view));
}

static void SDLCALL touch_ended(View *view, Touch *touch) {
	Button *button = TO_VIEW(view, Button);
	touch_moved(view, touch);
	bool clicked = button->pressed;
	touch_cancelled(view, touch);
	if (clicked) send_click(button);
}

static bool press(Button *button, const KeyPress *press) {
	if (press->repeats && press->timestamp < button->flash_end) return true; // 按住不放时，每次显示完再触发下一次
	button->flash_end = press->timestamp + FLASH_TIME;
	update_press(button, get_center(&button->base));
	view_set_needs_display(&button->base);
	send_click(button);
	return true;
}

static bool accepts(const Button *button, const KeyPress *press) {
	return button->enabled && !(press->modifiers & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI));
}

// 为第一响应者时，按空格等于点击。
static bool SDLCALL press_began(View *view, const KeyPress *key) {
	Button *button = TO_VIEW(view, Button);
	return view->is_first_responder && accepts(button, key) && key->key == SDLK_SPACE && press(button, key);
}

static bool SDLCALL perform_key_equivalent(View *view, const KeyPress *key) {
	Button *button = TO_VIEW(view, Button);
	SDL_Keycode code = key->key == SDLK_KP_ENTER ? SDLK_RETURN : key->key;
	return button->shortcut && code == button->shortcut && accepts(button, key) && press(button, key);
}

static const ViewResponder responder = {
	.touch_began = touch_began, .touch_moved = touch_moved, .touch_ended = touch_ended, .touch_cancelled = touch_cancelled,
	.accepts_first_mouse = view_always_accepts_first_mouse, .press_began = press_began, .perform_key_equivalent = perform_key_equivalent, .can_become_first_responder = can_become_first_responder
};

static bool SDLCALL button_update(View *view, Uint64 now, Uint64 *next) {
	Button *button = TO_VIEW(view, Button);
	if (!button->flash_end) return false;
	if (now < button->flash_end) {
		view_request_update(next, button->flash_end);
		return false;
	}
	button->flash_end = 0;
	update_press(button, get_center(view));
	return true;
}

// MARK: ---LifeCycle---
static void SDLCALL deinit_view(View *view) {
	button_deinit(TO_VIEW(view, Button));
}

void button_deinit(Button *button) {
	if (!button) return;
	label_deinit(&button->label);
	button_mark_clear_cache(&button->check_cache);
}

void button_set_bezel_style(Button *button, BezelStyle style) {
	View *base = &button->base;
	bool glass = style == BEZEL_STYLE_GLASS;
	float radius = glass ? 1000 : CORNER_RADIUS; // 最多为高度的一半
	button->bezel_style = style;
	base->corner_radius = (CornerRadii){radius, radius, radius, radius};
	base->background = glass ? background_glass(&button->shown_glass) : background_color(COLOR_FILL);
	button->shown_glass.press = (GlassPress){0};
	button->glass_pressed = false;
	button->label.text_color = COLOR_LABEL;
	update_glass(button);
}

static void SDLCALL get_accessibility(const View *view, AccessibilityElement *element) {
	static const AccessibilityRole roles[] = {
		[BUTTON_TYPE_PUSH] = ACCESSIBILITY_ROLE_BUTTON, [BUTTON_TYPE_SWITCH] = ACCESSIBILITY_ROLE_CHECK_BOX, [BUTTON_TYPE_RADIO] = ACCESSIBILITY_ROLE_RADIO_BUTTON
	};
	const Button *button = TO_VIEW(view, Button);
	element->role = roles[button->type];
	element->label = button->label.text;
	element->value = button->state == CONTROL_STATE_MIXED ? 2 : (float)button->state;
	element->enabled = button->enabled;
}

static const ViewClass button_class = {
	.prepare_draw = prepare_draw, .draw_content = button_draw, .get_opacity = get_opacity, .get_drawn_bounds = view_draws_nearby,
	.focus_ring_mask_bounds = focus_ring_mask_bounds, .update = button_update, .animatable = animatable, .get_accessibility = get_accessibility, .deinit = deinit_view
};

// MARK: ---复选框和单选按钮---
// 换成现在的类型的边距和字号。
static void update_style(Button *button) {
	View *base = &button->base;
	const ButtonMarkMetrics *metrics = button_mark_get_metrics(button->control_size);
	bool marked = has_mark(button), titled = button->label.text && *button->label.text;
	base->padding = marked ? (EdgeInset){.left = metrics->length + (titled ? metrics->gap : 0)}
		: (EdgeInset){.top = PADDING_Y, .bottom = PADDING_Y, .left = PADDING_X, .right = PADDING_X};
	base->min_height = marked ? metrics->length : MIN_HEIGHT;
	label_set_font(&button->label, marked ? metrics->font_size : FONT_SIZE, FONT_WEIGHT_REGULAR);
	view_set_needs_layout(base);
}

void button_set_type(Button *button, ButtonType type) {
	button->type = type;
	button_set_bezel_style(button, BEZEL_STYLE_PUSH);
	if (type != BUTTON_TYPE_PUSH) {
		button->base.background = background_color((SDL_Color){0});
		button->base.corner_radius = (CornerRadii){0};
	}
	update_style(button);
}

void button_set_control_size(Button *button, ControlSize size) {
	button->control_size = size;
	if (has_mark(button)) update_style(button);
}

void button_set_state(Button *button, ControlState state) {
	// 与 NSButton 相同，同一个父视图中动作相同的单选按钮为一组。
	bool exclusive = button->type == BUTTON_TYPE_RADIO && state == CONTROL_STATE_ON && button->on_click && button->base.parent;
	for (View *view = exclusive ? button->base.parent->first_child : NULL; view; view = view->next_sibling) {
		if (view == &button->base || !view_is_kind_of(view, &button_class)) continue;
		Button *other = TO_VIEW(view, Button);
		if (other->type == BUTTON_TYPE_RADIO && other->on_click == button->on_click) button_set_state(other, CONTROL_STATE_OFF);
	}
	if (state == button->state) return;
	button->state = state;
	view_set_needs_display(&button->base);
}

void button_init(Button *button, char *title) {
	*button = (Button){.enabled = true, .pressed_color = COLOR_QUATERNARY_LABEL, .glass.tint_amount = GLASS_TINT_SYSTEM};
	View *base = &button->base;
	view_init(base);
	base->view_class = &button_class;
	base->responder = &responder;
	base->axis = AXIS_HORIZONTAL;
	base->alignment_x = base->alignment_y = 0.5f;
	base->focus_rule = FOCUS_SYSTEM;

	label_init(&button->label, title);
	button->label.max_lines = 1;
	button_set_type(button, BUTTON_TYPE_PUSH);
	view_add_subview(base, &button->label.base);
}

Button *button_create(char *title) {
	Button *button = calloc(1, sizeof(Button));
	if (!button) return NULL;
	button_init(button, title);
	button->base.allocated = true;
	return button;
}

static Button *create_marked(char *title, ButtonType type) {
	Button *button = button_create(title);
	if (button) button_set_type(button, type);
	return button;
}

Button *button_create_checkbox(char *title) {
	return create_marked(title, BUTTON_TYPE_SWITCH);
}

Button *button_create_radio(char *title) {
	return create_marked(title, BUTTON_TYPE_RADIO);
}
