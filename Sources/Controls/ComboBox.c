#include "ComboBox.h"
#include "View/SubviewInternal.h"
#include "ControlDraw.h"
#include "Foundation/utils.h"
#include "Platform/SystemPopup.h"
#include "TableView.h"
#include "View/EventMonitor.h"
#include "View/Window.h"
#include <stdlib.h>

// 以下从 macOS 27 的 NSComboBox 的图层和它的列表窗口中读取。
typedef struct Metrics {
	float height;
	float button_right, button_top, button_width, button_height, button_radius; // 箭头的底色，到右边和上边的距离
	float arrow_width;
	float row_height;
	float list_extra; // 列表比输入框宽多少
} Metrics;

static const Metrics metrics[CONTROL_SIZE_COUNT] = {
	[CONTROL_SIZE_REGULAR] = {24, 4, 3, 23.5f, 17.5f, 4.5f, 7.35f, 18, 8}, [CONTROL_SIZE_SMALL] = {20, 3, 3, 19.5f, 13.5f, 3.5f, 7.35f, 16, 16},
	[CONTROL_SIZE_MINI] = {16, 3, 3.5f, 15.5f, 9, 2.5f, 6.43f, 13, 20}, [CONTROL_SIZE_LARGE] = {28, 4, 4, 23, 19.5f, 5.5f, 8.94f, 18, 8},
	[CONTROL_SIZE_EXTRA_LARGE] = {36, 5, 5.5f, 29, 25.5f, 6.5f, 8.94f, 18, 1}
};

#define ARROW_RATIO (4.44f / 7.35f)
#define TEXT_GAP 6.0f        // 文字到箭头的距离
#define DISABLED_OPACITY 0.5f
#define LIST_LEFT 10.0f      // 列表的左边超出输入框多少
#define LIST_OVERLAP 1.0f    // 盖住输入框的边缘
#define LIST_PADDING 5.0f
#define LIST_RADIUS 13.0f
#define ROW_RADIUS 8.0f
#define ROW_TEXT_X 15.0f

enum { DEFAULT_VISIBLE_COUNT = 5 };

static ComboBox *to_combo(View *view) {
	return (ComboBox *)view;
}

// MARK: ---列表---
typedef struct ComboList {
	View base;       // 占满所在的窗口
	View panel;
	TableView table;
	ComboBox *combo; // 已经关闭时为 NULL
	Window *window;  // 单独的小窗口，画在组合框的窗口里面时为 NULL
	EventMonitor *monitor;
	SDL_FRect frame;   // panel 在组合框的窗口中的位置
	SDL_FRect opened;  // 打开时组合框在窗口中的位置
	int highlighted;   // 没有时为 -1
	SDL_FPoint pointer;
	bool follows_pointer; // 滚动之后，改为选中指针下面的一项。用键盘移动之后不跟随
	float followed;       // 已经按这个滚动位置选中
} ComboList;

typedef struct ComboRow {
	View base;
	Label label;
	const ComboList *list;
	int row;
} ComboRow;

static bool SDLCALL draw_row(const View *view, ViewDrawContext *ctx) {
	const ComboRow *row = TO_VIEW(view, ComboRow);
	if (row->row != row->list->highlighted) return true;
	ctx->label_color = control_get_mark_color((ControlFill){.accented = true, .enabled = true}, ctx->dark);
	return control_draw_shape((SDL_FRect){view->x, view->y, view->width, view->height}, SDL_min(ROW_RADIUS, view->height / 2), COLOR_ACCENT, ctx);
}

static void SDLCALL deinit_row(View *view) {
	label_deinit(&TO_VIEW(view, ComboRow)->label);
}

static const ViewClass row_class = {.draw_content = draw_row, .get_drawn_bounds = view_draws_nearby, .deinit = deinit_row};

static int SDLCALL get_row_count(TableView *table) {
	const ComboList *list = table->userdata;
	return list->combo ? list->combo->item_count : 0;
}

