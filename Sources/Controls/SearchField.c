#include "SearchField.h"
#include "ControlDraw.h"
#include "Foundation/utils.h"
#include <stdlib.h>

// 以下从 macOS 27 的 NSSearchField 的图层读取，长度都从搜索框的边缘算起。
typedef struct Metrics {
	float height;
	struct { float x, width, height, text_x; } lens[2]; // 放大镜和它右边的文字，依次为没有菜单和有菜单时
	float clear_size;                                   // 清除按钮，位于右端与高度相同的正方形的正中
} Metrics;

static const Metrics metrics[CONTROL_SIZE_COUNT] = {
	[CONTROL_SIZE_REGULAR] = {24, {{6, 16, 15, 24}, {6.5f, 21, 15, 31}}, 15}, [CONTROL_SIZE_SMALL] = {20, {{4.5f, 13, 13, 18}, {5, 17, 13, 24}}, 13},
	[CONTROL_SIZE_MINI] = {16, {{4, 11, 11, 16}, {5, 15, 11, 21}}, 11}, [CONTROL_SIZE_LARGE] = {28, {{8, 16, 15, 28}, {9, 21, 15, 36}}, 15},
	[CONTROL_SIZE_EXTRA_LARGE] = {36, {{10, 16, 15, 32}, {11.5f, 21, 15, 41}}, 15}
};

#define MENU_X 1.0f        // 菜单的位置
#define MENU_DISTANCE 6.0f // 菜单到搜索框的距离
#define LONGEST_DELAY 500  // 毫秒，只有一个字时，每多一个字减少 100
#define SHORTEST_DELAY 200

enum { DEFAULT_RECENTS = 10, MAX_RECENTS = 254 };

typedef enum SearchPart { PART_NONE, PART_LENS, PART_CLEAR } SearchPart;

static SearchField *to_search(View *view) {
	return (SearchField *)view;
}

static const char *translate(const char *chinese, const char *english) {
	return prefers_chinese() ? chinese : english;
}

// MARK: ---位置---
static SearchPart find_part(const SearchField *search, SDL_FPoint location) {
	const View *view = &search->base;
	if (!search->field.enabled || !view_contains(view, location)) return PART_NONE;
	if (location.x < view->x + metrics[search->field.control_size].lens[search->recents_menu != NULL].text_x - 2) return PART_LENS;
	return search->field.length && location.x >= view->x + view->width - view->height ? PART_CLEAR : PART_NONE;
}

static void update_padding(SearchField *search) {
	const Metrics *m = &metrics[search->field.control_size];
	search->base.padding.left = m->lens[search->recents_menu != NULL].text_x;
	search->base.padding.right = m->height;
	view_set_needs_layout(&search->base);
}

// MARK: ---绘制---
static bool SDLCALL draw_content(const View *view, ViewDrawContext *ctx) {
	static ControlSymbol lenses[] = {
		{.data = "M11.6 6.4A4.7 4.7 0 1 1 2.2 6.4A4.7 4.7 0 0 1 11.6 6.4ZM10.4 9.9L13.7 13.2", .size = {16, 15}, .stroke = 1.35f},
		{.data = "M11.6 6.4A4.7 4.7 0 1 1 2.2 6.4A4.7 4.7 0 0 1 11.6 6.4ZM10.4 9.9L13.7 13.2M15.6 6.3L17.6 8.3L19.6 6.3", .size = {21, 15}, .stroke = 1.35f}
	};
	// 圆盘中间的叉方向相反，所以是空的。
	static ControlSymbol clear = {
		.data = "M7.5 1A6.5 6.5 0 1 0 7.5 14A6.5 6.5 0 0 0 7.5 1ZM5.6 4.75L7.5 6.65L9.4 4.75A.6 .6 0 0 1 10.25 5.6L8.35 7.5L10.25 9.4A.6 .6 0 0 1 9.4 10.25"
			"L7.5 8.35L5.6 10.25A.6 .6 0 0 1 4.75 9.4L6.65 7.5L4.75 5.6A.6 .6 0 0 1 5.6 4.75Z", .size = {15, 15}
	};
	SearchField *search = to_search((View *)view);
	const Metrics *m = &metrics[search->field.control_size];
	if (!text_field_class.draw_content(view, ctx)) return false;
	const bool has_menu = search->recents_menu, enabled = search->field.enabled;
	const SDL_Color normal = enabled ? COLOR_SECONDARY_LABEL : COLOR_TERTIARY_LABEL;
	const SDL_FRect lens = {view->x + m->lens[has_menu].x, view->y + (view->height - m->lens[has_menu].height) / 2, m->lens[has_menu].width, m->lens[has_menu].height};
	if (!control_draw_symbol(&lenses[has_menu], lens, normal, &search->lens_cache, ctx)) return false;
	if (!search->field.length) return true;
	const float size = m->clear_size, inset = (view->height - size) / 2;
	const bool pressed = search->pressed_part == PART_CLEAR && search->inside;
	return control_draw_symbol(&clear, (SDL_FRect){view->x + view->width - inset - size, view->y + inset, size, size}, pressed ? COLOR_LABEL : normal, &search->clear_cache, ctx);
}

