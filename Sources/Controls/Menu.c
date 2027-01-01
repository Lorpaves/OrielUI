#include "Menu.h"
#include "View/SubviewInternal.h"
#include "ControlText.h"
#include "MainMenu.h"
#include "MenuSource.h"
#include "Foundation/CallbackContext.h"
#include "Foundation/math.h"
#include "Label.h"
#include "ScrollView.h"
#include "Shape.h"
#include <stdlib.h>

// 以下数值与 macOS 27 的右键菜单一致，由实测得到。
#define PADDING 5.0f        // 四周，子菜单也叠进去这么多
#define ROW_HEIGHT 24.0f
#define SEPARATOR_HEIGHT 11.0f
#define CORNER_RADIUS 13.0f
#define ROW_RADIUS 8.0f
#define TITLE_X 16.0f       // 没有对勾时文字的位置
#define MARKED_TITLE_X 30.0f
#define ITEM_X (MARKED_TITLE_X - MENU_ITEM_TITLE_X) // 每一项的左边，用于对准某一项
#define MARK_X 13.0f
#define TRAILING 18.0f      // 快捷键和箭头到右边的距离
#define COLUMN_GAP 20.0f
#define FONT_SIZE 13.0f
#define SCREEN_MARGIN 5.0f  // 到窗口边缘的距离
#define ARROW_HEIGHT 24.0f  // 放不下时，上下各留出一条放箭头
#define ARROW_SIZE 13.0f
#define SCROLL_SPEED 384.0f // 指针停在箭头上时滚动的快慢
#define SCROLL_DELAY SDL_MS_TO_NS(200)

#define SUBMENU_DELAY SDL_MS_TO_NS(120)
#define SWITCH_DELAY SDL_MS_TO_NS(300) // 向子菜单移动时，经过其他行不会立即切换
#define HOLD_TIME SDL_MS_TO_NS(400)    // 按住右键超过这个时间，松开时选择所在的一项

#ifdef SDL_PLATFORM_APPLE
#define COMMAND_MOD SDL_KMOD_GUI
#else
#define COMMAND_MOD SDL_KMOD_CTRL
#endif

enum { MAX_DEPTH = 8, SHORTCUT_SIZE = 48 };

typedef struct MenuRow {
	View base;
	MenuItem *item;
	Label title, shortcut;
	Shape mark, arrow;
	View line;
	char shortcut_text[SHORTCUT_SIZE];
} MenuRow;

typedef struct MenuPanel {
	View base;
	View clip;         // 除去箭头以外的部分
	ScrollView scroll; // 位于 clip 中，占满整个面板，里面是每一行
	Shape arrows[2];   // 上面或下面还有内容时显示
	Menu *menu;
	MenuRow **rows;
	int count, selected; // selected 没有时为 -1
	SDL_FRect frame;
	float title_x, content_height;
	float followed; // 指针下面的行是按这个滚动位置选中的
} MenuPanel;

// 盖住整个窗口，接收全部鼠标和键盘事件。
typedef struct MenuWindow {
	View base;
	View *root;
	Menu *menu;
	MenuPanel *panels[MAX_DEPTH];
	Menu *menus[MAX_DEPTH]; // 每一级的菜单
	int depth;
	SDL_FPoint opened_at, pointer; // 与 base 的 x、y 使用同一坐标
	Uint64 opened_time, scroll_time;
	bool pressed; // 在菜单中按下，还没有松开
	bool follows_touch; // 按下控件时弹出，还没有松开
	struct { int panel, row; Uint64 time; } pending; // 等待选中的行，panel 为 -1 时没有
	int waiting;  // 等待展开子菜单的一级，-1 时没有
	Uint64 waiting_time;
} MenuWindow;

static MenuPanel *get_panel(View *scroll) {
	return (MenuPanel *)((char *)scroll - offsetof(MenuPanel, scroll));
}

static MenuWindow *current;
static MenuWindow *closing; // 已经关闭，等待移除
static MenuItem *chosen;    // 菜单移除后执行

static bool is_selectable(const MenuItem *item) {
	return !item->is_separator && item->enabled;
}

// MARK: ---Shortcut---
static const char *get_key_name(SDL_Keycode key, char letter[8]) {
#ifdef SDL_PLATFORM_APPLE
	switch (key) { // 与 NSKeyboardShortcut 的 localizedDisplayName 一致
		case SDLK_RETURN: return "↩";
		case SDLK_KP_ENTER: return "⌤";
		case SDLK_HOME: return "↖";
		case SDLK_END: return "↘";
		case SDLK_PAGEUP: return "⇞";
		case SDLK_PAGEDOWN: return "⇟";
		case SDLK_BACKSPACE: return "⌫";
		case SDLK_DELETE: return "⌦";
		case SDLK_ESCAPE: return "⎋";
		case SDLK_TAB: return "⇥";
		case SDLK_UP: return "↑";
		case SDLK_DOWN: return "↓";
		case SDLK_LEFT: return "←";
		case SDLK_RIGHT: return "→";
		default: break;
	}
#endif
	if (key >= 'a' && key <= 'z') {
		letter[0] = (char)(key - 'a' + 'A');
		letter[1] = '\0';
		return letter;
	}
	return SDL_GetKeyName(key);
}

static bool is_uppercase(SDL_Keycode key) {
	return key >= 'A' && key <= 'Z';
}

// 大写字母相当于加上了 Shift。
static SDL_Keymod get_modifiers(const MenuItem *item) {
	return item->key_equivalent_modifiers | (is_uppercase(item->key_equivalent) ? SDL_KMOD_SHIFT : 0);
}

