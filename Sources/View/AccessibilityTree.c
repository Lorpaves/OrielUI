#include "Platform/SystemAccessibility.h"
#include "Application.h"
#include "ViewInternal.h"

// 由视图树得到读屏软件看到的树：跳过只用来排列的视图，按钮等控件不再列出里面的文字。

enum { LAYOUT_INTERVAL = 250 }; // 毫秒，增删和移动元素之后最多多久通知一次

static const int label_key; // 用地址作为键

// MARK: ---名称---
bool view_set_accessibility_label(View *view, const char *label) {
	char *copied = label ? SDL_strdup(label) : NULL;
	if (label && !copied) return false;
	if (view_set_associated_object(view, &label_key, copied, SDL_free)) return true;
	return false;
}

const char *view_get_accessibility_label(const View *view) {
	return view_get_associated_object(view, &label_key);
}

// MARK: ---元素---
// 里面的控件也要列出来的角色，其他的作为一个整体。
static bool is_container(AccessibilityRole role) {
	switch (role) {
		case ACCESSIBILITY_ROLE_NONE:
		case ACCESSIBILITY_ROLE_GROUP:
		case ACCESSIBILITY_ROLE_RADIO_GROUP:
		case ACCESSIBILITY_ROLE_TAB_GROUP:
		case ACCESSIBILITY_ROLE_SPLIT_GROUP:
		case ACCESSIBILITY_ROLE_CALENDAR:
		case ACCESSIBILITY_ROLE_TABLE:
		case ACCESSIBILITY_ROLE_OUTLINE:
		case ACCESSIBILITY_ROLE_ROW:
		case ACCESSIBILITY_ROLE_TOOLBAR: return true;
		default: return false;
	}
}

// 返回是否为一个元素。
static bool describe(const View *view, AccessibilityElement *element) {
	const ViewClass *view_class = view_get_class(view), *parent_class = view->parent ? view_get_class(view->parent) : NULL;
	const char *label = view_get_accessibility_label(view);
	*element = (AccessibilityElement){.enabled = true};
	if (view_class->get_accessibility) view_class->get_accessibility(view, element);
	if (element->role == ACCESSIBILITY_ROLE_NONE && parent_class && parent_class->get_accessibility_row) {
		*element = (AccessibilityElement){.enabled = true};
		if (!parent_class->get_accessibility_row(view->parent, view, element)) *element = (AccessibilityElement){.enabled = true};
	}
	if (element->role == ACCESSIBILITY_ROLE_TABLE && parent_class && parent_class->get_accessibility) { // 多列表格和树形列表中的列表
		AccessibilityElement outer = {0};
		parent_class->get_accessibility(view->parent, &outer);
		if (outer.role == ACCESSIBILITY_ROLE_TABLE || outer.role == ACCESSIBILITY_ROLE_OUTLINE) element->role = ACCESSIBILITY_ROLE_NONE;
	}
	if (label) {
		element->label = label;
		if (element->role == ACCESSIBILITY_ROLE_NONE) element->role = ACCESSIBILITY_ROLE_GROUP;
	}
	const bool names = element->role == ACCESSIBILITY_ROLE_IMAGE || element->role == ACCESSIBILITY_ROLE_STATIC_TEXT;
	if (names && !(element->label && *element->label)) element->role = ACCESSIBILITY_ROLE_NONE;
	return element->role != ACCESSIBILITY_ROLE_NONE;
}

static bool is_shown(const View *view) {
	return !view_is_hidden(view) && !view->omitted && view->opacity > 0;
}

typedef struct NodeList {
	const void **nodes;
	int count, capacity;
} NodeList;

static void collect(const View *parent, NodeList *list) {
	for (const View *view = parent->first_child; view; view = view->next_sibling) {
		AccessibilityElement element;
		if (!is_shown(view)) continue;
		if (!describe(view, &element)) {
			collect(view, list);
			continue;
		}
		if (list->count < list->capacity) list->nodes[list->count] = view;
		list->count++;
	}
}

static int get_children(SDL_Window *window, const void *node, const void **children, int capacity) {
	const View *view = node ? node : view_get_root(window);
	AccessibilityElement element;
	NodeList list = {children, 0, capacity};
	if (!view || (node && describe(view, &element) && !is_container(element.role))) return 0;
	collect(view, &list);
	return list.count;
}

// view 所在的元素，包括自己。里面不再列出的控件返回控件本身。
static const View *find_element(const View *view) {
	const View *found = NULL;
	for (; view && view->parent; view = view->parent) {
		AccessibilityElement element;
		if (describe(view, &element) && (!found || !is_container(element.role))) found = view;
	}
	return found;
}

static const void *get_parent(const void *node) {
	return find_element(((const View *)node)->parent);
}

static SDL_Window *get_window(const void *node) {
	return view_get_window(node);
}