static void SDLCALL get_accessibility(const View *view, AccessibilityElement *element) {
	text_field_class.get_accessibility(view, element);
	element->role = ACCESSIBILITY_ROLE_SEARCH_FIELD;
}

// MARK: ---搜索---
static void SDLCALL send_search(TextField *field) {
	SearchField *search = to_search(&field->base);
	search->waiting = false;
	if (search->on_search) search->on_search(search);
}

static int count_characters(const char *text) {
	int count = 0;
	while (*text) {
		SDL_StepUTF8(&text, NULL);
		count++;
	}
	return count;
}

static void SDLCALL text_did_change(TextField *field) {
	SearchField *search = to_search(&field->base);
	search->waiting = false;
	if (search->sends_whole_search_string && field->length) return;
	if (search->sends_search_string_immediately || !field->length) {
		send_search(field);
		return;
	}
	search->waiting = true;
	search->search_time = 0;
	view_set_needs_display(&field->base);
}

static void SDLCALL send_waiting(View *view) {
	if (to_search(view)->waiting) send_search(&to_search(view)->field);
}

static bool SDLCALL update(View *view, Uint64 now, Uint64 *next) {
	SearchField *search = to_search(view);
	bool changed = text_field_class.update(view, now, next);
	if (!search->waiting) return changed;
	if (!search->search_time) { // 从停止输入之后的第一次更新算起
		int delay = SDL_max(LONGEST_DELAY - (count_characters(search->field.text) - 1) * 100, SHORTEST_DELAY);
		search->search_time = now + SDL_MS_TO_NS(delay);
	}
	if (now >= search->search_time) view_perform_after_update(view, send_waiting);
	else view_request_update(next, search->search_time);
	return changed;
}

// 用户清空，先后调用 on_change 和 on_search。之后不能再使用 search，可能已经释放。
static void clear_text(SearchField *search) {
	search->waiting = false;
	text_field_set_text(&search->field, "");
	view_set_needs_display(&search->base);
	if (text_field_perform(&search->field, search->field.on_change)) send_search(&search->field);
}

// MARK: ---最近的搜索---
static void remove_recents(SearchField *search, int from) {
	if (search->recents_menu && search->recents_menu->is_open) menu_cancel_tracking(); // 菜单项借用这些文字
	while (search->recent_count > from) SDL_free(search->recents[--search->recent_count]);
	if (search->recent_count) return;
	SDL_free(search->recents);
	search->recents = NULL;
}

static int get_maximum(const SearchField *search) {
	return SDL_clamp(search->maximum_recents, 0, MAX_RECENTS);
}

// 放到最前面，重复的只保留一个。text 可以是 recents 中的一个。
static void add_recent(SearchField *search, const char *text) {
	int index = 0;
	while (index < search->recent_count && SDL_strcmp(search->recents[index], text) != 0) index++;
	char *added = index < search->recent_count ? search->recents[index] : NULL;
	if (!added) {
		char **recents = SDL_realloc(search->recents, (size_t)(search->recent_count + 1) * sizeof *recents);
		if (recents) search->recents = recents;
		added = recents ? SDL_strdup(text) : NULL;
		if (!added) return;
		search->recent_count++;
	}
	SDL_memmove(search->recents + 1, search->recents, (size_t)index * sizeof *search->recents);
	search->recents[0] = added;
	remove_recents(search, SDL_min(search->recent_count, get_maximum(search)));
}