void menu_write_shortcut(const MenuItem *item, char *out, size_t size) {
	*out = '\0';
	if (!item->key_equivalent) return;
#ifdef SDL_PLATFORM_APPLE
	static const struct { SDL_Keymod mod; const char *name; } mods[] = {{SDL_KMOD_CTRL, "⌃"}, {SDL_KMOD_ALT, "⌥"}, {SDL_KMOD_SHIFT, "⇧"}, {SDL_KMOD_GUI, "⌘"}};
	const char *separator = "\u2009"; // 很窄的空格
#else
	static const struct { SDL_Keymod mod; const char *name; } mods[] = {{SDL_KMOD_CTRL, "Ctrl"}, {SDL_KMOD_ALT, "Alt"}, {SDL_KMOD_SHIFT, "Shift"}, {SDL_KMOD_GUI, "Super"}};
	const char *separator = "+";
#endif
	char letter[8];
	for (size_t i = 0; i < SDL_arraysize(mods); i++) {
		if (!(get_modifiers(item) & mods[i].mod)) continue;
		SDL_strlcat(out, mods[i].name, size);
		SDL_strlcat(out, separator, size);
	}
	SDL_strlcat(out, get_key_name(item->key_equivalent, letter), size);
}

// 小键盘上的数字和符号与主键盘相同，回车除外。
static SDL_Keycode get_keypad_character(SDL_Keycode key) {
	switch (key) {
		case SDLK_KP_0: return SDLK_0;
		case SDLK_KP_PERIOD: return SDLK_PERIOD;
		case SDLK_KP_PLUS: return SDLK_PLUS;
		case SDLK_KP_MINUS: return SDLK_MINUS;
		case SDLK_KP_MULTIPLY: return SDLK_ASTERISK;
		case SDLK_KP_DIVIDE: return SDLK_SLASH;
		case SDLK_KP_EQUALS: return SDLK_EQUALS;
		default: return key >= SDLK_KP_1 && key <= SDLK_KP_9 ? SDLK_1 + (key - SDLK_KP_1) : key;
	}
}

static bool has_same_modifiers(SDL_Keymod a, SDL_Keymod b) {
	const SDL_Keymod groups[] = {SDL_KMOD_CTRL, SDL_KMOD_ALT, SDL_KMOD_SHIFT, SDL_KMOD_GUI};
	for (size_t i = 0; i < SDL_arraysize(groups); i++) {
		if (!(a & groups[i]) != !(b & groups[i])) return false;
	}
	return true;
}

// 规则由 NSMenu 的 performKeyEquivalent: 得到。
static bool matches_shortcut(const MenuItem *item, const KeyPress *press) {
	if (!item->key_equivalent || item->is_separator) return false;
	SDL_Keycode key = get_keypad_character(press->key), wanted = item->key_equivalent;
	if (is_uppercase(wanted)) wanted += 'a' - 'A';
	SDL_Keymod modifiers = get_modifiers(item);
	if (key == wanted) return has_same_modifiers(press->modifiers, modifiers);
	// 需要按住 Shift 才能输入的字符，如 + 和 ?，Shift 已经包括在字符里。
	if (!(press->modifiers & SDL_KMOD_SHIFT) || press->shifted_key != wanted) return false;
	return has_same_modifiers(press->modifiers, modifiers | SDL_KMOD_SHIFT);
}

// 命令从哪个视图开始找。
static View *get_command_start(const Menu *menu) {
	if (menu->is_context || !menu->view) return menu->view;
	View *root = menu->view;
	while (root->parent) root = root->parent;
	View *responder = view_get_first_responder(root);
	return responder ? responder : root;
}

// 调用 needs_update 或 did_close，里面可以替换上下文，did_close 中还可以销毁菜单。
void menu_notify(Menu *menu, void (SDLCALL *method)(Menu *menu)) {
	if (!method) return;
	CallbackContext *context = callback_context_retain(menu->context);
	method(menu);
	callback_context_release(context);
}

void menu_update(Menu *menu, View *view, bool is_context) {
	menu->view = view;
	menu->is_context = is_context;
	menu_notify(menu, menu->needs_update);
	for (MenuItem *item = menu->first_item; item; item = item->next) {
		if (item->action || !item->command) continue;
		CommandState state;
		view_find_command_target(get_command_start(menu), item->command, item, &state);
		item->enabled = state == COMMAND_ENABLED;
	}
}

// 之后不能再使用 item 和它的菜单，可能已经销毁。
static void perform(MenuItem *item) {
	if (item->action) {
		CallbackContext *context = callback_context_retain(item->context);
		item->action(item);
		callback_context_release(context);
		return;
	}
	CommandState state;
	View *target = item->command ? view_find_command_target(get_command_start(item->menu), item->command, item, &state) : NULL;
	if (!target || state != COMMAND_ENABLED || !target->responder->perform_command) return;
	view_set_needs_display(target);
	target->responder->perform_command(target, item->command);
}

// 查找之前先更新全部菜单，包括关闭和隐藏的子菜单。
static void update_items(Menu *menu, View *view) {
	menu_update(menu, view, false);
	for (MenuItem *item = menu->first_item; item; item = item->next) {
		if (item->submenu) update_items(item->submenu, view);
	}
}

// 按顺序找到第一个可以执行的。上一级隐藏时，子菜单里的仍然有效，关闭时没有。
static MenuItem *find_shortcut(const Menu *menu, const KeyPress *press) {
	for (MenuItem *item = menu->first_item; item; item = item->next) {
		if (!is_selectable(item)) continue;
		MenuItem *found = item->submenu ? find_shortcut(item->submenu, press) : NULL;
		if (found) return found;
		if (item->submenu || (item->hidden && !item->allows_key_equivalent_when_hidden)) continue;
		if (matches_shortcut(item, press)) return item;
	}
	return NULL;
}

bool menu_perform_key_equivalent(Menu *menu, View *view, const KeyPress *press) {
	if (!menu) return false;
	update_items(menu, view);
	MenuItem *item = find_shortcut(menu, press);
	if (!item) return false;
	menu_perform_action(item, view);
	return true;
}

void menu_perform_action(MenuItem *item, View *view) {
	if (!is_selectable(item)) return;
	item->menu->view = view;
	view_set_needs_display(view);
	perform(item);
}

