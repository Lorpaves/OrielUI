#include "MenuSource.h"
#include "TextEditing.h"

static const MainMenuSource *main_source;
// 最近弹出的菜单。关闭之后仍然保留，选择的一项要回到主循环才执行。
static struct { Menu *menu; View *view; SDL_Window *window; bool is_context; } popped;
static const void *chosen; // 可能已经销毁
static bool chosen_in_popup;
static SystemTextAction chosen_action; // 系统的文字菜单中的一项
static Uint32 event_type;

typedef enum MenuEvent {
	MENU_EVENT_CHOOSE,
	MENU_EVENT_CHOOSE_TEXT,
	MENU_EVENT_CLOSE
} MenuEvent;

// MARK: ---内容---
bool menu_source_contains(const Menu *menu, const void *target) {
	if (!menu || menu == target) return menu;
	for (const MenuItem *item = menu->first_item; item; item = item->next) {
		if (item == target || (item->submenu && menu_source_contains(item->submenu, target))) return true;
	}
	return false;
}

static bool is_known(const void *target) {
	return menu_source_contains(popped.menu, target) || (main_source && main_source->contains(target));
}

void menu_source_fill_item(SystemMenuItem *out, const MenuItem *item) {
	*out = (SystemMenuItem){
		.item = item, .title = menu_item_get_title(item), .key_equivalent = item->key_equivalent, .modifiers = item->key_equivalent_modifiers,
		.state = item->state == MENU_ITEM_ON ? 1 : item->state == MENU_ITEM_MIXED ? -1 : 0, .enabled = item->enabled, .hidden = item->hidden,
		.is_separator = item->is_separator, .submenu = item->submenu, .role = item->submenu ? item->submenu->role : MENU_ROLE_NONE
	};
	if (!item->submenu) menu_write_shortcut(item, out->shortcut, sizeof out->shortcut);
}

static bool get_item(const void *menu, int index, SystemMenuItem *out) {
	if (!menu) return main_source && main_source->get_item(index, out);
	if (!is_known(menu)) return false;
	const MenuItem *item = ((const Menu *)menu)->first_item;
	while (item && index-- > 0) item = item->next;
	if (item) menu_source_fill_item(out, item);
	return item;
}

bool menu_source_contains_view(const View *root, const View *target) {
	if (!root || root == target) return root;
	for (const View *child = root->first_child; child; child = child->next_sibling) {
		if (menu_source_contains_view(child, target)) return true;
	}
	return false;
}

// 弹出菜单的视图，菜单打开时可能已经移除，这时为最外层的视图。
static View *get_popup_view(void) {
	View *root = view_get_root(popped.window);
	return menu_source_contains_view(root, popped.view) ? popped.view : root;
}

// 菜单栏对应正在使用的窗口。
static View *get_main_view(void) {
	View *root = view_get_root(SDL_GetKeyboardFocus());
	SDL_Window **windows = root ? NULL : SDL_GetWindows(NULL);
	for (int i = 0; windows && windows[i] && !root; i++) {
		if (!(SDL_GetWindowFlags(windows[i]) & SDL_WINDOW_HIDDEN)) root = view_get_root(windows[i]);
	}
	SDL_free(windows);
	View *responder = view_get_first_responder(root);
	return responder ? responder : root;
}

static void update(const void *shown) {
	Menu *menu = shown ? (Menu *)shown : main_source ? main_source->get_menu() : NULL;
	if (!menu || (shown && !is_known(shown))) return;
	bool in_popup = popped.menu && popped.menu->is_open && menu_source_contains(popped.menu, menu);
	menu_update(menu, in_popup ? get_popup_view() : get_main_view(), in_popup && popped.is_context);
}

// MARK: ---事件---
// 菜单打开时在 SDL_PumpEvents 中，发送一个事件，回到主循环再执行，这时可以增删视图。
static void push_event(MenuEvent code) {
	SDL_PushEvent(&(SDL_Event){.user = {.type = event_type, .code = code, .data1 = &event_type}});
}

static void choose(const void *item) {
	chosen = item;
	chosen_in_popup = popped.menu && popped.menu->is_open && menu_source_contains(popped.menu, item);
	push_event(MENU_EVENT_CHOOSE);
}

static void choose_text(SystemTextAction action) {
	chosen_action = action;
	push_event(MENU_EVENT_CHOOSE_TEXT);
}