static View *SDLCALL get_cell(TableView *table, int index) {
	const ComboList *list = table->userdata;
	View *view = table_view_dequeue(table, "item");
	ComboRow *row = view ? TO_VIEW(view, ComboRow) : calloc(1, sizeof *row);
	if (!row) return NULL;
	if (!view) {
		view_init(&row->base);
		view_manage_allocation(&row->base);
		row->base.view_class = &row_class;
		row->base.axis = AXIS_HORIZONTAL;
		row->base.alignment_y = 0.5f;
		row->base.padding = (EdgeInset){.left = ROW_TEXT_X, .right = ROW_TEXT_X - LIST_PADDING};
		label_init(&row->label, NULL);
		label_set_font(&row->label, control_get_bezel_metrics(list->combo->field.control_size)->font_size, FONT_WEIGHT_REGULAR);
		row->label.text_color = COLOR_LABEL;
		row->label.max_lines = 1;
		row->label.base.sizing_rule_horizontal = SIZING_RULE_GROW; // 放不下时显示省略号
		view_add_subview(&row->base, &row->label.base);
		row->list = list;
	}
	row->row = index;
	label_set_text(&row->label, list->combo->items[index]);
	return &row->base;
}

static float get_offset(const ComboList *list) {
	return scroll_view_get_offset(&list->table.scroll).y;
}

// location 与列表的视图使用同一坐标。不在任何一项上时为 -1。
static int find_row(const ComboList *list, SDL_FPoint location) {
	const View *table = &list->table.base;
	if (!list->combo || !view_contains(table, location)) return -1;
	int row = (int)SDL_floorf((location.y - table->y - LIST_PADDING + get_offset(list)) / list->table.row_height);
	return row < list->combo->item_count ? row : -1;
}

static void highlight(ComboList *list, int row) {
	if (row == list->highlighted) return;
	list->highlighted = row;
	view_set_needs_display(&list->base);
}

static void highlight_at(ComboList *list, SDL_FPoint location) {
	int row = find_row(list, location);
	list->pointer = location;
	list->follows_pointer = true;
	list->followed = get_offset(list);
	if (row >= 0) highlight(list, row); // 移到外面时保持不变
}

static void highlight_with_key(ComboList *list, int row) {
	list->follows_pointer = false;
	highlight(list, row);
	if (row >= 0) table_view_reveal_row(&list->table, row);
}

static bool SDLCALL layout_list(View *view, LayoutStep step) {
	ComboList *list = TO_VIEW(view, ComboList);
	const SDL_FRect frame = list->window ? (SDL_FRect){0, 0, view->width, view->height} : list->frame;
	if (step == LAYOUT_WIDTH) list->panel.width = frame.w;
	if (step == LAYOUT_HEIGHT) list->panel.height = frame.h;
	if (step == LAYOUT_POSITION) list->panel.x = view->x + frame.x, list->panel.y = view->y + frame.y;
	return true;
}

static bool SDLCALL update_list(View *view, Uint64 now, Uint64 *next) {
	(void)now;
	(void)next;
	ComboList *list = TO_VIEW(view, ComboList);
	if (!list->follows_pointer || list->followed == get_offset(list)) return false;
	highlight_at(list, list->pointer);
	return true;
}

// 连同窗口一起销毁时，组合框可能还在。
static void SDLCALL deinit_list(View *view) {
	ComboList *list = TO_VIEW(view, ComboList);
	if (!list->combo) return;
	event_remove_monitor(list->monitor);
	list->combo->list = NULL;
}

static const ViewClass list_class = {.layout_subviews = layout_list, .update = update_list, .deinit = deinit_list};

// 画在组合框的窗口里面时，列表以外的地方仍然由下面的视图响应。
static View *SDLCALL hit_test_list(View *view, SDL_FPoint point) {
	View *hit = view_default_hit_test(view, point);
	return hit == view ? NULL : hit;
}

static const ViewResponder list_responder = {.hit_test = hit_test_list};