// MARK: ---Row---
static void set_row_colors(MenuRow *row, bool selected, bool expanded) {
	const SDL_Color white = {255, 255, 255, 255};
	bool active = selected && !expanded; // 子菜单中有选中的一项时，这一行只有淡淡的背景
	SDL_Color text = active ? white : row->item->enabled ? COLOR_LABEL : COLOR_TERTIARY_LABEL;
	row->base.background = background_color(active ? COLOR_ACCENT : selected ? COLOR_QUATERNARY_LABEL : (SDL_Color){0});
	row->title.text_color = row->mark.stroke_color = row->arrow.stroke_color = text;
	row->shortcut.text_color = active ? white : COLOR_TERTIARY_LABEL;
}

static void init_icon(Shape *shape, Path **path, const char *data, float size) {
	if (!*path) *path = path_create_svg(data); // 一直保留，所有菜单共用
	shape_init(shape, *path);
	shape->view_box = (SDL_FRect){0, 0, 12, 12};
	shape->fill_color.a = 0;
	shape->stroke = (StrokeStyle){.width = 1.8f, .cap = LINE_CAP_ROUND, .join = LINE_JOIN_ROUND, .trim_end = 1};
	shape->base.sizing_rule_horizontal = shape->base.sizing_rule_vertical = SIZING_RULE_FIXED;
	shape->base.width = shape->base.height = size;
}

static bool SDLCALL layout_row(View *view, LayoutStep step) {
	MenuRow *row = TO_VIEW(view, MenuRow);
	const MenuPanel *panel = get_panel(view->parent);
	if (step != LAYOUT_POSITION) return true;
	float middle = view->y + view->height / 2, right = panel->base.x + panel->base.width - TRAILING;
	if (row->item->is_separator) {
		row->line.x = panel->base.x + panel->title_x;
		row->line.width = panel->base.width - panel->title_x - TITLE_X;
		row->line.y = view->y + 5;
		return true;
	}
	row->title.base.x = panel->base.x + panel->title_x;
	row->title.base.y = middle - row->title.base.height / 2;
	row->shortcut.base.x = right - row->shortcut.base.width;
	row->shortcut.base.y = middle - row->shortcut.base.height / 2;
	row->mark.base.x = panel->base.x + MARK_X;
	row->mark.base.y = middle - row->mark.base.height / 2;
	row->arrow.base.x = right - row->arrow.base.width + 3;
	row->arrow.base.y = middle - row->arrow.base.height / 2;
	return true;
}

static void add_label(MenuRow *row, Label *label, const char *text) {
	label_init(label, text);
	label_set_font(label, FONT_SIZE, FONT_WEIGHT_REGULAR);
	label->max_lines = 1;
	view_add_subview(&row->base, &label->base);
}

static void SDLCALL get_row_accessibility(const View *view, AccessibilityElement *element) {
	const MenuItem *item = TO_VIEW(view, MenuRow)->item;
	const char *title = item ? menu_item_get_title(item) : NULL;
	if (!title || !*title) return; // 分隔线
	element->role = ACCESSIBILITY_ROLE_MENU_ITEM;
	element->label = title;
	element->value = item->state == MENU_ITEM_ON;
	element->enabled = item->enabled;
}

static const ViewClass row_class = {.layout_subviews = layout_row, .get_accessibility = get_row_accessibility};

static MenuRow *create_row(MenuItem *item) {
	static Path *check, *dash, *chevron;
	MenuRow *row = calloc(1, sizeof *row);
	if (!row) return NULL;
	view_init(&row->base);
	view_manage_allocation(&row->base);
	row->base.view_class = &row_class;
	row->base.corner_radius = (CornerRadii){ROW_RADIUS, ROW_RADIUS, ROW_RADIUS, ROW_RADIUS};
	row->item = item;
	if (item->is_separator) {
		view_init(&row->line);
		row->line.sizing_rule_horizontal = row->line.sizing_rule_vertical = SIZING_RULE_FIXED;
		row->line.height = 1;
		row->line.background = background_color(COLOR_SEPARATOR);
		view_add_subview(&row->base, &row->line);
		return row;
	}
	menu_write_shortcut(item, row->shortcut_text, sizeof row->shortcut_text);
	add_label(row, &row->title, menu_item_get_title(item));
	add_label(row, &row->shortcut, row->shortcut_text);
	init_icon(&row->mark, item->state == MENU_ITEM_MIXED ? &dash : &check, item->state == MENU_ITEM_MIXED ? "M2 6H10" : "M2 6.8L4.8 10L10 2", 11);
	init_icon(&row->arrow, &chevron, "M4 1.8L8.2 6L4 10.2", 11);
	row->mark.base.hidden = item->state == MENU_ITEM_OFF;
	row->arrow.base.hidden = !item->submenu;
	view_add_subview(&row->base, &row->mark.base);
	view_add_subview(&row->base, &row->arrow.base);
	set_row_colors(row, false, false);
	return row;
}

// MARK: ---Panel---
static void SDLCALL deinit_panel(View *view) {
	MenuPanel *panel = TO_VIEW(view, MenuPanel);
	free(panel->rows); // 每一行随子视图释放
}

static float get_row_height(const MenuItem *item) {
	return item->is_separator ? SEPARATOR_HEIGHT : ROW_HEIGHT;
}

// 第 index 行的上边，相对于全部内容。
static float get_row_top(const MenuPanel *panel, int index) {
	float top = PADDING;
	for (int i = 0; i < index; i++) top += get_row_height(panel->rows[i]->item);
	return top;
}

static float get_offset(const MenuPanel *panel) {
	return scroll_view_get_offset(&panel->scroll).y;
}

static float get_max_offset(const MenuPanel *panel) {
	return maxf(0, panel->content_height - panel->frame.h);
}