// 输入框可能已经移除，这时放弃修改。
static void perform_text(void) {
	SystemTextChanges changes = chosen_action == SYSTEM_TEXT_ACTION_EDIT ? system_text_menu_take_changes() : (SystemTextChanges){0};
	View *view = popped.menu && popped.menu->text_source && popped.view && get_popup_view() == popped.view ? popped.view : NULL;
	if (view && (chosen_action != SYSTEM_TEXT_ACTION_EDIT || changes.edit_count)) {
		view_set_needs_display(view);
		popped.menu->text_source->perform(view, chosen_action, &changes);
	}
	system_text_changes_destroy(&changes);
}

static void close_popup(void) {
	push_event(MENU_EVENT_CLOSE);
}

static void finish_popup(void) {
	if (!popped.menu || !popped.menu->is_open) return;
	popped.menu->is_open = false;
	view_set_needs_display(NULL);
	menu_notify(popped.menu, popped.menu->did_close);
}

static bool SDLCALL handle_event(View *responder, const SDL_Event *event) {
	if (!event_type || event->type != event_type || event->user.data1 != &event_type) return false;
	finish_popup(); // did_close 在 action 之前调用，里面可能销毁菜单
	if (event->user.code == MENU_EVENT_CHOOSE_TEXT) perform_text();
	if (event->user.code != MENU_EVENT_CHOOSE) return true;
	MenuItem *item = chosen && is_known(chosen) ? (MenuItem *)chosen : NULL;
	chosen = NULL;
	if (!item) return true;
	View *view = chosen_in_popup ? get_popup_view() : NULL;
	menu_perform_action(item, view ? view : responder);
	return true;
}

static bool SDLCALL perform_key_equivalent(View *view, const KeyPress *press) {
	return main_source && main_source->perform_key_equivalent(view, press);
}

static const SystemMenuSource *get_source(void) {
	static const SystemMenuSource source = {
		.update = update, .get_item = get_item, .choose = choose, .begin_tracking = menu_cancel_tracking, .tick = view_refresh_windows, .close = close_popup, .choose_text = choose_text
	};
	if (!event_type) event_type = SDL_RegisterEvents(1);
	view_set_main_menu_handler(perform_key_equivalent, handle_event);
	return &source;
}

// MARK: ---Public---
bool menu_source_show_main(const MainMenuSource *source, bool shown) {
	main_source = source;
	return system_menu_show(shown ? get_source() : NULL) || (get_source(), false);
}

bool menu_source_uses_system(void) {
	// 设置为 0 时总是自己画，用来在 macOS 和 Windows 上检查 Linux 的菜单。
	return SDL_GetHintBoolean("ORIELUI_SYSTEM_MENU", true);
}

// 选中的第一行在窗口中的范围。
static SDL_FRect get_text_rect(View *view, float unit) {
	SDL_FRect rect;
	if (!view->responder->selection_anchor_rect || !view->responder->selection_anchor_rect(view, &rect)) rect = (SDL_FRect){view->x, view->y, view->width, view->height};
	const SDL_FPoint first = view_convert_to_root(view, (SDL_FPoint){rect.x, rect.y}), last = view_convert_to_root(view, (SDL_FPoint){rect.x + rect.w, rect.y + rect.h});
	return (SDL_FRect){first.x * unit, first.y * unit, (last.x - first.x) * unit, (last.y - first.y) * unit};
}

bool menu_source_pop_up(Menu *menu, const MenuItem *item, View *view, SDL_FPoint point, bool is_context) {
	if (!menu_source_uses_system()) return false;
	SDL_Window *window = view_get_window(view);
	if (!window) return false;
	float unit = view_get_window_unit(window);
	popped.menu = menu;
	popped.view = view;
	popped.window = window;
	popped.is_context = is_context;
	menu->is_open = true;
	SystemTextMenu text = {0};
	const bool has_text = is_context && menu->text_source && system_text_menu_is_available() && menu->text_source->describe(view, &text);
	if (has_text) {
		text.rect = get_text_rect(view, unit);
		text.font_size *= unit;
		text.width *= unit;
	}
	const SystemMenuPlacement placement = {
		.point = {point.x * unit, point.y * unit}, .item = item, .minimum_width = menu->minimum_width * unit, .is_context = is_context, .text = has_text ? &text : NULL, .dark = view_is_dark(view)
	};
	const bool shown = system_menu_pop_up(get_source(), window, menu, &placement);
	SDL_free((void *)text.text);
	SDL_free((void *)text.selections);
	if (shown) return true;
	menu->is_open = false;
	popped.menu = NULL;
	return false;
}

void menu_source_cancel(void) {
	if (!popped.menu || !popped.menu->is_open) return;
	system_menu_cancel();
	finish_popup();
}

void menu_source_forget(const Menu *menu) {
	if (popped.menu == menu) popped.menu = NULL;
}