// MARK: ---位置---
static SDL_FRect convert_rect(const View *view, SDL_FRect rect) {
	const SDL_FPoint corners[] = {{rect.x, rect.y}, {rect.x + rect.w, rect.y}, {rect.x, rect.y + rect.h}, {rect.x + rect.w, rect.y + rect.h}};
	SDL_FPoint low = view_convert_to_root(view, corners[0]), high = low;
	for (int i = 1; i < 4; i++) {
		const SDL_FPoint point = view_convert_to_root(view, corners[i]);
		low = (SDL_FPoint){SDL_min(low.x, point.x), SDL_min(low.y, point.y)};
		high = (SDL_FPoint){SDL_max(high.x, point.x), SDL_max(high.y, point.y)};
	}
	return (SDL_FRect){low.x, low.y, high.x - low.x, high.y - low.y};
}

static SDL_FRect get_frame(const View *view) {
	return convert_rect(view, (SDL_FRect){view->x, view->y, view->width, view->height});
}

static SDL_FRect get_range_rect(const void *node, size_t start, size_t end) {
	const View *view = node;
	const AccessibilityText *text = view_get_class(view)->accessibility_text;
	return text ? convert_rect(view, text->get_range_rect((View *)view, start, end)) : get_frame(view);
}

static const void *hit_test(SDL_Window *window, SDL_FPoint location) {
	View *root = view_get_root(window);
	return root ? find_element(view_hit_test(root, location)) : NULL;
}

static const void *get_focused(SDL_Window *window) {
	View *root = view_get_root(window);
	return root ? find_element(view_get_first_responder(root)) : NULL;
}

static void describe_node(const void *node, SystemAccessibilityNode *out) {
	const View *view = node;
	AccessibilityElement element;
	describe(view, &element);
	*out = (SystemAccessibilityNode){
		.role = element.role, .label = element.label, .text = element.text, .help = view->tool_tip, .value = element.value, .min_value = element.min_value, .max_value = element.max_value,
		.enabled = element.enabled, .read_only = element.read_only, .selected = element.selected, .focused = view->is_first_responder, .focusable = view->focus_rule != FOCUS_NONE, .frame = get_frame(view)
	};
	if (!(out->label && *out->label) && view->tool_tip) out->label = view->tool_tip; // 只有图标的按钮
	const AccessibilityText *text = element.text ? view_get_class(view)->accessibility_text : NULL;
	if (!text) return;
	out->has_text = true;
	text->get_selection(view, &out->selection_start, &out->selection_end);
}

// MARK: ---操作---
typedef enum RequestType { REQUEST_ACTION, REQUEST_FOCUS, REQUEST_TEXT, REQUEST_SELECTION } RequestType;

typedef struct Request {
	RequestType type;
	View *holder; // 持有一份。嵌在控件里的视图不能单独持有，这时为它外层的视图
	View *view;
	AccessibilityAction action;
	char *text;
	size_t start, end;
} Request;

static void click(View *view) {
	SDL_Window *window = view_get_window(view);
	if (!window) return;
	const SDL_FRect frame = get_frame(view);
	const float unit = view_get_window_unit(window);
	SDL_Event event = {.button = {.type = SDL_EVENT_MOUSE_BUTTON_DOWN, .windowID = SDL_GetWindowID(window), .button = SDL_BUTTON_LEFT, .down = true, .clicks = 1, .x = (frame.x + frame.w / 2) * unit, .y = (frame.y + frame.h / 2) * unit, .timestamp = SDL_GetTicksNS()}};
	for (int i = 0; i < 2; i++) { // 第一次可能已经关闭窗口
		View *root = view_get_root(SDL_GetWindowFromID(event.button.windowID));
		if (root && !application_send_event(&event)) view_handle_event(root, &event); // 自己写主循环的窗口
		event.button.type = SDL_EVENT_MOUSE_BUTTON_UP;
		event.button.down = false;
	}
}

// 等待的途中可能已经销毁，只比较指针。
static bool contains(const View *parent, const View *view) {
	if (parent == view) return true;
	for (const View *child = parent->first_child; child; child = child->next_sibling) if (contains(child, view)) return true;
	return false;
}

static void SDLCALL perform_request(void *context) {
	const Request *request = context;
	View *view = request->view;
	if (!contains(request->holder, view) || !view_get_window(view) || view_is_hidden(view)) return;
	const ViewClass *view_class = view_get_class(view);
	switch (request->type) {
		case REQUEST_ACTION:
			if (view_class->perform_accessibility_action && view_class->perform_accessibility_action(view, request->action)) break;
			if (request->action == ACCESSIBILITY_ACTION_PRESS) click(view);
			else if (request->action == ACCESSIBILITY_ACTION_SHOW_MENU) view_show_context_menu_for_selection(view);
			break;
		case REQUEST_FOCUS: view_become_first_responder(view); break;
		case REQUEST_TEXT: // 与用户全选之后输入相同
			if (!view_class->accessibility_text || !view->responder || !view->responder->insert_text || !view_become_first_responder(view)) break;
			view_class->accessibility_text->set_selection(view, 0, SIZE_MAX);
			if (*request->text) view->responder->insert_text(view, request->text);
			else view_send_command(view, COMMAND_DELETE);
			break;
		case REQUEST_SELECTION:
			if (view_class->accessibility_text) view_class->accessibility_text->set_selection(view, request->start, request->end);
			break;
	}
	view_set_needs_display(NULL);
}