// 还能向上、向下滚动时，显示箭头并让出位置。滚动的位置改变后调用，不影响每一行的布局。
static void update_arrows(MenuPanel *panel) {
	const View *base = &panel->base;
	float offset = get_offset(panel);
	panel->arrows[0].base.hidden = offset <= 0;
	panel->arrows[1].base.hidden = offset >= get_max_offset(panel);
	float top = panel->arrows[0].base.hidden ? 0 : ARROW_HEIGHT, bottom = panel->arrows[1].base.hidden ? 0 : ARROW_HEIGHT;
	panel->clip.y = base->y + top;
	panel->clip.height = base->height - top - bottom;
}

static bool SDLCALL layout_panel(View *view, LayoutStep step) {
	MenuPanel *panel = TO_VIEW(view, MenuPanel);
	if (step == LAYOUT_WIDTH) panel->clip.width = view->width;
	if (step == LAYOUT_HEIGHT) panel->clip.height = view->height;
	if (step != LAYOUT_POSITION) return true;
	panel->clip.x = view->x;
	update_arrows(panel);
	for (int i = 0; i < 2; i++) {
		View *arrow = &panel->arrows[i].base;
		arrow->x = view->x + (view->width - arrow->width) / 2;
		arrow->y = (i ? view->y + view->height - ARROW_HEIGHT : view->y) + (ARROW_HEIGHT - arrow->height) / 2;
	}
	return true;
}

static bool SDLCALL layout_clip(View *view, LayoutStep step) {
	const View *panel = view->parent;
	View *scroll = view->first_child;
	if (step == LAYOUT_WIDTH) scroll->width = panel->width;
	if (step == LAYOUT_HEIGHT) scroll->height = panel->height;
	if (step == LAYOUT_POSITION) scroll->x = panel->x, scroll->y = panel->y;
	return true;
}

static bool SDLCALL layout_rows(View *view, LayoutStep step) {
	MenuPanel *panel = get_panel(view);
	float y = view->y + PADDING;
	if (step == LAYOUT_POSITION) scroll_view_set_content(&panel->scroll, view->width, panel->content_height);
	for (int i = 0; i < panel->count; i++) {
		View *row = &panel->rows[i]->base;
		float height = get_row_height(panel->rows[i]->item);
		if (step == LAYOUT_WIDTH) row->width = view->width - PADDING * 2;
		if (step == LAYOUT_HEIGHT) row->height = height;
		if (step == LAYOUT_POSITION) row->x = view->x + PADDING, row->y = y;
		y += height;
	}
	return true;
}

// 箭头所在的地方也能滚动。
static View *SDLCALL hit_test_panel(View *view, SDL_FPoint point) {
	return view_contains(view, point) ? view_hit_test(&TO_VIEW(view, MenuPanel)->scroll.base, point) : NULL;
}

static const ViewResponder panel_responder = {.hit_test = hit_test_panel};

static const ViewClass clip_class = {.layout_subviews = layout_clip};

static const ViewClass *get_scroll_class(void) {
	static ViewClass view_class;
	if (view_class.superclass) return &view_class;
	view_class = view_class_inherit(&scroll_view_class);
	view_class.layout_subviews = layout_rows;
	return &view_class;
}

static void init_scroll(MenuPanel *panel) {
	static Path *chevrons[2];
	static const char *const data[] = {"M1.6 8.2L6 3.8L10.4 8.2", "M1.6 3.8L6 8.2L10.4 3.8"};
	view_init(&panel->clip);
	panel->clip.clip_to_bounds = true;
	panel->clip.view_class = &clip_class;
	scroll_view_init(&panel->scroll); // 与 NSMenu 相同，没有滚动条，也不回弹
	panel->scroll.bounces = panel->scroll.shows_bars = false;
	panel->scroll.base.view_class = get_scroll_class();
	view_attach_subview(&panel->base, &panel->clip);
	view_attach_subview(&panel->clip, &panel->scroll.base);
	for (int i = 0; i < 2; i++) {
		init_icon(&panel->arrows[i], &chevrons[i], data[i], ARROW_SIZE);
		panel->arrows[i].stroke_color = COLOR_SECONDARY_LABEL;
		panel->arrows[i].stroke.width = 1.4f;
		view_attach_subview(&panel->base, &panel->arrows[i].base);
	}
}

static bool SDLCALL layout_window(View *view, LayoutStep step) {
	MenuWindow *window = TO_VIEW(view, MenuWindow);
	for (int i = 0; i < window->depth; i++) {
		View *panel = &window->panels[i]->base;
		const SDL_FRect *frame = &window->panels[i]->frame;
		if (step == LAYOUT_WIDTH) panel->width = frame->w;
		if (step == LAYOUT_HEIGHT) panel->height = frame->h;
		if (step == LAYOUT_POSITION) panel->x = view->x + frame->x, panel->y = view->y + frame->y;
	}
	return true;
}

static void layout_now(MenuWindow *window) {
	const View *root = window->root;
	SDL_FPoint origin = root->bounds_origin;
	view_layout_in(&window->base, (SDL_FRect){root->x + origin.x, root->y + origin.y, root->width, root->height});
}

static const ViewClass panel_class = {.layout_subviews = layout_panel, .deinit = deinit_panel};

