#include "Foundation/utils.h"
#include "Graphics/Renderer.h"
#include "Platform/SystemFocus.h"
#include "Platform/SystemMenu.h"
#include "ViewInternal.h"

// 以下数值与 macOS 27 的焦点框一致，由实测得到。
#define RING_OUTSET 3.0f // 比视图大一圈
#define RING_WIDTH 3.5f  // 向内盖住视图边缘 0.5

#ifdef SDL_PLATFORM_APPLE
#define COMMAND_MOD SDL_KMOD_GUI
#else
#define COMMAND_MOD SDL_KMOD_CTRL
#endif

// MARK: ---第一响应者---
static bool can_become(const View *view, bool keyboard_navigation) {
	if (view->focus_rule == FOCUS_NONE || view->width <= 0 || view->height <= 0) return false;
	if (view->focus_rule == FOCUS_SYSTEM && !keyboard_navigation) return false;
	return !view->responder || !view->responder->can_become_first_responder || view->responder->can_become_first_responder(view);
}

static View *find_first_responder(View *view) {
	if (view_is_hidden(view)) return NULL;
	if (view->is_first_responder) return view;
	View *found = NULL;
	for (View *child = view->first_child; child && !found; child = child->next_sibling) found = find_first_responder(child);
	return found;
}

View *view_get_first_responder(View *root) {
	View *found = root ? find_first_responder(root) : NULL;
	return found && can_become(found, focus_get_preferences(false).keyboard_navigation) ? found : NULL;
}

// 把 view 中的第一响应者换成 target，返回是否有变化。
static bool assign(View *view, const View *target) {
	bool changed = view->is_first_responder != (view == target);
	view->is_first_responder = view == target;
	if (changed) view_set_needs_display(view);
	if (changed && view->responder && view->responder->first_responder_changed) view->responder->first_responder_changed(view);
	for (View *child = view->first_child; child; child = child->next_sibling) changed |= assign(child, target);
	return changed;
}

bool view_become_first_responder(View *view) {
	if (!view) return false;
	View *root = view;
	while (root->parent) root = root->parent;
	SDL_FRect frame = {view->x, view->y, view->width, view->height};
	if (assign(root, view) && !view_is_tracking_touch()) view_scroll_rect_to_visible(view, frame); // 点击时不滚动，点击的位置才不会移动
	return view->is_first_responder;
}

bool view_resign_first_responder(View *view) {
	return view && view->is_first_responder && view_end_editing(view);
}

bool view_end_editing(View *view) {
	return view && assign(view, NULL);
}

// 按顺序遍历，记录第一响应者前后可以切换的视图。
typedef struct FocusSearch {
	bool keyboard_navigation;
	bool passed; // 已经经过第一响应者
	View *first, *last, *before, *after;
} FocusSearch;

// 隐藏的视图不能切换到，但第一响应者隐藏后，仍然从它的位置继续。
static void search(View *view, bool visible, FocusSearch *result) {
	visible = visible && !view_is_hidden(view);
	if (view->is_first_responder) {
		result->passed = true;
	} else if (visible && can_become(view, result->keyboard_navigation)) {
		if (!result->first) result->first = view;
		result->last = view;
		if (!result->passed) result->before = view;
		else if (!result->after) result->after = view;
	}
	for (View *child = view->first_child; child; child = child->next_sibling) search(child, visible, result);
}

bool view_focus_next(View *root, bool backward) {
	if (!root) return false;
	FocusSearch result = {.keyboard_navigation = focus_get_preferences(false).keyboard_navigation};
	search(root, true, &result);
	View *next = backward ? result.before : result.after;
	if (!next) next = backward ? result.last : result.first;
	return next && view_become_first_responder(next);
}

// MARK: ---按键---
bool view_perform_key_equivalent(View *view, const KeyPress *press) {
	if (view_is_hidden(view)) return false;
	if (view->responder && view->responder->perform_key_equivalent && view->responder->perform_key_equivalent(view, press)) return true;
	for (View *child = view->first_child; child; child = child->next_sibling) {
		if (view_perform_key_equivalent(child, press)) return true;
	}
	return false;
}

static bool (SDLCALL *perform_in_main_menu)(View *view, const KeyPress *press);
static bool (SDLCALL *handle_menu_event)(View *view, const SDL_Event *event);

void view_set_main_menu_handler(bool (SDLCALL *perform_key_equivalent)(View *view, const KeyPress *press), bool (SDLCALL *handle_event)(View *view, const SDL_Event *event)) {
	perform_in_main_menu = perform_key_equivalent;
	handle_menu_event = handle_event;
}

bool view_send_menu_event(View *root, const SDL_Event *event) {
	if (!handle_menu_event || event->type < SDL_EVENT_USER) return false;
	View *responder = view_get_first_responder(root);
	return handle_menu_event(responder ? responder : root, event);
}