static void SDLCALL destroy_request(void *context) {
	Request *request = context;
	view_release(request->holder);
	SDL_free(request->text);
	SDL_free(request);
}

static void post(const void *node, Request values) {
	Request *request = SDL_malloc(sizeof *request);
	if (!request) return;
	*request = values;
	request->view = request->holder = (View *)node;
	while (request->holder && !view_retain(request->holder)) request->holder = request->holder->parent;
	if (request->holder) application_perform_on_main_thread(perform_request, request, destroy_request);
	else destroy_request(request);
}

static void perform(const void *node, SystemAccessibilityAction action) {
	post(node, (Request){.type = REQUEST_ACTION, .action = (AccessibilityAction)action});
}

static void set_focused(const void *node) {
	post(node, (Request){.type = REQUEST_FOCUS});
}

static void set_text(const void *node, const char *text) {
	char *copied = SDL_strdup(text);
	if (copied) post(node, (Request){.type = REQUEST_TEXT, .text = copied});
}

static void set_selection(const void *node, size_t start, size_t end) {
	post(node, (Request){.type = REQUEST_SELECTION, .start = start, .end = end});
}

// MARK: ---通知---
static const SystemAccessibilitySource source = {
	.get_children = get_children, .get_parent = get_parent, .get_window = get_window, .describe = describe_node, .hit_test = hit_test, .get_focused = get_focused, .get_range_rect = get_range_rect,
	.perform = perform, .set_focused = set_focused, .set_text = set_text, .set_selection = set_selection
};

static struct { const View *view; double value; Uint32 text; size_t start, end; } focused; // 上一次通知的内容
static struct { SDL_WindowID window; Uint32 layout; Uint64 time; } shown;

const SystemAccessibilitySource *accessibility_get_source(void) {
	return &source;
}

void accessibility_attach(SDL_Window *window) {
	system_accessibility_attach(window, &source);
}

void accessibility_forget(const View *view) {
	if (focused.view == view) focused.view = NULL;
	system_accessibility_forget(view);
}

static Uint32 hash_nodes(const View *parent, Uint32 hash) {
	for (const View *view = parent->first_child; view; view = view->next_sibling) {
		if (!is_shown(view)) continue;
		const struct { const View *view; float x, y, width, height; } values = {view, view->x, view->y, view->width, view->height};
		hash = hash_nodes(view, SDL_murmur3_32(&values, sizeof values, hash));
	}
	return SDL_murmur3_32(&parent->bounds_origin, sizeof parent->bounds_origin, hash);
}

static void check_focus(SDL_Window *window) {
	const View *view = get_focused(window);
	SystemAccessibilityNode node = {0};
	if (view) describe_node(view, &node);
	const Uint32 text = node.text ? SDL_murmur3_32(node.text, SDL_strlen(node.text), 0) : 0;
	const bool same = view == focused.view;
	const bool value_changed = same && (node.value != focused.value || text != focused.text), selection_changed = same && (node.selection_start != focused.start || node.selection_end != focused.end);
	focused.view = view;
	focused.value = node.value;
	focused.text = text;
	focused.start = node.selection_start;
	focused.end = node.selection_end;
	if (!same && view) system_accessibility_notify(window, view, SYSTEM_ACCESSIBILITY_FOCUS);
	if (value_changed) system_accessibility_notify(window, view, SYSTEM_ACCESSIBILITY_VALUE);
	if (selection_changed) system_accessibility_notify(window, view, SYSTEM_ACCESSIBILITY_SELECTION);
}

// 没有读屏软件时只判断一次。
void accessibility_update(View *root, Uint64 now, Uint64 *next) {
	if (!system_accessibility_is_active()) return;
	SDL_Window *window = view_get_window(root);
	if (!window || SDL_GetKeyboardFocus() != window) return;
	check_focus(window);
	const SDL_WindowID id = SDL_GetWindowID(window);
	if (shown.window == id && now < shown.time) return;
	const Uint32 layout = hash_nodes(root, 0);
	const bool changed = shown.window == id && shown.layout != layout;
	shown.window = id;
	shown.layout = layout;
	shown.time = now + SDL_MS_TO_NS(LAYOUT_INTERVAL);
	if (!changed) return;
	system_accessibility_notify(window, NULL, SYSTEM_ACCESSIBILITY_LAYOUT);
	view_request_update(next, shown.time); // 可能还在动画途中
}