static MenuPanel *create_panel(Menu *menu, View *view, bool is_context) {
	menu_update(menu, view, is_context);
	MenuPanel *panel = calloc(1, sizeof *panel);
	if (!panel) return NULL;
	int count = 0;
	for (MenuItem *item = menu->first_item; item; item = item->next) count++;
	view_init(&panel->base);
	view_manage_allocation(&panel->base);
	panel->base.view_class = &panel_class;
	panel->base.corner_radius = (CornerRadii){CORNER_RADIUS, CORNER_RADIUS, CORNER_RADIUS, CORNER_RADIUS};
	panel->base.background = background_material(material_get_dynamic(MATERIAL_MENU));
	panel->base.border = (Border){.width = 0.5f, .color = color_create_dynamic((SDL_Color){0, 0, 0, 40}, (SDL_Color){255, 255, 255, 45})};
	panel->base.shadow = (Shadow){.color = {0, 0, 0, 255}, .radius = 22, .offset_y = 8, .opacity = 0.28f};
	panel->base.clip_to_bounds = true;
	panel->base.responder = &panel_responder;
	init_scroll(panel);
	panel->menu = menu;
	panel->selected = -1;
	panel->rows = calloc((size_t)SDL_max(count, 1), sizeof *panel->rows);
	bool marked = false;
	float titles = 0, shortcuts = 0;
	for (MenuItem *item = menu->first_item; item && panel->rows; item = item->next) {
		bool empty = item->submenu && item->submenu->role == MENU_ROLE_SERVICES; // 只有系统知道内容
		if (item->is_separator && (!panel->count || panel->rows[panel->count - 1]->item->is_separator)) continue; // 中间的项都隐藏了
		MenuRow *row = item->hidden || empty ? NULL : create_row(item);
		if (!row) continue;
		panel->rows[panel->count++] = row;
		view_attach_subview(&panel->scroll.base, &row->base);
		marked |= item->state != MENU_ITEM_OFF;
		if (item->is_separator) continue;
		view_fit_width(&row->title.base);
		view_fit_width(&row->shortcut.base);
		titles = maxf(titles, row->title.base.width);
		shortcuts = maxf(shortcuts, item->submenu ? 8 : row->shortcut_text[0] ? row->shortcut.base.width : 0);
	}
	panel->title_x = marked ? MARKED_TITLE_X : TITLE_X;
	panel->frame.w = maxf(menu->minimum_width, SDL_ceilf(panel->title_x + titles + (shortcuts > 0 ? COLUMN_GAP + shortcuts + TRAILING : TITLE_X)));
	panel->content_height = get_row_top(panel, panel->count) + PADDING;
	return panel;
}

// 放在 (x, y)。右边放不下时改为右边对齐 other_x，为 0 时向左移进来。上下超出时移进来，比窗口还高时可以滚动。
static void place_panel(const MenuWindow *window, MenuPanel *panel, float x, float y, float other_x) {
	SDL_FRect *frame = &panel->frame;
	float width = window->root->width, height = window->root->height;
	frame->h = minf(panel->content_height, height - SCREEN_MARGIN * 2);
	if (x + frame->w > width - SCREEN_MARGIN && other_x - frame->w >= SCREEN_MARGIN) x = other_x - frame->w;
	frame->x = maxf(SCREEN_MARGIN, minf(x, width - SCREEN_MARGIN - frame->w));
	frame->y = maxf(SCREEN_MARGIN, minf(y, height - SCREEN_MARGIN - frame->h));
}

static void update_colors(MenuWindow *window) {
	for (int i = 0; i < window->depth; i++) {
		MenuPanel *panel = window->panels[i];
		bool expanded = i + 1 < window->depth && window->panels[i + 1]->selected >= 0;
		for (int k = 0; k < panel->count; k++) {
			if (!panel->rows[k]->item->is_separator) set_row_colors(panel->rows[k], k == panel->selected, expanded);
		}
	}
}

// 只保留前 depth 级。
static void collapse(MenuWindow *window, int depth) {
	while (window->depth > depth) {
		MenuPanel *panel = window->panels[--window->depth];
		panel->menu->is_open = false;
		view_detach_subview(&panel->base);
		view_destroy(&panel->base);
	}
	if (window->waiting >= depth) window->waiting = -1;
}

static bool expand(MenuWindow *window, int level) {
	MenuPanel *panel = window->panels[level];
	if (panel->selected < 0 || window->depth == MAX_DEPTH) return false;
	const MenuItem *item = panel->rows[panel->selected]->item;
	if (!item->submenu || !item->enabled || item->submenu->is_open) return false;
	collapse(window, level + 1);
	MenuPanel *child = create_panel(item->submenu, window->menu->view, window->menu->is_context);
	if (!child) return false;
	child->menu->is_open = true;
	float top = panel->frame.y + get_row_top(panel, panel->selected) - get_offset(panel);
	place_panel(window, child, panel->frame.x + panel->frame.w - PADDING, top - PADDING, panel->frame.x + PADDING);
	window->menus[window->depth] = child->menu;
	window->panels[window->depth++] = child;
	view_attach_subview(&window->base, &child->base);
	layout_now(window);
	return true;
}

// 选中 level 级的第 row 行，-1 表示取消。delay 之后展开它的子菜单。
static void select_row(MenuWindow *window, int level, int row, Uint64 time) {
	MenuPanel *panel = window->panels[level];
	window->pending.panel = -1;
	if (panel->selected != row) {
		collapse(window, level + 1);
		panel->selected = row;
		window->waiting = row >= 0 && panel->rows[row]->item->submenu ? level : -1;
		window->waiting_time = time + SUBMENU_DELAY;
	}
	update_colors(window);
}

// MARK: ---Close---
// 分为两步：先停止响应，再移除。
static void stop_tracking(void) {
	if (!current) return;
	for (int i = 0; i < current->depth; i++) current->menus[i]->is_open = false;
	closing = current;
	current = NULL;
}

static void remove_window(void) {
	MenuWindow *window = closing;
	if (!window) return;
	closing = NULL; // did_close 中可以再次弹出
	Menu *menu = window->menu;
	animation_begin(window->root, ANIMATION_EASE_OUT(0.15f));
	view_destroy_animated(&window->base);
	animation_end();
	menu_notify(menu, menu->did_close);
}

void menu_cancel_tracking(void) {
	menu_source_cancel();
	stop_tracking();
	remove_window();
}

// 关闭菜单，并执行选择的一项。
static void finish(void) {
	view_set_needs_display(NULL);
	MenuItem *item = chosen; // did_close 中菜单项可能被移除，这时 chosen 变为 NULL
	View *root = closing ? closing->root : NULL;
	SDL_Window *shown = view_get_window(root);
	remove_window();
	if (!chosen) return;
	chosen = NULL;
	if (shown && view_get_root(shown) != root) root = NULL; // did_close 中窗口的内容已经整个换掉
	if (!menu_source_contains_view(root, item->menu->view)) item->menu->view = root; // 菜单打开时可能已经移除
	perform(item);
}