static ComboList *get_list(View *panel) {
	return (ComboList *)((char *)panel - offsetof(ComboList, panel));
}

static void SDLCALL hover(View *view, SDL_FPoint location, bool inside) {
	ComboList *list = get_list(view);
	bool moved = location.x != list->pointer.x || location.y != list->pointer.y;
	if (inside && moved) highlight_at(list, location);
}

static bool SDLCALL panel_touch_began(View *view, Touch *touch) {
	highlight_at(get_list(view), touch_get_location(touch, view));
	return true;
}

static void SDLCALL panel_touch_moved(View *view, Touch *touch) {
	highlight_at(get_list(view), touch_get_location(touch, view));
}

static void choose(ComboBox *combo, int row);

static void SDLCALL panel_touch_ended(View *view, Touch *touch) {
	ComboList *list = get_list(view);
	int row = find_row(list, touch_get_location(touch, view));
	if (row >= 0) choose(list->combo, row); // 之后不能再使用 list
}

static const ViewResponder panel_responder = {
	.touch_began = panel_touch_began, .touch_moved = panel_touch_moved, .touch_ended = panel_touch_ended, .hover = hover, .accepts_first_mouse = view_always_accepts_first_mouse
};

static int get_visible_count(const ComboBox *combo) {
	return SDL_clamp(combo->item_count, 1, SDL_max(1, combo->visible_item_count));
}

static ComboList *create_list(ComboBox *combo) {
	ComboList *list = calloc(1, sizeof *list);
	if (!list) return NULL;
	view_init(&list->base);
	view_manage_allocation(&list->base);
	list->base.view_class = &list_class;
	list->base.responder = &list_responder;
	list->base.appearance = view_is_dark(&combo->base) ? APPEARANCE_DARK : APPEARANCE_LIGHT;
	list->combo = combo;
	list->highlighted = -1;
	view_init(&list->panel);
	list->panel.responder = &panel_responder;
	list->panel.sizing_rule_horizontal = list->panel.sizing_rule_vertical = SIZING_RULE_FIXED;
	TableView *table = &list->table;
	table_view_init(table);
	table->row_count = get_row_count;
	table->cell_for_row = get_cell;
	table->userdata = list;
	table->row_height = metrics[combo->field.control_size].row_height;
	table->allows_selection = false; // 由 panel 响应
	table->base.focus_rule = FOCUS_NONE;
	table->base.padding = (EdgeInset){LIST_PADDING, LIST_PADDING, LIST_PADDING, LIST_PADDING};
	if (combo->item_count > get_visible_count(combo)) table->base.padding.bottom = 0; // 与 NSComboBox 相同，滚动到底时最后一项紧贴底边
	table->scroll.bar_size = combo->field.control_size;
	table->base.sizing_rule_horizontal = table->base.sizing_rule_vertical = SIZING_RULE_GROW;
	view_add_subview(&list->panel, &table->base);
	view_add_subview(&list->base, &list->panel);
	return list;
}

static void set_border(View *panel, float width) {
	panel->border = (Border){.width = width, .color = color_create_dynamic((SDL_Color){0, 0, 0, 40}, (SDL_Color){255, 255, 255, 45})};
}

// 放到单独的小窗口中，可以超出 owner。圆角和阴影由系统提供。
static bool show_in_popup(ComboList *list, Window *owner) {
	list->window = window_create_popup(owner, list->frame, false);
	if (!list->window) return false;
	bool dark = list->base.appearance == APPEARANCE_DARK;
	if (system_popup_set_corner_radius(list->window->handle, LIST_RADIUS, dark) <= 0) set_border(&list->panel, 1);
	list->panel.background = background_material_behind_window(material_get_dynamic(MATERIAL_MENU));
	window_set_content_view(list->window, &list->base);
	view_release(&list->base);
	view_layout(&list->base);
	return true;
}