static bool perform_shortcut(View *root, const KeyPress *press) {
	if (view_perform_key_equivalent(root, press)) return true;
	View *responder = view_get_first_responder(root);
	return perform_in_main_menu && perform_in_main_menu(responder ? responder : root, press);
}

typedef enum PressType { PRESS_BEGAN, PRESS_ENDED, PRESS_MODIFIERS } PressType;

// 从 view 到最外层，由第一个处理的视图响应。
static bool send_press(View *view, PressType type, const KeyPress *press) {
	for (; view; view = view->parent) {
		const ViewResponder *responder = view->responder;
		if (!responder) continue;
		bool (SDLCALL *method)(View *view, const KeyPress *press) =
			type == PRESS_BEGAN ? responder->press_began : type == PRESS_ENDED ? responder->press_ended : responder->modifiers_changed;
		view_guard(view);
		if (method && method(view, press)) return true;
		if (!view_is_guarded()) return true; // 回调中已经销毁
	}
	return false;
}

static bool is_chinese_punctuation(SDL_Keycode key) {
	return (key >= 0x3000 && key <= 0x303f) || (key >= 0xff00 && key <= 0xff5e) || key == 0xa5 || key == 0xb7 || (key >= 0x2010 && key <= 0x2026);
}

// macOS 的中文输入法使用自己的键盘布局，标点为“，”“。”“【”等，换回键盘上印的字符，快捷键才能对应。
static SDL_Keycode get_printed_key(SDL_Keycode key, SDL_Scancode scancode, bool shifted) {
	static const struct { SDL_Scancode scancode; char plain, shifted; } keys[] = {
		{SDL_SCANCODE_COMMA, ',', '<'}, {SDL_SCANCODE_PERIOD, '.', '>'}, {SDL_SCANCODE_SLASH, '/', '?'}, {SDL_SCANCODE_SEMICOLON, ';', ':'},
		{SDL_SCANCODE_APOSTROPHE, '\'', '"'}, {SDL_SCANCODE_LEFTBRACKET, '[', '{'}, {SDL_SCANCODE_RIGHTBRACKET, ']', '}'},
		{SDL_SCANCODE_BACKSLASH, '\\', '|'}, {SDL_SCANCODE_GRAVE, '`', '~'}, {SDL_SCANCODE_MINUS, '-', '_'}, {SDL_SCANCODE_1, '1', '!'},
		{SDL_SCANCODE_4, '4', '$'}, {SDL_SCANCODE_6, '6', '^'}, {SDL_SCANCODE_9, '9', '('}, {SDL_SCANCODE_0, '0', ')'}
	};
	if (!is_chinese_punctuation(key)) return key;
	for (size_t i = 0; i < SDL_arraysize(keys); i++) {
		if (keys[i].scancode == scancode) return (SDL_Keycode)(shifted ? keys[i].shifted : keys[i].plain);
	}
	return key;
}

static bool is_modifier(SDL_Keycode key) {
	return (key >= SDLK_LCTRL && key <= SDLK_RGUI) || key == SDLK_MODE || key == SDLK_LEVEL5_SHIFT || key == SDLK_CAPSLOCK;
}

// 大写锁定多数在按下时改变，Wayland 在松开时才知道，没有改变时只发送按下。
static bool changes_modifiers(const SDL_KeyboardEvent *key) {
	static bool caps;
	bool changed = key->type == SDL_EVENT_KEY_DOWN || key->key != SDLK_CAPSLOCK || caps != !!(key->mod & SDL_KMOD_CAPS);
	caps = key->mod & SDL_KMOD_CAPS;
	return changed && !key->repeat;
}

static bool ignores_text; // 按下时已经处理，随后收到的文字不再输入

// 与 NSApplication 相同：先从第一响应者开始询问，都不处理时弹出菜单。
static void send_context_menu_key(View *root, const KeyPress *press) {
	for (View *view = view_get_first_responder(root); view; view = view->parent) {
		if (!view->responder || !view->responder->context_menu_key_down) continue;
		view_guard(view);
		if (view->responder->context_menu_key_down(view, press) || !view_is_guarded()) return;
	}
	if (!press->repeats) view_show_context_menu_for_selection(view_get_first_responder(root));
}