// 选择一项，返回 true 时需要调用 finish。
static bool choose(MenuWindow *window, int level, int row) {
	MenuItem *item = window->panels[level]->rows[row]->item;
	if (!is_selectable(item) || item->submenu) return false;
	chosen = item;
	stop_tracking();
	return true;
}

// MARK: ---Pointer---
// 最上面的菜单中的位置，level 为 -1 时在菜单以外，row 为 -1 时不在任何一行上。
static void find_row(const MenuWindow *window, SDL_FPoint point, int *level, int *row) {
	*level = *row = -1;
	for (int i = window->depth - 1; i >= 0; i--) {
		const MenuPanel *panel = window->panels[i];
		const View *view = &panel->base;
		if (point.x < view->x || point.x >= view->x + view->width || point.y < view->y || point.y >= view->y + view->height) continue;
		*level = i;
		if (point.y < panel->clip.y || point.y >= panel->clip.y + panel->clip.height) return; // 在箭头上
		float y = point.y + get_offset(panel);
		for (int k = 0; k < panel->count; k++) {
			const View *line = &panel->rows[k]->base;
			if (y >= line->y && y < line->y + line->height) *row = k;
		}
		return;
	}
}

static void move_pointer(MenuWindow *window, SDL_FPoint point, Uint64 time) {
	int level, row;
	find_row(window, point, &level, &row);
	float dx = point.x - window->pointer.x;
	window->pointer = point;
	if (level < 0) { // 离开后取消最里面一级的选中，展开的子菜单保留
		window->pending.panel = -1;
		select_row(window, window->depth - 1, -1, time);
		return;
	}
	if (row >= 0 && !is_selectable(window->panels[level]->rows[row]->item)) row = -1;
	bool switches = level + 1 < window->depth && window->panels[level]->selected != row;
	const MenuPanel *child = switches ? window->panels[level + 1] : NULL;
	bool toward = child && (child->frame.x > window->panels[level]->frame.x ? dx > 0 : dx < 0);
	if (toward) { // 斜着移向子菜单时会经过其他行
		if (window->pending.panel != level || window->pending.row != row) window->pending.time = time + SWITCH_DELAY;
		window->pending.panel = level;
		window->pending.row = row;
		return;
	}
	if (level + 1 < window->depth && window->panels[level]->selected == row) { // 回到展开的一行
		window->pending.panel = -1;
		window->panels[level + 1]->selected = -1;
		collapse(window, level + 2);
		update_colors(window);
		return;
	}
	select_row(window, level, row, time);
}

static void SDLCALL hover(View *view, SDL_FPoint location, bool inside) {
	MenuWindow *window = TO_VIEW(view, MenuWindow);
	bool moved = location.x != window->pointer.x || location.y != window->pointer.y;
	if (window != current || !inside || !moved) return; // 只是菜单出现在指针下面时，不改变选择
	move_pointer(window, location, SDL_GetTicksNS());
	view_set_needs_display(view);
}

static void SDLCALL touch_moved(View *view, Touch *touch) {
	hover(view, touch_get_location(touch, view), true);
}

static bool SDLCALL touch_began(View *view, Touch *touch) {
	MenuWindow *window = TO_VIEW(view, MenuWindow);
	if (window != current) return false;
	int level, row;
	SDL_FPoint location = touch_get_location(touch, view);
	find_row(window, location, &level, &row);
	window->pressed = level >= 0;
	if (level < 0) {
		stop_tracking();
		finish();
		return touch->button != SDL_BUTTON_RIGHT; // 在外面点右键时，关闭后在那里弹出新的菜单
	}
	move_pointer(window, location, touch->timestamp);
	if (row >= 0) expand(window, level);
	update_colors(window);
	view_set_needs_display(view);
	return true;
}

static void SDLCALL touch_ended(View *view, Touch *touch) {
	MenuWindow *window = TO_VIEW(view, MenuWindow);
	if (window != current) return;
	int level, row;
	SDL_FPoint location = touch_get_location(touch, view);
	find_row(window, location, &level, &row);
	// 弹出时按住右键不放，移到一项上松开就选择它。只是点一下时菜单保留。
	bool dragged = SDL_fabsf(location.x - window->opened_at.x) + SDL_fabsf(location.y - window->opened_at.y) > 5 || touch->timestamp > window->opened_time + HOLD_TIME;
	bool accepts = window->pressed || ((touch->button == SDL_BUTTON_RIGHT || window->follows_touch) && dragged);
	window->pressed = window->follows_touch = false;
	if (accepts && row >= 0 && choose(window, level, row)) finish();
}

// 手指开始滚动菜单。
static void SDLCALL touch_cancelled(View *view, Touch *touch) {
	MenuWindow *window = TO_VIEW(view, MenuWindow);
	if (window != current) return;
	window->pressed = false;
	select_row(window, window->depth - 1, -1, touch->timestamp);
	view_set_needs_display(view);
}

// MARK: ---Key---
// 滚动最短的距离，让这一行不被箭头挡住。
static void reveal_row(MenuPanel *panel, int row) {
	float top = get_row_top(panel, row), bottom = top + get_row_height(panel->rows[row]->item);
	float offset = maxf(get_offset(panel), bottom + ARROW_HEIGHT - panel->frame.h);
	scroll_view_scroll_to(&panel->scroll, 0, minf(offset, top - ARROW_HEIGHT));
	panel->followed = get_offset(panel); // 指针移动之前，不选中它下面的行
	update_arrows(panel);
}

// 从 row 开始（不包括它）沿 direction 找到下一个可以选择的，到头后回到另一端。
static int find_selectable(const MenuPanel *panel, int row, int direction) {
	for (int i = 0; i < panel->count; i++) {
		row = row < 0 && direction < 0 ? panel->count - 1 : (row + direction + panel->count) % panel->count;
		if (is_selectable(panel->rows[row]->item)) return row;
	}
	return -1;
}