static void show_in_window(ComboList *list, View *root) {
	View *panel = &list->panel;
	list->frame.x = SDL_max(0, SDL_min(list->frame.x, root->width - list->frame.w));
	panel->corner_radius = (CornerRadii){LIST_RADIUS, LIST_RADIUS, LIST_RADIUS, LIST_RADIUS};
	panel->background = background_material(material_get_dynamic(MATERIAL_MENU));
	panel->shadow = (Shadow){.color = {0, 0, 0, 255}, .radius = 22, .offset_y = 8, .opacity = 0.28f}; // 与菜单相同
	panel->clip_to_bounds = true;
	set_border(panel, 0.5f);
	list->base.floating = true;
	view_attach_subview(root, &list->base);
	SDL_FPoint origin = root->bounds_origin;
	view_layout_in(&list->base, (SDL_FRect){root->x + origin.x, root->y + origin.y, root->width, root->height});
}

// MARK: ---打开和关闭---
static View *get_root(View *view) {
	while (view->parent) view = view->parent;
	return view;
}

static SDL_FRect get_window_frame(const View *view) {
	SDL_FPoint from = view_convert_to_root(view, (SDL_FPoint){view->x, view->y}), to = view_convert_to_root(view, (SDL_FPoint){view->x + view->width, view->y + view->height});
	return (SDL_FRect){from.x, from.y, to.x - from.x, to.y - from.y};
}

// 列表可以占据的范围，相对于窗口。owner 为 NULL 时不能超出窗口。
static void get_limits(const View *root, const Window *owner, float *top, float *bottom) {
	SDL_Rect screen;
	int y;
	*top = 0;
	*bottom = root->height;
	SDL_DisplayID display = owner ? SDL_GetDisplayForWindow(owner->handle) : 0;
	if (!display || !SDL_GetWindowPosition(owner->handle, NULL, &y) || !SDL_GetDisplayUsableBounds(display, &screen)) return;
	float unit = view_get_window_unit(owner->handle);
	*top = (float)(screen.y - y) / unit;
	*bottom = (float)(screen.y + screen.h - y) / unit;
}

static bool contains(SDL_FRect rect, SDL_FPoint point) {
	return point.x >= rect.x && point.x < rect.x + rect.w && point.y >= rect.y && point.y < rect.y + rect.h;
}

static bool is_on_button(const ComboBox *combo, SDL_FPoint location) {
	const View *view = &combo->base;
	return combo->field.enabled && view_contains(view, location) && location.x >= view->x + view->width - view->padding.right + TEXT_GAP / 2;
}

// 在列表和箭头以外按下时关闭，点箭头由 touch_began 处理。
static bool SDLCALL close_outside(const MonitoredEvent *event, void *userdata) {
	ComboBox *combo = userdata;
	const ComboList *list = combo->list;
	if (!list || (list->window && event->root == &list->base)) return true;
	if (event->root == get_root(&combo->base)) {
		if (!list->window && contains(list->frame, event->location)) return true;
		if (is_on_button(combo, view_convert_from_root(&combo->base, event->location))) return true;
	}
	combo_box_close(combo);
	return true;
}

static int find_item(const ComboBox *combo, const char *text) {
	for (int i = 0; i < combo->item_count; i++) {
		if (SDL_strcmp(combo->items[i], text) == 0) return i;
	}
	return -1;
}

