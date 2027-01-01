#include "Button.h"
#include "ButtonMark.h"
#include "ControlDraw.h"
#include "Foundation/utils.h"
#include "Graphics/Renderer.h"

#define DISABLED_OPACITY 0.5f      // 关闭后整个按钮的透明度
#define DISABLED_TEXT_OPACITY 0.6f // 文字更淡，与上面相乘
#define DISABLED_TITLE_OPACITY 0.292f // 复选框和单选按钮的标题，与 disabledControlTextColor 相同
#define SELECTED_OPACITY (13 / 255.0f) // 保持按下而窗口没有激活时，在底色上再加一层
#define BORDERLESS_RADIUS 4.0f        // 没有底色时，焦点框的圆角
#define FLASH_TIME SDL_MS_TO_NS(100) // 用按键触发时显示为按下的时间

// MARK: ---Draw---
static bool has_mark(const Button *button) {
	return button->type == BUTTON_TYPE_SWITCH || button->type == BUTTON_TYPE_RADIO;
}

static float SDLCALL get_opacity(const View *view) {
	const Button *button = TO_VIEW(view, Button);
	return button->enabled || has_mark(button) || !button->bordered ? 1 : DISABLED_OPACITY;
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

static bool draw_overlay(const View *view, SDL_Color color, ViewDrawContext *ctx) {
	View overlay = {
		.x = view->x, .y = view->y, .width = view->width, .height = view->height,
		.corner_radius = view->corner_radius, .background = background_color(color), .opacity = 1
	};
	return view_draw_background(&overlay, ctx);
}

// 对话框的默认按钮。自己设置过背景时，保持原来的样子。
static bool is_default(const Button *button) {
	const Background *background = &button->base.background;
	const SDL_Color fill = COLOR_FILL;
	return button->type == BUTTON_TYPE_PUSH && button->shortcut == SDLK_RETURN && background->type == BACKGROUND_COLOR && SDL_memcmp(&background->color, &fill, sizeof fill) == 0;
}

static bool SDLCALL button_draw(const View *view, ViewDrawContext *ctx) {
	const Button *button = TO_VIEW(view, Button);
	const bool pressed = button->pressed || button->flash_end;
	if (has_mark(button)) return draw_mark(button, ctx);
	if (button->image) ctx->label_color = COLOR_LABEL;
	if (!button->bordered) {
		ctx->label_color = !button->enabled ? COLOR_TERTIARY_LABEL : pressed ? COLOR_LABEL : COLOR_SECONDARY_LABEL;
		return true;
	}
	if (button->bezel_style == BEZEL_STYLE_GLASS) {
		if (!button->enabled) ctx->opacity *= DISABLED_TEXT_OPACITY;
		if (!button->enabled || !pressed || renderer_supports_liquid(ctx->renderer)) return true; // 玻璃自己会变暗或变亮
		return draw_overlay(view, button->pressed_color, ctx);
	}
	// 背景已经由 View 画好，在上面盖住或者叠加，再改变标题和图标的颜色。
	const bool on = button->type == BUTTON_TYPE_PUSH_ON_PUSH_OFF && button->state != CONTROL_STATE_OFF, accents = on || (button->enabled && is_default(button));
	if (accents && view_window_is_active(ctx)) {
		SDL_Color color = on ? control_get_selected_color(0, true, ctx->dark) : COLOR_ACCENT;
		if (!draw_overlay(view, color, ctx)) return false;
		ctx->label_color = control_get_mark_color((ControlFill){.accented = true, .enabled = true}, ctx->dark);
	} else if (on) {
		Uint8 level = ctx->dark ? 255 : 0;
		if (!draw_overlay(view, (SDL_Color){level, level, level, (Uint8)(SELECTED_OPACITY * 255)}, ctx)) return false;
	} else if (!button->enabled) {
		ctx->opacity *= DISABLED_TEXT_OPACITY; // 只影响子视图
	}
	return !button->enabled || !pressed || draw_overlay(view, button->pressed_color, ctx);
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
static void release_action(ButtonAction action) {
	if (action.removed) *action.removed = true; // 由正在调用的那一层释放
	else if (action.destroy_context) action.destroy_context(action.context);
}

void button_set_action(Button *button, void (SDLCALL *action)(Button *, void *), void *context, void (SDLCALL *destroy_context)(void *)) {
	if (button && !button->deinitializing) {
		ButtonAction old = button->action;
		button->action = action ? (ButtonAction){.invoke = action, .context = context, .destroy_context = destroy_context} : (ButtonAction){0};
		release_action(old); // 里面也可以重新设置动作或释放按钮
		if (action) return;
	}
	if (destroy_context) destroy_context(context);
}

void button_perform_click(Button *button) {
	if (!button || !button->enabled || button->deinitializing) return;
	if (button->type == BUTTON_TYPE_RADIO) button_set_state(button, CONTROL_STATE_ON);
	else if (button->type != BUTTON_TYPE_PUSH) button_set_state(button, button->state == CONTROL_STATE_ON ? CONTROL_STATE_OFF : CONTROL_STATE_ON);

	ButtonAction action = button->action;
	if (!action.invoke) return;
	// 同一动作递归点击时共用最外层的标记。动作被移除后，按钮本身也可能已经释放。
	bool removed = false;
	if (!action.removed) button->action.removed = &removed;
	action.invoke(button, action.context);
	if (action.removed) return;
	if (removed) release_action(action);
	else button->action.removed = NULL;
}

static void set_pressed(Button *button, bool pressed, SDL_FPoint location) {
	if (pressed != button->pressed) view_set_needs_display(&button->base);
	button->pressed = pressed;
	update_press(button, location);
}

bool button_is_enabled(const Button *button) {
	return button && button->enabled;
}

void button_set_enabled(Button *button, bool enabled) {
	if (!button || button->enabled == enabled) return;
	button->enabled = enabled;
	if (!enabled) {
		button->tracking = false;
		button->flash_end = 0;
		set_pressed(button, false, get_center(&button->base));
	}
	view_set_needs_display(&button->base);
}

void button_set_shortcut(Button *button, SDL_Keycode key) {
	button->shortcut = key;
	view_set_needs_display(&button->base);
}

void button_set_pressed_color(Button *button, SDL_Color color) {
	button->pressed_color = color;
	view_set_needs_display(&button->base);
}

void button_set_glass(Button *button, GlassEffect glass) {
	glass.press = button->glass.press;
	button->glass = glass;
	view_set_needs_display(&button->base);
}

void button_set_content_tint_color(Button *button, SDL_Color color) {
	button->content_tint_color = color;
	view_set_needs_display(&button->base);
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
	if (clicked) button_perform_click(button);
}

static bool press(Button *button, const KeyPress *press) {
	if (press->repeats && press->timestamp < button->flash_end) return true; // 按住不放时，每次显示完再触发下一次
	button->flash_end = press->timestamp + FLASH_TIME;
	update_press(button, get_center(&button->base));
	view_set_needs_display(&button->base);
	button_perform_click(button);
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
	if (!button || button->deinitializing) return;
	button->deinitializing = true;
	label_deinit(&button->label);
	button_mark_clear_cache(&button->check_cache);
	ButtonAction action = button->action;
	button->action = (ButtonAction){0};
	release_action(action);
}

void button_set_bezel_style(Button *button, BezelStyle style) {
	View *base = &button->base;
	bool glass = style == BEZEL_STYLE_GLASS;
	float radius = glass ? 1000 : control_get_bezel_metrics(button->control_size)->corner_radius; // 最多为高度的一半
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
		[BUTTON_TYPE_PUSH] = ACCESSIBILITY_ROLE_BUTTON, [BUTTON_TYPE_SWITCH] = ACCESSIBILITY_ROLE_CHECK_BOX,
		[BUTTON_TYPE_RADIO] = ACCESSIBILITY_ROLE_RADIO_BUTTON, [BUTTON_TYPE_PUSH_ON_PUSH_OFF] = ACCESSIBILITY_ROLE_CHECK_BOX
	};
	const Button *button = TO_VIEW(view, Button);
	element->role = roles[button->type];
	element->label = button_get_title(button);
	element->value = button->state == CONTROL_STATE_MIXED ? 2 : (float)button->state;
	element->enabled = button->enabled;
}

static const ViewClass button_class = {
	.prepare_draw = prepare_draw, .draw_content = button_draw, .get_opacity = get_opacity, .get_drawn_bounds = view_draws_nearby,
	.focus_ring_mask_bounds = focus_ring_mask_bounds, .update = button_update, .animatable = animatable, .get_accessibility = get_accessibility, .deinit = deinit_view
};

// MARK: ---样式---
static float mark_padding(const Button *button, const ButtonMarkMetrics *mark) {
	const char *title = button_get_title(button);
	return mark->length + (title && *title ? mark->gap : 0);
}

bool button_set_title(Button *button, const char *title) {
	if (!button || !label_set_text(&button->label, title)) return false;
	// 只有方框或圆圈时不留间距。不要像切换样式那样重设字号和其他边距。
	if (has_mark(button)) button->base.padding.left = mark_padding(button, button_mark_get_metrics(button->control_size));
	return true;
}

const char *button_get_title(const Button *button) {
	return button ? label_get_text(&button->label) : NULL;
}

// 换成现在的类型和大小的边距、字号和图标大小。
static void update_style(Button *button) {
	View *base = &button->base;
	const ButtonMarkMetrics *mark = button_mark_get_metrics(button->control_size);
	const ControlBezelMetrics *bezel = control_get_bezel_metrics(button->control_size);
	bool marked = has_mark(button);
	label_set_font(&button->label, marked ? mark->font_size : bezel->font_size, FONT_WEIGHT_REGULAR);
	const float vertical = control_get_vertical_padding(button->control_size, button->label.font);
	base->padding = marked ? (EdgeInset){.left = mark_padding(button, mark)} : !button->bordered ? (EdgeInset){0} : (EdgeInset){.top = vertical, .bottom = vertical, .left = bezel->padding, .right = bezel->padding};
	base->min_height = marked ? mark->length : button->bordered ? bezel->height : 0;
	if (button->image) control_set_icon_size(button->image, button->control_size);
	view_set_needs_layout(base);
}

void button_set_type(Button *button, ButtonType type) {
	button->type = type;
	button_set_bezel_style(button, BEZEL_STYLE_PUSH);
	if (has_mark(button) || !button->bordered) {
		float radius = has_mark(button) ? 0 : BORDERLESS_RADIUS;
		button->base.background = background_color((SDL_Color){0});
		button->base.corner_radius = (CornerRadii){radius, radius, radius, radius};
	}
	update_style(button);
}

void button_set_control_size(Button *button, ControlSize size) {
	button->control_size = size;
	if (button->bezel_style == BEZEL_STYLE_GLASS) update_style(button);
	else button_set_type(button, button->type);
}

void button_set_bordered(Button *button, bool bordered) {
	button->bordered = bordered;
	button_set_type(button, button->type);
}

void button_set_image(Button *button, View *image, ImagePosition position) {
	View *base = &button->base, *label = &button->label.base;
	if (button->image && button->image != image) view_destroy(button->image);
	button->image = image;
	label->hidden = image && position == IMAGE_POSITION_ONLY;
	base->spacing = image ? CONTROL_ICON_GAP : 0;
	view_set_needs_layout(base);
	if (!image) return;
	if (position == IMAGE_POSITION_TRAILING) view_insert_subview_right(base, image, label);
	else view_insert_subview_left(base, image, label);
	control_set_icon_size(image, button->control_size);
}

void button_set_radio_group(Button *button, const void *group) {
	if (button) button->radio_group = group;
}

static void deselect_others(Button *button) {
	if (!button->base.parent || !button->radio_group) return;
	for (View *view = button->base.parent->first_child; view; view = view->next_sibling) {
		if (view == &button->base || !view_is_kind_of(view, &button_class)) continue;
		Button *other = TO_VIEW(view, Button);
		if (other->type == BUTTON_TYPE_RADIO && other->radio_group == button->radio_group) button_set_state(other, CONTROL_STATE_OFF);
	}
}

void button_set_state(Button *button, ControlState state) {
	if (button->type == BUTTON_TYPE_RADIO && state == CONTROL_STATE_ON) deselect_others(button);
	if (state == button->state) return;
	button->state = state;
	view_set_needs_display(&button->base);
}

bool button_init(Button *button, const char *title) {
	*button = (Button){.enabled = true, .bordered = true, .pressed_color = COLOR_QUATERNARY_LABEL, .glass.tint_amount = GLASS_TINT_SYSTEM};
	View *base = &button->base;
	view_init(base);
	base->view_class = &button_class;
	base->responder = &responder;
	base->axis = AXIS_HORIZONTAL;
	base->alignment_x = base->alignment_y = 0.5f;
	base->focus_rule = FOCUS_SYSTEM;

	if (!label_init(&button->label, title)) return false;
	button->label.max_lines = 1;
	button_set_type(button, BUTTON_TYPE_PUSH);
	view_add_subview(base, &button->label.base);
	return true;
}

Button *button_create(const char *title) {
	Button *button = calloc(1, sizeof(Button));
	if (!button) return NULL;
	if (!button_init(button, title)) {
		free(button);
		return NULL;
	}
	view_manage_allocation(&button->base);
	return button;
}

static Button *create_marked(const char *title, ButtonType type) {
	Button *button = button_create(title);
	if (button) button_set_type(button, type);
	return button;
}

Button *button_create_checkbox(const char *title) {
	return create_marked(title, BUTTON_TYPE_SWITCH);
}

Button *button_create_radio(const char *title) {
	return create_marked(title, BUTTON_TYPE_RADIO);
}