static void SDLCALL choose_recent(MenuItem *item) {
	SearchField *search = item->menu->userdata;
	text_field_set_text(&search->field, menu_item_get_title(item));
	add_recent(search, menu_item_get_title(item));
	view_set_needs_display(&search->base);
	if (text_field_perform(&search->field, search->field.on_change)) send_search(&search->field);
}

static void SDLCALL clear_recents(MenuItem *item) {
	search_field_set_recents(item->menu->userdata, NULL, 0);
}

static void SDLCALL redraw(Menu *menu) {
	view_set_needs_display(&((SearchField *)menu->userdata)->base);
}

static void open_recents(SearchField *search) {
	static const char *const titles[][2] = {{"最近的搜索", "Recent Searches"}, {"清除最近的搜索", "Clear Recent Searches"}, {"没有最近的搜索", "No Recent Searches"}};
	Menu *menu = search->recents_menu;
	const View *view = &search->base;
	const bool any = search->recent_count > 0;
	menu_remove_all_items(menu);
	if (search->menu_needs_update) search->menu_needs_update(search, menu);
	if (menu->first_item) menu_add_separator(menu);
	MenuItem *heading = menu_add_item(menu, (char *)translate(titles[any ? 0 : 2][0], titles[any ? 0 : 2][1]), NULL, 0);
	if (heading) heading->enabled = false;
	for (int i = 0; i < search->recent_count; i++) menu_add_item(menu, search->recents[i], choose_recent, 0);
	if (any) {
		menu_add_separator(menu);
		menu_add_item(menu, (char *)translate(titles[1][0], titles[1][1]), clear_recents, 0);
	}
	menu_pop_up(menu, &search->base, (SDL_FPoint){view->x + MENU_X, view->y + view->height + MENU_DISTANCE});
}

static bool SDLCALL did_submit(TextField *field) {
	SearchField *search = to_search(&field->base);
	bool handled = search->on_search != NULL;
	if (search->recents_menu && field->length) add_recent(search, field->text);
	send_search(field);
	return handled;
}

// MARK: ---响应---
static void set_inside(SearchField *search, bool inside) {
	if (inside != search->inside) view_set_needs_display(&search->base);
	search->inside = inside;
}

static bool SDLCALL touch_began(View *view, Touch *touch) {
	SearchField *search = to_search(view);
	SearchPart part = find_part(search, touch_get_location(touch, view));
	if (part == PART_NONE || (part == PART_LENS && !search->recents_menu)) return text_field_responder.touch_began(view, touch);
	search->pressed_part = part;
	set_inside(search, true);
	if (part == PART_LENS && touch->type != TOUCH_DIRECT) { // 可以不松开直接滑到某一项
		open_recents(search);
		menu_begin_touch(touch);
	}
	return true;
}

static void SDLCALL touch_moved(View *view, Touch *touch) {
	SearchField *search = to_search(view);
	if (search->pressed_part == PART_NONE) {
		text_field_responder.touch_moved(view, touch);
	} else if (search->pressed_part == PART_LENS && touch->type != TOUCH_DIRECT) {
		menu_move_touch(touch);
	} else {
		set_inside(search, find_part(search, touch_get_location(touch, view)) == (SearchPart)search->pressed_part);
	}
}

static void SDLCALL touch_cancelled(View *view, Touch *touch) {
	SearchField *search = to_search(view);
	if (search->pressed_part == PART_NONE) text_field_responder.touch_cancelled(view, touch);
	search->pressed_part = PART_NONE;
	set_inside(search, false);
}

static void SDLCALL touch_ended(View *view, Touch *touch) {
	SearchField *search = to_search(view);
	if (search->pressed_part == PART_NONE) {
		text_field_responder.touch_ended(view, touch);
		return;
	}
	touch_moved(view, touch);
	SearchPart part = search->inside ? (SearchPart)search->pressed_part : PART_NONE;
	touch_cancelled(view, touch);
	if (part == PART_LENS && touch->type != TOUCH_DIRECT) {
		menu_end_touch(touch); // 可能执行了菜单项，之后不能再使用 search
	} else if (part == PART_LENS) {
		open_recents(search);
	} else if (part == PART_CLEAR) {
		view_become_first_responder(view);
		clear_text(search);
	}
}