void combo_box_open(ComboBox *combo) {
	View *view = &combo->base, *root = get_root(view);
	if (combo->list || !combo->field.enabled || !combo->item_count || root == view) return;
	const Metrics *m = &metrics[combo->field.control_size];
	Window *owner = window_find(view_get_window(view));
	ComboList *list = create_list(combo);
	if (!list) return;
	const SDL_FRect opened = list->opened = get_window_frame(view);
	const float height = (float)get_visible_count(combo) * m->row_height + LIST_PADDING * 2;
	for (int i = owner ? 0 : 1; i < 2; i++) { // 不能使用小窗口时，画在窗口里面
		float top, bottom;
		get_limits(root, i ? NULL : owner, &top, &bottom);
		list->frame = (SDL_FRect){opened.x - LIST_LEFT, opened.y + opened.h - LIST_OVERLAP, opened.w + m->list_extra, height};
		float above = opened.y + LIST_OVERLAP - height;
		if (list->frame.y + height > bottom && above >= top) list->frame.y = above;
		if (i) show_in_window(list, root);
		else if (show_in_popup(list, owner)) break;
	}
	combo->list = list;
	combo->selected_index = find_item(combo, combo->field.text);
	list->highlighted = combo->selected_index;
	// 选中的一项在最上面，与 NSComboBox 相同，之前的不会露出一半。
	if (list->highlighted > 0) scroll_view_scroll_to(&list->table.scroll, 0, LIST_PADDING + (float)list->highlighted * m->row_height);
	list->monitor = event_add_local_monitor(EVENT_MASK_MOUSE_DOWN, close_outside, combo, NULL);
	if (list->window) {
		window_order_front(list->window);
		SDL_FPoint origin = window_get_popup_origin(list->window); // 可能被系统移进屏幕
		list->frame.x = origin.x;
		list->frame.y = origin.y;
	}
	view_set_needs_display(view);
}

void combo_box_close(ComboBox *combo) {
	ComboList *list = combo->list;
	if (!list) return;
	combo->list = NULL;
	combo->sliding = false;
	list->combo = NULL;
	event_remove_monitor(list->monitor);
	view_set_needs_display(&combo->base);
	if (list->window) window_close(list->window); // 回到主循环之后销毁
	else view_destroy(&list->base);
}

static void SDLCALL close_list(View *view) {
	combo_box_close(to_combo(view));
}

// 之后不能再使用 combo，on_select 中可能已经释放。
static void choose(ComboBox *combo, int row) {
	combo_box_close(combo);
	if (row < 0) return;
	combo_box_select_index(combo, row);
	if (combo->base.is_first_responder) text_field_select(&combo->field, 0, combo->field.length);
	if (combo->on_select) combo->on_select(combo);
}

// MARK: ---绘制---
static bool SDLCALL draw_content(const View *view, ViewDrawContext *ctx) {
	static ControlSymbol arrow = {.data = "M.76 .76L3.675 3.68L6.59 .76", .size = {7.35f, 4.44f}, .stroke = 1.52f};
	ComboBox *combo = to_combo((View *)view);
	const Metrics *m = &metrics[combo->field.control_size];
	if (!text_field_class.draw_content(view, ctx)) return false;
	const SDL_FRect button = {
		view->x + view->width - m->button_right - m->button_width, view->y + (view->height - m->height) / 2 + m->button_top, m->button_width, m->button_height
	};
	ViewDrawContext inner = *ctx;
	if (!combo->field.enabled) inner.opacity *= DISABLED_OPACITY;
	if (!control_draw_shape(button, m->button_radius, COLOR_FILL, &inner)) return false;
	const float width = m->arrow_width, height = width * ARROW_RATIO;
	const SDL_FRect rect = {button.x + (button.w - width) / 2, button.y + (button.h - height) / 2, width, height};
	return control_draw_symbol(&arrow, rect, combo->field.enabled ? COLOR_LABEL : COLOR_TERTIARY_LABEL, &combo->arrow_cache, ctx);
}

static void SDLCALL get_accessibility(const View *view, AccessibilityElement *element) {
	text_field_class.get_accessibility(view, element);
	element->role = ACCESSIBILITY_ROLE_COMBO_BOX;
}

// 组合框移动、改变大小或者隐藏之后，列表不再对着它。
static bool SDLCALL update(View *view, Uint64 now, Uint64 *next) {
	const ComboList *list = to_combo(view)->list;
	if (list) {
		SDL_FRect frame = get_window_frame(view);
		if (!SDL_RectsEqualEpsilon(&frame, &list->opened, 0.5f)) view_perform_after_update(view, close_list);
	}
	return text_field_class.update(view, now, next);
}