static void select_with_key(MenuWindow *window, int row) {
	if (row < 0) return;
	select_row(window, window->depth - 1, row, 0);
	window->waiting = -1; // 用键盘时按右方向键才展开
	reveal_row(window->panels[window->depth - 1], row);
}

static bool SDLCALL press_began(View *view, const KeyPress *press) {
	MenuWindow *window = TO_VIEW(view, MenuWindow);
	if (window != current) return false;
	view_set_needs_display(view);
	int level = window->depth - 1;
	MenuPanel *panel = window->panels[level];
	SDL_Keycode key = press->key == SDLK_KP_ENTER ? SDLK_RETURN : press->key;
	for (int i = 0; i <= level && !press->repeats; i++) {
		for (int k = 0; k < window->panels[i]->count; k++) {
			if (!matches_shortcut(window->panels[i]->rows[k]->item, press) || !choose(window, i, k)) continue;
			finish();
			return true;
		}
	}
	if (key == SDLK_ESCAPE) {
		stop_tracking();
		finish();
	} else if (key == SDLK_UP || key == SDLK_DOWN) {
		select_with_key(window, find_selectable(panel, panel->selected, key == SDLK_UP ? -1 : 1));
	} else if (key == SDLK_HOME || key == SDLK_END) {
		select_with_key(window, find_selectable(panel, -1, key == SDLK_HOME ? 1 : -1));
	} else if (key == SDLK_LEFT) {
		if (level > 0) collapse(window, level);
		update_colors(window);
	} else if (key == SDLK_RIGHT || key == SDLK_RETURN || key == SDLK_SPACE) {
		if (panel->selected < 0) return true;
		if (expand(window, level)) {
			select_with_key(window, find_selectable(window->panels[level + 1], -1, 1));
		} else if (key != SDLK_RIGHT && choose(window, level, panel->selected)) {
			finish();
		}
	} else if (key > SDLK_SPACE && key < SDLK_DELETE && !(press->modifiers & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI))) {
		// 选择以这个字母开头的下一项。
		for (int i = 0, row = panel->selected; i < panel->count; i++) {
			row = find_selectable(panel, row, 1);
			if (row < 0) break;
			const char *title = label_get_text(&panel->rows[row]->title);
			if (!title || SDL_tolower((unsigned char)title[0]) != (int)key) continue;
			select_with_key(window, row);
			break;
		}
	}
	return true; // 菜单打开时，其他视图不会收到按键
}

static const ViewResponder window_responder = {
	.touch_began = touch_began, .touch_moved = touch_moved, .touch_ended = touch_ended, .touch_cancelled = touch_cancelled, .hover = hover, .press_began = press_began
};

// MARK: ---Update---
// 指针停在箭头上时滚动。
static bool scroll_at_arrow(MenuWindow *window, MenuPanel *panel, Uint64 now, Uint64 *next) {
	const View *clip = &panel->clip;
	float direction = window->pointer.y < clip->y ? -1 : window->pointer.y >= clip->y + clip->height ? 1 : 0;
	if (direction == 0) {
		window->scroll_time = 0;
		return false;
	}
	if (!window->scroll_time) window->scroll_time = now + SCROLL_DELAY;
	view_request_update(next, SDL_max(now, window->scroll_time));
	if (now <= window->scroll_time) return false;
	float moved = direction * SCROLL_SPEED * (float)(now - window->scroll_time) / (float)SDL_NS_PER_SECOND;
	window->scroll_time = now;
	scroll_view_scroll_to(&panel->scroll, 0, get_offset(panel) + moved);
	update_arrows(panel);
	return true;
}

static bool SDLCALL update(View *view, Uint64 now, Uint64 *next) {
	MenuWindow *window = TO_VIEW(view, MenuWindow);
	if (window != current) return false; // 正在淡出
	bool changed = false;
	if (window->pending.panel >= 0) {
		if (now >= window->pending.time) {
			select_row(window, window->pending.panel, window->pending.row, now);
			changed = true;
		} else {
			view_request_update(next, window->pending.time);
		}
	}
	if (window->waiting >= 0) {
		if (now >= window->waiting_time) {
			int level = window->waiting;
			window->waiting = -1;
			changed |= expand(window, level);
			update_colors(window);
		} else {
			view_request_update(next, window->waiting_time);
		}
	}
	int level, row;
	find_row(window, window->pointer, &level, &row);
	if (level < 0) {
		window->scroll_time = 0;
		return changed;
	}
	// 用滚轮或触控板滚动后，选中移到指针下面的行。
	MenuPanel *panel = window->panels[level];
	if (panel->followed != get_offset(panel)) {
		panel->followed = get_offset(panel);
		move_pointer(window, window->pointer, now);
		changed = true;
	}
	return scroll_at_arrow(window, panel, now, next) || changed;
}

static void SDLCALL prepare_draw(View *view) {
	MenuWindow *window = TO_VIEW(view, MenuWindow);
	for (int i = 0; window == current && i < window->depth; i++) update_arrows(window->panels[i]);
}

// 菜单打开时销毁整个窗口的视图，子视图已经先释放。
static void SDLCALL deinit_window(View *view) {
	MenuWindow *window = TO_VIEW(view, MenuWindow);
	if (window == closing) closing = NULL;
	if (window != current) return;
	for (int i = 0; i < window->depth; i++) window->menus[i]->is_open = false;
	current = NULL;
}

static const ViewClass window_class = {
	.layout_subviews = layout_window, .prepare_draw = prepare_draw, .update = update, .deinit = deinit_window
};

// MARK: ---Public---
// 选中 item，并让它对准 point。超出窗口时移进来，放不下时滚动到能看见它为止。
static void position_item(MenuWindow *window, MenuPanel *panel, const MenuItem *item, SDL_FPoint point) {
	int row = 0;
	while (row < panel->count && panel->rows[row]->item != item) row++;
	if (row == panel->count) return;
	float top = get_row_top(panel, row);
	place_panel(window, panel, point.x - ITEM_X, point.y - top, 0);
	if (is_selectable(item)) panel->selected = row;
}