static bool SDLCALL can_cancel_tracking(View *view, const Touch *touch, bool vertical) {
	return to_search(view)->pressed_part != PART_NONE || text_field_responder.can_cancel_tracking(view, touch, vertical);
}

static SDL_SystemCursor SDLCALL cursor_for_location(View *view, SDL_FPoint location) {
	return find_part(to_search(view), location) == PART_NONE ? text_field_responder.cursor_for_location(view, location) : view->cursor;
}

static bool SDLCALL press_began(View *view, const KeyPress *press) {
	SearchField *search = to_search(view);
	if (press->key != SDLK_ESCAPE || search->field.mark_length || !search->field.length) return text_field_responder.press_began(view, press);
	clear_text(search);
	return true;
}

// 不再输入时，还没有搜索的立即搜索。其中可能释放 search，所以回到更新时再执行。
static void SDLCALL first_responder_changed(View *view) {
	SearchField *search = to_search(view);
	text_field_responder.first_responder_changed(view);
	if (!view->is_first_responder && search->waiting) search->search_time = 1;
}

// MARK: ---LifeCycle---
void search_field_set_control_size(SearchField *search, ControlSize size) {
	const float height = metrics[size].height, radius = height / 2;
	text_field_set_control_size(&search->field, size);
	search->base.min_height = height;
	search->base.corner_radius = (CornerRadii){radius, radius, radius, radius};
	update_padding(search);
}

void search_field_set_shows_recents(SearchField *search, bool shows) {
	if (shows == (search->recents_menu != NULL)) return;
	if (shows) {
		search->recents_menu = menu_create();
		if (!search->recents_menu) return;
		search->recents_menu->userdata = search;
		search->recents_menu->did_close = redraw;
	} else {
		search->recents_menu->did_close = NULL; // 可能正打开着
		menu_destroy(search->recents_menu);
		search->recents_menu = NULL;
	}
	update_padding(search);
}

void search_field_set_recents(SearchField *search, const char *const *recents, int count) {
	remove_recents(search, 0);
	for (int i = SDL_min(count, get_maximum(search)) - 1; i >= 0; i--) add_recent(search, recents[i]);
	view_set_needs_display(&search->base);
}

void search_field_deinit(SearchField *search) {
	if (!search) return;
	search_field_set_shows_recents(search, false);
	remove_recents(search, 0);
	control_clear_symbol(&search->lens_cache);
	control_clear_symbol(&search->clear_cache);
	text_field_deinit(&search->field);
}

static void SDLCALL deinit_view(View *view) {
	search_field_deinit(to_search(view));
}

static const ViewClass *get_class(void) {
	static ViewClass view_class;
	if (view_class.superclass) return &view_class;
	view_class = view_class_inherit(&text_field_class);
	view_class.draw_content = draw_content;
	view_class.update = update;
	view_class.get_accessibility = get_accessibility;
	view_class.deinit = deinit_view;
	return &view_class;
}

static const ViewResponder *get_responder(void) {
	static ViewResponder responder;
	if (responder.touch_began) return &responder;
	responder = text_field_responder;
	responder.touch_moved = touch_moved;
	responder.touch_ended = touch_ended;
	responder.touch_cancelled = touch_cancelled;
	responder.can_cancel_tracking = can_cancel_tracking;
	responder.cursor_for_location = cursor_for_location;
	responder.press_began = press_began;
	responder.first_responder_changed = first_responder_changed;
	responder.touch_began = touch_began;
	return &responder;
}

bool search_field_init(SearchField *search) {
	static const TextFieldBehavior behavior = {.text_did_change = text_did_change, .did_submit = did_submit};
	*search = (SearchField){.maximum_recents = DEFAULT_RECENTS};
	if (!text_field_init(&search->field, NULL)) return false;
	search->base.view_class = get_class();
	search->base.responder = get_responder();
	search->field.behavior = &behavior;
	text_field_set_placeholder(&search->field, translate("搜索", "Search"));
	search_field_set_control_size(search, CONTROL_SIZE_REGULAR);
	return true;
}

SearchField *search_field_create(void) {
	SearchField *search = calloc(1, sizeof *search);
	if (!search) return NULL;
	if (!search_field_init(search)) {
		search_field_deinit(search);
		free(search);
		return NULL;
	}
	view_manage_allocation(&search->base);
	return search;
}