// MARK: ---输入---
static void complete(ComboBox *combo) {
	TextField *field = &combo->field;
	if (field->caret != field->length || field->anchor != field->length || !field->length) return;
	for (int i = 0; i < combo->item_count; i++) {
		if (SDL_strncmp(combo->items[i], field->text, field->length) != 0) continue;
		text_field_append_completion(field, combo->items[i] + field->length);
		return;
	}
}

static void SDLCALL text_did_change(TextField *field) {
	ComboBox *combo = to_combo(&field->base);
	size_t length = field->length;
	if (combo->completes && length > combo->typed_length) complete(combo); // 删除时不补全
	combo->typed_length = length;
	combo->selected_index = find_item(combo, field->text);
	if (combo->list) highlight_with_key(combo->list, combo->selected_index);
}

static bool SDLCALL press_began(View *view, const KeyPress *press) {
	ComboBox *combo = to_combo(view);
	ComboList *list = combo->list;
	bool plain = !(press->modifiers & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI | SDL_KMOD_SHIFT)) && !combo->field.mark_length;
	if (!plain) return text_field_responder.press_began(view, press);
	if (!list && press->key == SDLK_DOWN && combo->item_count) {
		combo_box_open(combo);
		return true;
	}
	if (!list) return text_field_responder.press_began(view, press);
	switch (press->key) {
		case SDLK_DOWN: highlight_with_key(list, SDL_min(list->highlighted + 1, combo->item_count - 1)); return true;
		case SDLK_UP: highlight_with_key(list, list->highlighted < 0 ? combo->item_count - 1 : SDL_max(list->highlighted - 1, 0)); return true;
		case SDLK_RETURN: case SDLK_KP_ENTER: choose(combo, list->highlighted); return true;
		case SDLK_ESCAPE: combo_box_close(combo); return true;
		default: return text_field_responder.press_began(view, press);
	}
}

static void SDLCALL first_responder_changed(View *view) {
	text_field_responder.first_responder_changed(view);
	to_combo(view)->typed_length = to_combo(view)->field.length;
	if (!view->is_first_responder) combo_box_close(to_combo(view));
}

// MARK: ---指针---
// 组合框的窗口中的位置，换算到列表的视图中。
static SDL_FPoint to_list(const ComboList *list, SDL_FPoint location) {
	return list->window ? (SDL_FPoint){location.x - list->frame.x, location.y - list->frame.y} : location;
}

static bool SDLCALL touch_began(View *view, Touch *touch) {
	ComboBox *combo = to_combo(view);
	if (!is_on_button(combo, touch_get_location(touch, view))) return text_field_responder.touch_began(view, touch);
	combo->on_button = true;
	combo->sliding = false;
	if (touch->type == TOUCH_DIRECT) return true; // 松开时才打开，否则无法滚动外面的列表
	bool opens = !combo->list;
	view_become_first_responder(view);
	if (opens) combo_box_open(combo);
	else combo_box_close(combo);
	combo->sliding = opens && combo->list;
	return true;
}

static void SDLCALL touch_moved(View *view, Touch *touch) {
	ComboBox *combo = to_combo(view);
	if (!combo->on_button) text_field_responder.touch_moved(view, touch);
	else if (combo->sliding && combo->list && find_row(combo->list, to_list(combo->list, touch->location)) >= 0) highlight_at(combo->list, to_list(combo->list, touch->location));
}

static void SDLCALL touch_cancelled(View *view, Touch *touch) {
	ComboBox *combo = to_combo(view);
	if (!combo->on_button) text_field_responder.touch_cancelled(view, touch);
	combo->on_button = combo->sliding = false;
}

static void SDLCALL touch_ended(View *view, Touch *touch) {
	ComboBox *combo = to_combo(view);
	if (!combo->on_button) {
		text_field_responder.touch_ended(view, touch);
		return;
	}
	bool slides = combo->sliding, inside = is_on_button(combo, touch_get_location(touch, view));
	touch_cancelled(view, touch);
	if (touch->type == TOUCH_DIRECT && inside && touch->tap_count) {
		view_become_first_responder(view);
		if (combo->list) combo_box_close(combo);
		else combo_box_open(combo);
	} else if (slides && combo->list && !inside) {
		int row = find_row(combo->list, to_list(combo->list, touch->location));
		if (row >= 0) choose(combo, row);
	}
}