// point 为最外层视图中的位置。menu 为 NULL 时关闭正在显示的菜单。
static void present(Menu *menu, const MenuItem *item, View *view, SDL_FPoint point, bool is_context) {
	menu_cancel_tracking();
	if (!menu) return;
	menu->view = view;
	if (menu_source_pop_up(menu, item, view, point, is_context)) return;
	View *root = view;
	while (root->parent) root = root->parent;
	MenuPanel *panel = create_panel(menu, view, is_context);
	MenuWindow *window = panel && panel->count ? calloc(1, sizeof *window) : NULL;
	if (!window) { // 没有内容时不弹出
		if (panel) view_destroy(&panel->base);
		return;
	}
	*window = (MenuWindow){
		.root = root, .menu = menu, .panels = {panel}, .menus = {menu}, .depth = 1,
		.opened_time = SDL_GetTicksNS(), .pending.panel = -1, .waiting = -1
	};
	View *base = &window->base;
	view_init(base);
	view_manage_allocation(base);
	base->floating = true;
	base->appearance = view_is_dark(view) ? APPEARANCE_DARK : APPEARANCE_LIGHT;
	base->view_class = &window_class;
	base->responder = &window_responder;
	menu->is_open = true;
	place_panel(window, panel, point.x, point.y, is_context ? point.x : 0); // 从按钮弹出时仍然靠着按钮
	if (item) position_item(window, panel, item, point);
	view_attach_subview(base, &panel->base);
	view_attach_subview(root, base);
	layout_now(window);
	if (panel->selected >= 0) reveal_row(panel, panel->selected);
	update_colors(window);
	window->opened_at = window->pointer = view_convert_from_root(base, point);
	current = window;
}

void menu_pop_up(Menu *menu, View *view, SDL_FPoint point) {
	if (menu && view) present(menu, NULL, view, view_convert_to_root(view, point), false);
}

void menu_pop_up_positioning_item(Menu *menu, MenuItem *item, View *view, SDL_FPoint point) {
	if (menu && view) present(menu, item, view, view_convert_to_root(view, point), false);
}

bool menu_can_position_item(void) {
	return !menu_source_uses_system() || system_menu_can_position_item();
}

void menu_begin_touch(Touch *touch) {
	if (!current) return;
	current->follows_touch = true;
	current->opened_at = current->pointer = touch_get_location(touch, &current->base);
}

void menu_move_touch(Touch *touch) {
	if (current && current->follows_touch) touch_moved(&current->base, touch);
}

void menu_end_touch(Touch *touch) {
	if (current && current->follows_touch) touch_ended(&current->base, touch);
}

static void SDLCALL present_context_menu(Menu *menu, View *view, SDL_FPoint point) {
	present(menu, NULL, view, point, true);
}

Menu *menu_create(void) {
	view_set_menu_presenter(present_context_menu);
	return calloc(1, sizeof(Menu));
}

void menu_remove_all_items(Menu *menu) {
	while (menu->first_item) {
		MenuItem *item = menu->first_item;
		menu->first_item = item->next;
		if (chosen == item) chosen = NULL;
		menu_destroy(item->submenu);
		SDL_free(item->title_storage);
		CallbackContext *context = item->context;
		free(item);
		callback_context_release(context);
	}
	menu->last_item = NULL;
}

Menu *menu_retain(Menu *menu) {
	if (menu) menu->references++;
	return menu;
}

void menu_destroy(Menu *menu) {
	if (!menu) return;
	if (menu->references) {
		menu->references--;
		return;
	}
	if (menu->is_open || (closing && closing->menu == menu)) menu_cancel_tracking();
	if (menu == menu_get_main_menu()) menu_set_main_menu(NULL);
	menu_source_forget(menu);
	menu_remove_all_items(menu);
	CallbackContext *context = menu->context;
	free(menu);
	callback_context_release(context);
}

static void SDLCALL release_menu(void *menu) {
	menu_destroy(menu);
}

void view_set_menu(View *view, Menu *menu) {
	view->menu = view_set_associated_object(view, &view->menu, menu_retain(menu), release_menu) ? menu : NULL;
}

void menu_set_context(Menu *menu, void *context, void (SDLCALL *destroy_context)(void *context)) {
	callback_context_replace(&menu->context, context, destroy_context);
}

void *menu_get_context(const Menu *menu) {
	return menu ? callback_context_get_value(menu->context) : NULL;
}

void menu_item_set_context(MenuItem *item, void *context, void (SDLCALL *destroy_context)(void *context)) {
	callback_context_replace(&item->context, context, destroy_context);
}

void *menu_item_get_context(const MenuItem *item) {
	return item ? callback_context_get_value(item->context) : NULL;
}

bool menu_item_set_title(MenuItem *item, const char *title) {
	return item && control_copy_text(&item->title_storage, title);
}

MenuItem *menu_add_item(Menu *menu, const char *title, void (SDLCALL *action)(MenuItem *item), SDL_Keycode key_equivalent) {
	MenuItem *item = calloc(1, sizeof *item);
	if (!item) return NULL;
	*item = (MenuItem){
		.action = action, .key_equivalent = key_equivalent, .key_equivalent_modifiers = COMMAND_MOD, .enabled = true, .menu = menu
	};
	if (!menu_item_set_title(item, title)) {
		free(item);
		return NULL;
	}
	if (menu->last_item) menu->last_item->next = item;
	else menu->first_item = item;
	menu->last_item = item;
	return item;
}

MenuItem *menu_add_command(Menu *menu, const char *title, Command command, SDL_Keycode key_equivalent) {
	MenuItem *item = menu_add_item(menu, title, NULL, key_equivalent);
	if (item) item->command = command;
	return item;
}

MenuItem *menu_add_separator(Menu *menu) {
	MenuItem *item = menu_add_item(menu, NULL, NULL, 0);
	if (item) item->is_separator = true;
	return item;
}