void view_send_key(View *root, const SDL_KeyboardEvent *key) {
	ignores_text = false;
	PressType type = is_modifier(key->key) ? PRESS_MODIFIERS : key->type == SDL_EVENT_KEY_DOWN ? PRESS_BEGAN : PRESS_ENDED;
	if (type == PRESS_MODIFIERS && !changes_modifiers(key)) return;
	const KeyPress press = {
		.key = get_printed_key(key->key, key->scancode, false), .scancode = key->scancode, .modifiers = key->mod, .repeats = key->repeat,
		.shifted_key = get_printed_key(SDL_GetKeyFromScancode(key->scancode, SDL_KMOD_SHIFT, false), key->scancode, true), .timestamp = SDL_GetTicksNS()
	};
	View *modal = view_find_modal(root);
	if (modal) { // 菜单打开时，其他视图不会收到按键
		if (type == PRESS_BEGAN) modal->responder->press_began(modal, &press);
		return;
	}
	static const EventMask types[] = {[PRESS_BEGAN] = EVENT_MASK_KEY_DOWN, [PRESS_ENDED] = EVENT_MASK_KEY_UP, [PRESS_MODIFIERS] = EVENT_MASK_FLAGS_CHANGED};
	if (!view_send_to_monitors(root, (MonitoredEvent){.type = types[type], .modifiers = press.modifiers, .timestamp = press.timestamp, .press = &press})) {
		ignores_text = type == PRESS_BEGAN;
		return;
	}
	if (type != PRESS_BEGAN) {
		send_press(view_get_first_responder(root), type, &press);
		return;
	}
	if (!(press.modifiers & COMMAND_MOD)) view_abort_tool_tip();
	// 顺序与 NSApplication 的 sendEvent: 相同。
	bool is_command = press.modifiers & (SDL_KMOD_CTRL | SDL_KMOD_GUI);
	if (is_command && perform_shortcut(root, &press)) return;
	if (system_menu_is_key(key)) {
		ignores_text = true;
		send_context_menu_key(root, &press);
		return;
	}
	if (send_press(view_get_first_responder(root), PRESS_BEGAN, &press)) return;
	if (!is_command && perform_shortcut(root, &press)) return;
	bool is_tab = press.key == SDLK_TAB && !(press.modifiers & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI));
	if (is_tab) view_focus_next(root, press.modifiers & SDL_KMOD_SHIFT);
}

// MARK: ---命令---
View *view_find_command_target(View *view, Command command, MenuItem *item, CommandState *state) {
	CommandState found = COMMAND_UNHANDLED;
	for (; view && command; view = view->parent) {
		if (view->responder && view->responder->validate_command) found = view->responder->validate_command(view, command, item);
		if (found != COMMAND_UNHANDLED) break;
	}
	if (state) *state = found;
	return found == COMMAND_UNHANDLED ? NULL : view;
}

bool view_send_command(View *view, Command command) {
	while (view && view->parent) view = view->parent;
	View *responder = view_get_first_responder(view);
	CommandState state;
	View *target = view_find_command_target(responder ? responder : view, command, NULL, &state);
	if (!target || state != COMMAND_ENABLED || !target->responder->perform_command) return false;
	view_set_needs_display(target);
	target->responder->perform_command(target, command); // 之后不能再使用 target，可能已经销毁
	return true;
}

// MARK: ---文字---
static View *get_text_receiver(View *root) {
	View *view = ignores_text || view_find_modal(root) ? NULL : view_get_first_responder(root); // 菜单打开时不输入文字
	return view && view->responder ? view : NULL;
}

void view_send_text(View *root, const char *text) {
	View *view = get_text_receiver(root);
	if (view && view->responder->insert_text) view->responder->insert_text(view, text);
}

void view_send_marked_text(View *root, const char *text, int start, int length) {
	View *view = get_text_receiver(root);
	if (view && view->responder->set_marked_text) view->responder->set_marked_text(view, text, start, length);
}

// MARK: ---焦点框---
bool view_draw_focus_ring(const View *view, ViewDrawContext *ctx) {
	if (!view->is_first_responder || !view->shows_focus_ring || !view_is_drawing_to_screen()) return true;
	// 窗口没有激活时按键不会送到这里，不显示焦点框。
	SDL_Window *window = ctx->renderer->window;
	if (window && !(SDL_GetWindowFlags(window) & SDL_WINDOW_INPUT_FOCUS)) return true;
	FocusPreferences preferences = focus_get_preferences(ctx->dark);
	if (!can_become(view, preferences.keyboard_navigation)) return true;
	CornerRadii radii = view->corner_radius;
	SDL_FRect bounds = {view->x, view->y, view->width, view->height};
	const ViewClass *view_class = view_get_class(view);
	float radius = 0;
	if (view_class->focus_ring_mask_bounds && view_class->focus_ring_mask_bounds(view, &bounds, &radius)) radii = (CornerRadii){radius, radius, radius, radius};
	View ring = {
		.x = bounds.x - RING_OUTSET, .y = bounds.y - RING_OUTSET,
		.width = bounds.w + RING_OUTSET * 2, .height = bounds.h + RING_OUTSET * 2,
		.corner_radius = {
			radii.top_left + RING_OUTSET, radii.top_right + RING_OUTSET,
			radii.bottom_left + RING_OUTSET, radii.bottom_right + RING_OUTSET
		},
		.border = {.width = RING_WIDTH, .color = preferences.ring_color},
		.opacity = 1
	};
	return view_draw_background(&ring, ctx);
}