static bool SDLCALL can_cancel_tracking(View *view, const Touch *touch, bool vertical) {
	return to_combo(view)->on_button || text_field_responder.can_cancel_tracking(view, touch, vertical);
}

static SDL_SystemCursor SDLCALL cursor_for_location(View *view, SDL_FPoint location) {
	return is_on_button(to_combo(view), location) ? view->cursor : text_field_responder.cursor_for_location(view, location);
}

// MARK: ---内容---
bool combo_box_add_item(ComboBox *combo, const char *title) {
	if (combo->item_count == combo->item_capacity) {
		int capacity = SDL_max(8, combo->item_capacity * 2);
		char **items = SDL_realloc(combo->items, (size_t)capacity * sizeof *items);
		if (!items) return false;
		combo->items = items;
		combo->item_capacity = capacity;
	}
	char *copy = SDL_strdup(title ? title : "");
	if (!copy) return false;
	combo_box_close(combo);
	combo->items[combo->item_count++] = copy;
	combo->selected_index = find_item(combo, combo->field.text);
	return true;
}

void combo_box_remove_all_items(ComboBox *combo) {
	combo_box_close(combo);
	for (int i = 0; i < combo->item_count; i++) SDL_free(combo->items[i]);
	combo->item_count = 0;
	combo->selected_index = -1;
}

void combo_box_select_index(ComboBox *combo, int index) {
	bool valid = index >= 0 && index < combo->item_count;
	text_field_set_text(&combo->field, valid ? combo->items[index] : "");
	combo->selected_index = valid ? index : -1;
	combo->typed_length = combo->field.length;
	view_set_needs_display(&combo->base);
}

void combo_box_set_control_size(ComboBox *combo, ControlSize size) {
	const Metrics *m = &metrics[size];
	combo_box_close(combo);
	text_field_set_control_size(&combo->field, size);
	combo->base.min_height = m->height;
	combo->base.padding.right = m->button_right + m->button_width + TEXT_GAP;
	view_set_needs_layout(&combo->base);
}

// MARK: ---LifeCycle---
void combo_box_deinit(ComboBox *combo) {
	if (!combo) return;
	combo_box_remove_all_items(combo);
	SDL_free(combo->items);
	combo->items = NULL;
	combo->item_count = combo->item_capacity = 0;
	control_clear_symbol(&combo->arrow_cache);
	text_field_deinit(&combo->field);
}

static void SDLCALL deinit_view(View *view) {
	combo_box_deinit(to_combo(view));
}

static const ViewClass *get_class(void) {
	static ViewClass view_class;
	if (view_class.superclass) return &view_class;
	view_class = view_class_inherit(&text_field_class);
	view_class.draw_content = draw_content;
	view_class.update = update;
	view_class.get_accessibility = get_accessibility;
	view_class.did_hide = view_class.did_move_to_window = view_class.window_did_resign_key = close_list;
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

bool combo_box_init(ComboBox *combo) {
	static const TextFieldBehavior behavior = {.text_did_change = text_did_change};
	*combo = (ComboBox){.visible_item_count = DEFAULT_VISIBLE_COUNT, .selected_index = -1};
	if (!text_field_init(&combo->field, NULL)) return false;
	combo->base.view_class = get_class();
	combo->base.responder = get_responder();
	combo->field.behavior = &behavior;
	combo_box_set_control_size(combo, CONTROL_SIZE_REGULAR);
	return true;
}

ComboBox *combo_box_create(void) {
	ComboBox *combo = calloc(1, sizeof *combo);
	if (!combo) return NULL;
	if (!combo_box_init(combo)) {
		combo_box_deinit(combo);
		free(combo);
		return NULL;
	}
	view_manage_allocation(&combo->base);
	return combo;
}
