// 用 D-Bus 实现 AT-SPI，与 GTK 和 Qt 的程序相同。libdbus 在运行时才加载，没有安装或者没有读屏软件时什么也不做。
#include "SystemAccessibility.h"
#include "WakeEvent.h"
#include <poll.h>

// MARK: ---libdbus---
typedef struct DBusConnection DBusConnection;
typedef struct DBusMessage DBusMessage;
typedef Uint32 dbus_bool_t;
typedef struct DBusMessageIter { void *values[16]; } DBusMessageIter; // 比库中的大
typedef struct DBusError { const char *name, *message; unsigned int flags; void *padding; } DBusError;
typedef int (*DBusHandler)(DBusConnection *connection, DBusMessage *message, void *data);
typedef struct DBusObjectPathVTable { void (*unregister)(DBusConnection *, void *); DBusHandler message; void (*padding[4])(void *); } DBusObjectPathVTable;
enum { HANDLED = 0, NOT_HANDLED = 1, BUS_SESSION = 0, DISPATCH_REMAINS = 0, CALL_TIMEOUT = 500, BATCH_TIME = 12, NEXT_TIME = 4 }; // 后三个为毫秒

// X(返回值, 名称, 参数)
#define DBUS_FUNCTIONS(X) \
	X(DBusConnection *, dbus_bus_get_private, (int type, DBusError *error)) X(DBusConnection *, dbus_connection_open_private, (const char *address, DBusError *error)) \
	X(dbus_bool_t, dbus_bus_register, (DBusConnection *connection, DBusError *error)) X(const char *, dbus_bus_get_unique_name, (DBusConnection *connection)) \
	X(void, dbus_connection_set_exit_on_disconnect, (DBusConnection *connection, dbus_bool_t exits)) X(dbus_bool_t, dbus_connection_get_unix_fd, (DBusConnection *connection, int *fd)) \
	X(dbus_bool_t, dbus_connection_read_write, (DBusConnection *connection, int timeout)) X(int, dbus_connection_dispatch, (DBusConnection *connection)) \
	X(dbus_bool_t, dbus_connection_register_fallback, (DBusConnection *connection, const char *path, const DBusObjectPathVTable *table, void *data)) \
	X(dbus_bool_t, dbus_connection_add_filter, (DBusConnection *connection, DBusHandler handler, void *data, void (*free_data)(void *))) \
	X(void, dbus_bus_add_match, (DBusConnection *connection, const char *rule, DBusError *error)) \
	X(dbus_bool_t, dbus_connection_send, (DBusConnection *connection, DBusMessage *message, Uint32 *serial)) X(void, dbus_connection_flush, (DBusConnection *connection)) \
	X(DBusMessage *, dbus_connection_send_with_reply_and_block, (DBusConnection *connection, DBusMessage *message, int timeout, DBusError *error)) \
	X(DBusMessage *, dbus_message_new_method_call, (const char *name, const char *path, const char *interface, const char *method)) X(DBusMessage *, dbus_message_new_method_return, (DBusMessage *call)) \
	X(DBusMessage *, dbus_message_new_signal, (const char *path, const char *interface, const char *name)) X(DBusMessage *, dbus_message_new_error, (DBusMessage *call, const char *name, const char *text)) \
	X(void, dbus_message_unref, (DBusMessage *message)) X(int, dbus_message_get_type, (DBusMessage *message)) X(const char *, dbus_message_get_path, (DBusMessage *message)) \
	X(const char *, dbus_message_get_interface, (DBusMessage *message)) X(const char *, dbus_message_get_member, (DBusMessage *message)) X(dbus_bool_t, dbus_message_get_no_reply, (DBusMessage *message)) \
	X(dbus_bool_t, dbus_message_iter_init, (DBusMessage *message, DBusMessageIter *iter)) X(void, dbus_message_iter_init_append, (DBusMessage *message, DBusMessageIter *iter)) \
	X(int, dbus_message_iter_get_arg_type, (DBusMessageIter *iter)) X(void, dbus_message_iter_get_basic, (DBusMessageIter *iter, void *value)) X(dbus_bool_t, dbus_message_iter_next, (DBusMessageIter *iter)) \
	X(void, dbus_message_iter_recurse, (DBusMessageIter *iter, DBusMessageIter *inner)) X(dbus_bool_t, dbus_message_iter_append_basic, (DBusMessageIter *iter, int type, const void *value)) \
	X(dbus_bool_t, dbus_message_iter_open_container, (DBusMessageIter *iter, int type, const char *signature, DBusMessageIter *inner)) X(dbus_bool_t, dbus_message_iter_close_container, (DBusMessageIter *iter, DBusMessageIter *inner)) \
	X(void, dbus_error_init, (DBusError *error)) X(void, dbus_error_free, (DBusError *error))

static struct {
	SDL_SharedObject *library;
#define DECLARE(type, name, arguments) type (*name) arguments;
	DBUS_FUNCTIONS(DECLARE)
} bus;
#define C(name) bus.dbus_##name

static bool load(void) {
	static const struct { const char *name; void *pointer; } functions[] = {
#define ENTRY(type, name, arguments) {#name, &bus.name},
		DBUS_FUNCTIONS(ENTRY)
	};
	bus.library = SDL_LoadObject("libdbus-1.so.3");
	for (size_t i = 0; bus.library && i < SDL_arraysize(functions); i++) {
		const SDL_FunctionPointer found = SDL_LoadFunction(bus.library, functions[i].name);
		if (!found) return false;
		SDL_memcpy(functions[i].pointer, &found, sizeof found);
	}
	return bus.library;
}

// MARK: ---状态---
#define ROOT_PATH "/org/a11y/atspi/accessible/root"
#define NULL_PATH "/org/a11y/atspi/null"
#define PATH_PREFIX "/org/a11y/atspi/accessible/"
#define ATSPI "org.a11y.atspi."

// 应用、窗口或者窗口中的元素。
typedef struct Object {
	enum { OBJECT_NONE, OBJECT_APPLICATION, OBJECT_WINDOW, OBJECT_NODE } type;
	SDL_Window *window;
	const void *node;
} Object;

static const SystemAccessibilitySource *source;
static DBusConnection *session, *connection; // 分别为会话总线和辅助功能的总线
static const char *own_name;
static char parent_name[64] = "", parent_path[128] = NULL_PATH; // 注册之后得到的桌面
static SDL_PropertiesID known; // 已经告诉过读屏软件的元素，其他的路径都不可信
static SDL_WindowID active_window;
static SDL_Thread *watcher;
static SDL_Semaphore *processed;

static void write_node_path(const void *node, char *path, size_t size) {
	SDL_snprintf(path, size, PATH_PREFIX "n%" SDL_PRIx64, (Uint64)(uintptr_t)node);
	SDL_SetPointerProperty(known, path, (void *)node);
}

static void write_path(Object object, char *path, size_t size) {
	if (object.type == OBJECT_NODE) write_node_path(object.node, path, size);
	else if (object.type == OBJECT_WINDOW) SDL_snprintf(path, size, PATH_PREFIX "w%u", SDL_GetWindowID(object.window));
	else SDL_strlcpy(path, object.type == OBJECT_APPLICATION ? ROOT_PATH : NULL_PATH, size);
}

static Object find_object(const char *path) {
	const void *node = path ? SDL_GetPointerProperty(known, path, NULL) : NULL;
	if (node) return (Object){OBJECT_NODE, source->get_window(node), node};
	if (!path || SDL_strncmp(path, PATH_PREFIX, sizeof PATH_PREFIX - 1) != 0) return (Object){0};
	path += sizeof PATH_PREFIX - 1;
	if (SDL_strcmp(path, "root") == 0) return (Object){.type = OBJECT_APPLICATION};
	SDL_Window *window = *path == 'w' ? SDL_GetWindowFromID((SDL_WindowID)SDL_strtoul(path + 1, NULL, 10)) : NULL;
	return window ? (Object){OBJECT_WINDOW, window, NULL} : (Object){0};
}

static SystemAccessibilityNode describe(Object object) {
	SystemAccessibilityNode node = {.enabled = true};
	if (object.type == OBJECT_NODE) source->describe(object.node, &node);
	else if (object.type == OBJECT_WINDOW) {
		int width = 0, height = 0;
		SDL_GetWindowSize(object.window, &width, &height);
		node.label = SDL_GetWindowTitle(object.window);
		node.frame = (SDL_FRect){0, 0, (float)width, (float)height};
	}
	return node;
}

static bool is_listed(SDL_Window *window) {
	return source->get_children(window, NULL, NULL, 0) > 0 && !(SDL_GetWindowFlags(window) & SDL_WINDOW_HIDDEN);
}

// 返回个数，只写入前 capacity 个。
static int get_children(Object object, Object *children, int capacity) {
	int count = 0;
	if (object.type == OBJECT_APPLICATION) {
		SDL_Window **windows = SDL_GetWindows(NULL);
		for (int i = 0; windows && windows[i]; i++) {
			if (!is_listed(windows[i])) continue;
			if (count < capacity) children[count] = (Object){OBJECT_WINDOW, windows[i], NULL};
			count++;
		}
		SDL_free(windows);
		return count;
	}
	if (object.type == OBJECT_NONE) return 0;
	const void **nodes = capacity ? SDL_malloc((size_t)capacity * sizeof *nodes) : NULL;
	if (capacity && !nodes) return 0;
	count = source->get_children(object.window, object.node, nodes, capacity);
	for (int i = 0; i < SDL_min(count, capacity); i++) children[i] = (Object){OBJECT_NODE, object.window, nodes[i]};
	SDL_free(nodes);
	return count;
}

static Object get_parent(Object object) {
	if (object.type == OBJECT_WINDOW) return (Object){.type = OBJECT_APPLICATION};
	if (object.type != OBJECT_NODE) return (Object){0};
	const void *parent = source->get_parent(object.node);
	return parent ? (Object){OBJECT_NODE, object.window, parent} : (Object){OBJECT_WINDOW, object.window, NULL};
}

static Object *copy_children(Object object, int *count) {
	*count = get_children(object, NULL, 0);
	Object *children = *count ? SDL_malloc((size_t)*count * sizeof *children) : NULL;
	*count = children ? SDL_min(get_children(object, children, *count), *count) : 0;
	return children;
}

static int get_index(Object object) {
	int count, index = -1;
	Object *children = copy_children(get_parent(object), &count);
	for (int i = 0; i < count && index < 0; i++) if (children[i].type == object.type && children[i].node == object.node && children[i].window == object.window) index = i;
	SDL_free(children);
	return index;
}

// MARK: ---角色和状态---
// 编号见 atspi-constants.h。
static Uint32 get_role(Object object) {
	if (object.type == OBJECT_APPLICATION) return 75;
	if (object.type == OBJECT_WINDOW) return 23; // FRAME
	switch (describe(object).role) {
		case ACCESSIBILITY_ROLE_BUTTON:
		case ACCESSIBILITY_ROLE_COLOR_WELL:
		case ACCESSIBILITY_ROLE_MENU_BUTTON: return 43;
		case ACCESSIBILITY_ROLE_CHECK_BOX: return 7;
		case ACCESSIBILITY_ROLE_RADIO_BUTTON: return 44;
		case ACCESSIBILITY_ROLE_SWITCH:
		case ACCESSIBILITY_ROLE_DISCLOSURE_TRIANGLE: return 62; // TOGGLE_BUTTON
		case ACCESSIBILITY_ROLE_SLIDER: return 51;
		case ACCESSIBILITY_ROLE_STEPPER: return 52;
		case ACCESSIBILITY_ROLE_PROGRESS_INDICATOR:
		case ACCESSIBILITY_ROLE_BUSY_INDICATOR: return 42;
		case ACCESSIBILITY_ROLE_POP_UP_BUTTON:
		case ACCESSIBILITY_ROLE_COMBO_BOX: return 11;
		case ACCESSIBILITY_ROLE_TEXT_FIELD:
		case ACCESSIBILITY_ROLE_SEARCH_FIELD:
		case ACCESSIBILITY_ROLE_DATE_FIELD: return 79; // ENTRY
		case ACCESSIBILITY_ROLE_TEXT_AREA: return 61;
		case ACCESSIBILITY_ROLE_SECURE_TEXT_FIELD: return 40;
		case ACCESSIBILITY_ROLE_TAB_GROUP: return 38;
		case ACCESSIBILITY_ROLE_TAB: return 37;
		case ACCESSIBILITY_ROLE_SPLIT_GROUP: return 53;
		case ACCESSIBILITY_ROLE_CALENDAR: return 5;
		case ACCESSIBILITY_ROLE_TABLE: return 31; // LIST，行里的内容由应用决定，没有列
		case ACCESSIBILITY_ROLE_OUTLINE: return 65;
		case ACCESSIBILITY_ROLE_ROW: return 32;
		case ACCESSIBILITY_ROLE_STATIC_TEXT: return 29;
		case ACCESSIBILITY_ROLE_IMAGE: return 27;
		case ACCESSIBILITY_ROLE_TOOLBAR: return 63;
		case ACCESSIBILITY_ROLE_MENU_ITEM: return 35;
		default: return 39; // PANEL
	}
}

static const char *get_role_name(Uint32 role) {
	static const struct { Uint32 role; const char *name; } names[] = {
		{5, "calendar"}, {7, "check box"}, {11, "combo box"}, {23, "frame"}, {27, "image"}, {29, "label"}, {31, "list"}, {32, "list item"}, {35, "menu item"}, {37, "page tab"}, {38, "page tab list"},
		{39, "panel"}, {40, "password text"}, {42, "progress bar"}, {43, "push button"}, {44, "radio button"}, {51, "slider"}, {52, "spin button"}, {53, "split pane"}, {61, "text"}, {62, "toggle button"},
		{63, "tool bar"}, {65, "tree"}, {75, "application"}, {79, "entry"}
	};
	for (size_t i = 0; i < SDL_arraysize(names); i++) if (names[i].role == role) return names[i].name;
	return "unknown";
}

static bool is_range(AccessibilityRole role) {
	return role == ACCESSIBILITY_ROLE_SLIDER || role == ACCESSIBILITY_ROLE_STEPPER || role == ACCESSIBILITY_ROLE_PROGRESS_INDICATOR;
}

static bool is_toggle(AccessibilityRole role) {
	return role == ACCESSIBILITY_ROLE_CHECK_BOX || role == ACCESSIBILITY_ROLE_RADIO_BUTTON || role == ACCESSIBILITY_ROLE_SWITCH;
}

static bool is_pressable(const SystemAccessibilityNode *node) {
	switch (node->role) {
		case ACCESSIBILITY_ROLE_NONE:
		case ACCESSIBILITY_ROLE_GROUP:
		case ACCESSIBILITY_ROLE_RADIO_GROUP:
		case ACCESSIBILITY_ROLE_TAB_GROUP:
		case ACCESSIBILITY_ROLE_SPLIT_GROUP:
		case ACCESSIBILITY_ROLE_CALENDAR:
		case ACCESSIBILITY_ROLE_TABLE:
		case ACCESSIBILITY_ROLE_OUTLINE:
		case ACCESSIBILITY_ROLE_STATIC_TEXT:
		case ACCESSIBILITY_ROLE_IMAGE:
		case ACCESSIBILITY_ROLE_TOOLBAR:
		case ACCESSIBILITY_ROLE_BUSY_INDICATOR: return false;
		default: return !is_range(node->role) && !node->has_text;
	}
}

static Uint64 get_states(Object object) {
	enum { ACTIVE = 1, CHECKED = 4, EDITABLE = 7, ENABLED = 8, EXPANDABLE = 9, EXPANDED = 10, FOCUSABLE = 11, FOCUSED = 12, MULTI_LINE = 17, SELECTABLE = 22, SELECTED = 23, SENSITIVE = 24, SHOWING = 25, SINGLE_LINE = 26, VISIBLE = 30, INDETERMINATE = 32, CHECKABLE = 41, READ_ONLY = 43 };
#define STATE(name) (Uint64)1 << (name)
	const SystemAccessibilityNode node = describe(object);
	Uint64 states = STATE(SHOWING) | STATE(VISIBLE);
	if (node.enabled) states |= STATE(ENABLED) | STATE(SENSITIVE);
	if (object.type == OBJECT_WINDOW && SDL_GetKeyboardFocus() == object.window) states |= STATE(ACTIVE);
	if (object.type != OBJECT_NODE) return states;
	if (node.focusable) states |= STATE(FOCUSABLE);
	if (node.focused) states |= STATE(FOCUSED);
	if (is_toggle(node.role)) states |= STATE(CHECKABLE) | (node.value == 1 ? STATE(CHECKED) : node.value == 2 ? STATE(INDETERMINATE) : 0);
	if (node.role == ACCESSIBILITY_ROLE_DISCLOSURE_TRIANGLE) states |= STATE(EXPANDABLE) | (node.value ? STATE(EXPANDED) : 0);
	if (node.role == ACCESSIBILITY_ROLE_ROW || node.role == ACCESSIBILITY_ROLE_TAB) states |= STATE(SELECTABLE);
	if (node.selected) states |= STATE(SELECTED);
	if (node.has_text) states |= (node.read_only ? STATE(READ_ONLY) : STATE(EDITABLE)) | (node.role == ACCESSIBILITY_ROLE_TEXT_AREA ? STATE(MULTI_LINE) : STATE(SINGLE_LINE));
	return states;
}

// MARK: ---文字---
// AT-SPI 的位置以字为单位。
static int count_characters(const char *text, size_t length) {
	int count = 0;
	for (size_t i = 0; i < length && text[i]; i++) count += ((Uint8)text[i] & 0xC0) != 0x80;
	return count;
}

// 第 index 个字的位置，小于 0 时为末尾。
static size_t get_offset(const char *text, int index) {
	size_t offset = 0;
	if (index < 0) return SDL_strlen(text);
	for (; text[offset] && index > 0; index--) {
		offset++;
		while (((Uint8)text[offset] & 0xC0) == 0x80) offset++;
	}
	return offset;
}

static bool is_boundary(char c, Uint32 granularity) {
	return granularity == 1 ? c == ' ' || c == '\n' || c == '\t' : c == '\n';
}

// 依次为字、词、句、行和段落。
static void find_range(const char *text, int index, Uint32 granularity, size_t *start, size_t *end) {
	*start = *end = get_offset(text, SDL_max(index, 0));
	if (granularity == 0) {
		*end = get_offset(text, index + 1);
		return;
	}
	while (*start && !is_boundary(text[*start - 1], granularity)) --*start;
	while (text[*end] && !is_boundary(text[*end], granularity)) ++*end;
	if (text[*end]) ++*end; // 包括后面的空格或换行
}

// MARK: ---回复---
static void append(DBusMessageIter *iter, int type, const void *value) {
	C(message_iter_append_basic)(iter, type, value);
}

static void append_string(DBusMessageIter *iter, const char *text) {
	if (!text) text = "";
	append(iter, 's', &text);
}

static void append_int(DBusMessageIter *iter, int value) {
	append(iter, 'i', &value);
}

static void append_bool(DBusMessageIter *iter, bool value) {
	const dbus_bool_t converted = value;
	append(iter, 'b', &converted);
}

static void append_reference(DBusMessageIter *iter, const char *name, const char *path) {
	DBusMessageIter inner;
	C(message_iter_open_container)(iter, 'r', NULL, &inner);
	append(&inner, 's', &name);
	append(&inner, 'o', &path);
	C(message_iter_close_container)(iter, &inner);
}

static void append_object(DBusMessageIter *iter, Object object) {
	char path[96];
	write_path(object, path, sizeof path);
	append_reference(iter, own_name, path);
}

static void append_parent(DBusMessageIter *iter, Object object) {
	if (object.type == OBJECT_APPLICATION) append_reference(iter, parent_name, parent_path);
	else append_object(iter, get_parent(object));
}

static void append_empty_array(DBusMessageIter *iter, const char *signature) {
	DBusMessageIter inner;
	C(message_iter_open_container)(iter, 'a', signature, &inner);
	C(message_iter_close_container)(iter, &inner);
}

static void append_strings(DBusMessageIter *iter, const char *const *strings, int count) {
	DBusMessageIter inner;
	C(message_iter_open_container)(iter, 'a', "s", &inner);
	for (int i = 0; i < count; i++) append_string(&inner, strings[i]);
	C(message_iter_close_container)(iter, &inner);
}

static int read_int(DBusMessageIter *arguments) {
	Sint32 value = 0;
	const int type = C(message_iter_get_arg_type)(arguments);
	if (type == 'i' || type == 'u') C(message_iter_get_basic)(arguments, &value);
	C(message_iter_next)(arguments);
	return value;
}

static const char *read_string(DBusMessageIter *arguments) {
	const char *value = "";
	const int type = C(message_iter_get_arg_type)(arguments);
	if (type == 's' || type == 'o') C(message_iter_get_basic)(arguments, &value);
	C(message_iter_next)(arguments);
	return value;
}

// MARK: ---位置---
// 窗口坐标和逻辑单位的换算，与 View 中的相同。
static float get_unit(SDL_Window *window) {
	const float density = SDL_GetWindowPixelDensity(window), scale = SDL_GetWindowDisplayScale(window);
	return density > 0 && scale > 0 ? scale / density : 1;
}

static SDL_Rect convert_rect(Object object, SDL_FRect rect, Uint32 coordinates) {
	const float unit = object.type == OBJECT_NODE ? get_unit(object.window) : 1;
	SDL_Rect result = {(int)(rect.x * unit), (int)(rect.y * unit), (int)SDL_ceilf(rect.w * unit), (int)SDL_ceilf(rect.h * unit)};
	int x = 0, y = 0;
	if (coordinates == 0 && object.window && SDL_GetWindowPosition(object.window, &x, &y)) result.x += x, result.y += y; // 0 为屏幕
	return result;
}

static void append_rect(DBusMessageIter *iter, SDL_Rect rect, bool wrapped) {
	DBusMessageIter inner, *target = iter;
	if (wrapped) C(message_iter_open_container)(iter, 'r', NULL, &inner), target = &inner;
	append_int(target, rect.x);
	append_int(target, rect.y);
	append_int(target, rect.w);
	append_int(target, rect.h);
	if (wrapped) C(message_iter_close_container)(iter, &inner);
}

static Object hit_test(Object object, int x, int y, Uint32 coordinates) {
	if (!object.window) return (Object){0};
	int left = 0, top = 0;
	if (coordinates == 0) SDL_GetWindowPosition(object.window, &left, &top);
	const float unit = get_unit(object.window);
	const void *node = source->hit_test(object.window, (SDL_FPoint){(float)(x - left) / unit, (float)(y - top) / unit});
	return node ? (Object){OBJECT_NODE, object.window, node} : object;
}

// MARK: ---方法---
typedef struct Call {
	Object object;
	const char *member;
	DBusMessageIter arguments, reply;
} Call;

static bool is(const Call *call, const char *member) {
	return SDL_strcmp(call->member, member) == 0;
}

static bool call_accessible(Call *call) {
	const Object object = call->object;
	const SystemAccessibilityNode node = describe(object);
	if (is(call, "GetChildAtIndex")) {
		int count;
		Object *children = copy_children(object, &count);
		const int index = read_int(&call->arguments);
		append_object(&call->reply, index >= 0 && index < count ? children[index] : (Object){0});
		SDL_free(children);
	} else if (is(call, "GetChildren")) {
		int count;
		Object *children = copy_children(object, &count);
		DBusMessageIter inner;
		C(message_iter_open_container)(&call->reply, 'a', "(so)", &inner);
		for (int i = 0; i < count; i++) append_object(&inner, children[i]);
		C(message_iter_close_container)(&call->reply, &inner);
		SDL_free(children);
	} else if (is(call, "GetIndexInParent")) append_int(&call->reply, get_index(object));
	else if (is(call, "GetRelationSet")) append_empty_array(&call->reply, "(ua(so))");
	else if (is(call, "GetRole")) append(&call->reply, 'u', &(Uint32){get_role(object)});
	else if (is(call, "GetRoleName") || is(call, "GetLocalizedRoleName")) append_string(&call->reply, get_role_name(get_role(object)));
	else if (is(call, "GetState")) {
		const Uint64 states = get_states(object);
		const Uint32 parts[] = {(Uint32)states, (Uint32)(states >> 32)};
		DBusMessageIter inner;
		C(message_iter_open_container)(&call->reply, 'a', "u", &inner);
		for (int i = 0; i < 2; i++) append(&inner, 'u', &parts[i]);
		C(message_iter_close_container)(&call->reply, &inner);
	} else if (is(call, "GetAttributes")) append_empty_array(&call->reply, "{ss}");
	else if (is(call, "GetApplication")) append_object(&call->reply, (Object){.type = OBJECT_APPLICATION});
	else if (is(call, "GetInterfaces")) {
		const char *names[6] = {ATSPI "Accessible"};
		int count = 1;
		if (object.type == OBJECT_APPLICATION) names[count++] = ATSPI "Application";
		else names[count++] = ATSPI "Component";
		if (object.type == OBJECT_NODE && is_pressable(&node)) names[count++] = ATSPI "Action";
		if (is_range(node.role)) names[count++] = ATSPI "Value";
		if (node.has_text || node.role == ACCESSIBILITY_ROLE_STATIC_TEXT) names[count++] = ATSPI "Text";
		if (node.has_text && !node.read_only) names[count++] = ATSPI "EditableText";
		append_strings(&call->reply, names, count);
	} else return false;
	return true;
}

static bool call_component(Call *call) {
	const Object object = call->object;
	const SDL_FRect frame = describe(object).frame;
	if (is(call, "Contains")) {
		const int x = read_int(&call->arguments), y = read_int(&call->arguments);
		const SDL_Rect rect = convert_rect(object, frame, (Uint32)read_int(&call->arguments));
		append_bool(&call->reply, SDL_PointInRect(&(SDL_Point){x, y}, &rect));
	} else if (is(call, "GetAccessibleAtPoint")) {
		const int x = read_int(&call->arguments), y = read_int(&call->arguments);
		append_object(&call->reply, hit_test(object, x, y, (Uint32)read_int(&call->arguments)));
	} else if (is(call, "GetExtents")) append_rect(&call->reply, convert_rect(object, frame, (Uint32)read_int(&call->arguments)), true);
	else if (is(call, "GetPosition") || is(call, "GetSize")) {
		const bool size = is(call, "GetSize");
		const SDL_Rect rect = convert_rect(object, frame, size ? 1 : (Uint32)read_int(&call->arguments));
		append_int(&call->reply, size ? rect.w : rect.x);
		append_int(&call->reply, size ? rect.h : rect.y);
	} else if (is(call, "GetLayer")) append(&call->reply, 'u', &(Uint32){object.type == OBJECT_WINDOW ? 7 : 3});
	else if (is(call, "GetMDIZOrder")) append(&call->reply, 'n', &(Sint16){0});
	else if (is(call, "GetAlpha")) append(&call->reply, 'd', &(double){1});
	else if (is(call, "GrabFocus")) {
		if (object.type == OBJECT_NODE) source->set_focused(object.node);
		append_bool(&call->reply, object.type == OBJECT_NODE);
	} else if (is(call, "ScrollTo") || is(call, "ScrollToPoint") || is(call, "SetExtents") || is(call, "SetPosition") || is(call, "SetSize")) append_bool(&call->reply, false);
	else return false;
	return true;
}

static bool call_action(Call *call) {
	if (is(call, "GetName") || is(call, "GetLocalizedName")) append_string(&call->reply, "click");
	else if (is(call, "GetDescription") || is(call, "GetKeyBinding")) append_string(&call->reply, "");
	else if (is(call, "GetActions")) {
		DBusMessageIter array, inner;
		C(message_iter_open_container)(&call->reply, 'a', "(sss)", &array);
		C(message_iter_open_container)(&array, 'r', NULL, &inner);
		append_string(&inner, "click");
		append_string(&inner, "");
		append_string(&inner, "");
		C(message_iter_close_container)(&array, &inner);
		C(message_iter_close_container)(&call->reply, &array);
	} else if (is(call, "DoAction")) {
		const SystemAccessibilityNode node = describe(call->object);
		const bool ok = call->object.type == OBJECT_NODE && node.enabled && is_pressable(&node);
		if (ok) source->perform(call->object.node, SYSTEM_ACCESSIBILITY_PRESS);
		append_bool(&call->reply, ok);
	} else return false;
	return true;
}

static bool call_text(Call *call) {
	const SystemAccessibilityNode node = describe(call->object);
	const char *text = node.has_text ? node.text : node.label ? node.label : "";
	if (is(call, "GetText")) {
		const int first = read_int(&call->arguments), last = read_int(&call->arguments);
		const size_t start = get_offset(text, first), end = get_offset(text, last);
		char *part = SDL_strndup(text + start, end > start ? end - start : 0);
		append_string(&call->reply, part);
		SDL_free(part);
	} else if (is(call, "GetStringAtOffset") || is(call, "GetTextAtOffset")) {
		static const Uint32 granularities[] = {0, 1, 1, 2, 2, 3, 3}; // GetTextAtOffset 使用旧的编号
		const bool old = is(call, "GetTextAtOffset");
		const int index = read_int(&call->arguments);
		const Uint32 type = (Uint32)read_int(&call->arguments);
		size_t start, end;
		find_range(text, index, old ? granularities[SDL_min(type, SDL_arraysize(granularities) - 1)] : type, &start, &end);
		char *part = SDL_strndup(text + start, end - start);
		append_string(&call->reply, part);
		append_int(&call->reply, count_characters(text, start));
		append_int(&call->reply, count_characters(text, end));
		SDL_free(part);
	} else if (is(call, "GetCharacterAtOffset")) {
		const char *at = text + get_offset(text, read_int(&call->arguments));
		append_int(&call->reply, (int)SDL_StepUTF8(&at, NULL));
	} else if (is(call, "GetNSelections")) append_int(&call->reply, node.selection_start != node.selection_end);
	else if (is(call, "GetSelection")) {
		append_int(&call->reply, count_characters(text, node.selection_start));
		append_int(&call->reply, count_characters(text, node.selection_end));
	} else if (is(call, "SetSelection") || is(call, "AddSelection") || is(call, "SetCaretOffset") || is(call, "RemoveSelection")) {
		if (is(call, "SetSelection") || is(call, "RemoveSelection")) read_int(&call->arguments); // 编号，只有一处
		const int first = is(call, "RemoveSelection") ? count_characters(text, node.selection_end) : read_int(&call->arguments);
		const int last = is(call, "SetCaretOffset") || is(call, "RemoveSelection") ? first : read_int(&call->arguments);
		if (node.has_text) source->set_selection(call->object.node, get_offset(text, first), get_offset(text, last));
		append_bool(&call->reply, node.has_text);
	} else if (is(call, "GetCharacterExtents") || is(call, "GetRangeExtents")) {
		const int first = read_int(&call->arguments), last = is(call, "GetRangeExtents") ? read_int(&call->arguments) : first + 1;
		const SDL_FRect rect = node.has_text ? source->get_range_rect(call->object.node, get_offset(text, first), get_offset(text, last)) : node.frame;
		append_rect(&call->reply, convert_rect(call->object, rect, (Uint32)read_int(&call->arguments)), false);
	} else if (is(call, "GetOffsetAtPoint")) append_int(&call->reply, -1);
	else if (is(call, "GetDefaultAttributes") || is(call, "GetDefaultAttributeSet")) append_empty_array(&call->reply, "{ss}");
	else if (is(call, "GetAttributes") || is(call, "GetAttributeRun")) {
		append_empty_array(&call->reply, "{ss}");
		append_int(&call->reply, 0);
		append_int(&call->reply, count_characters(text, SDL_strlen(text)));
	} else return false;
	return true;
}

static bool call_editable(Call *call) {
	const SystemAccessibilityNode node = describe(call->object);
	if (!is(call, "SetTextContents")) return false;
	const bool ok = node.has_text && !node.read_only && node.enabled;
	if (ok) source->set_text(call->object.node, read_string(&call->arguments));
	append_bool(&call->reply, ok);
	return true;
}

// MARK: ---属性---
typedef enum ValueType { VALUE_STRING = 's', VALUE_INT = 'i', VALUE_DOUBLE = 'd', VALUE_PARENT = 'r' } ValueType;
typedef struct Property { const char *interface, *name; ValueType type; } Property;
static const Property properties[] = {
	{ATSPI "Accessible", "Name", VALUE_STRING}, {ATSPI "Accessible", "Description", VALUE_STRING}, {ATSPI "Accessible", "Parent", VALUE_PARENT}, {ATSPI "Accessible", "ChildCount", VALUE_INT},
	{ATSPI "Accessible", "Locale", VALUE_STRING}, {ATSPI "Accessible", "AccessibleId", VALUE_STRING}, {ATSPI "Accessible", "HelpText", VALUE_STRING},
	{ATSPI "Application", "ToolkitName", VALUE_STRING}, {ATSPI "Application", "Version", VALUE_STRING}, {ATSPI "Application", "ToolkitVersion", VALUE_STRING}, {ATSPI "Application", "AtspiVersion", VALUE_STRING}, {ATSPI "Application", "Id", VALUE_INT},
	{ATSPI "Action", "NActions", VALUE_INT}, {ATSPI "Value", "MinimumValue", VALUE_DOUBLE}, {ATSPI "Value", "MaximumValue", VALUE_DOUBLE}, {ATSPI "Value", "MinimumIncrement", VALUE_DOUBLE},
	{ATSPI "Value", "CurrentValue", VALUE_DOUBLE}, {ATSPI "Value", "Text", VALUE_STRING}, {ATSPI "Text", "CharacterCount", VALUE_INT}, {ATSPI "Text", "CaretOffset", VALUE_INT}
};

static void append_property(DBusMessageIter *iter, Object object, const Property *property) {
	const SystemAccessibilityNode node = describe(object);
	const char *name = property->name, *text = node.has_text ? node.text : node.label ? node.label : "", *string = "";
	const char signature[] = {(char)property->type, 0};
	int number = 0;
	double value = 0;
	DBusMessageIter inner;
	C(message_iter_open_container)(iter, 'v', property->type == VALUE_PARENT ? "(so)" : signature, &inner);
	if (SDL_strcmp(name, "Name") == 0) string = object.type == OBJECT_APPLICATION ? SDL_GetAppMetadataProperty(SDL_PROP_APP_METADATA_NAME_STRING) : node.role == ACCESSIBILITY_ROLE_RADIO_GROUP || node.role == ACCESSIBILITY_ROLE_TAB_GROUP ? "" : node.label; // 这两种为选中的一项
	else if (SDL_strcmp(name, "Description") == 0 || SDL_strcmp(name, "HelpText") == 0) string = node.help && (!node.label || SDL_strcmp(node.help, node.label) != 0) ? node.help : "";
	else if (SDL_strcmp(name, "ToolkitName") == 0) string = "OrielUI";
	else if (SDL_strcmp(name, "AtspiVersion") == 0) string = "2.1";
	else if (SDL_strcmp(name, "ChildCount") == 0) number = get_children(object, NULL, 0);
	else if (SDL_strcmp(name, "NActions") == 0) number = is_pressable(&node);
	else if (SDL_strcmp(name, "CharacterCount") == 0) number = count_characters(text, SDL_strlen(text));
	else if (SDL_strcmp(name, "CaretOffset") == 0) number = count_characters(text, node.selection_end);
	else if (SDL_strcmp(name, "MinimumValue") == 0) value = node.min_value;
	else if (SDL_strcmp(name, "MaximumValue") == 0) value = node.max_value;
	else if (SDL_strcmp(name, "CurrentValue") == 0) value = node.value;
	switch (property->type) {
		case VALUE_STRING: append_string(&inner, string); break;
		case VALUE_INT: append_int(&inner, number); break;
		case VALUE_DOUBLE: append(&inner, 'd', &value); break;
		case VALUE_PARENT: append_parent(&inner, object); break;
	}
	C(message_iter_close_container)(iter, &inner);
}

static void set_property(Object object, DBusMessageIter *arguments) {
	const char *interface = read_string(arguments), *name = read_string(arguments);
	DBusMessageIter inner;
	double wanted;
	if (SDL_strcmp(interface, ATSPI "Value") != 0 || SDL_strcmp(name, "CurrentValue") != 0 || C(message_iter_get_arg_type)(arguments) != 'v') return;
	C(message_iter_recurse)(arguments, &inner);
	if (C(message_iter_get_arg_type)(&inner) != 'd') return;
	C(message_iter_get_basic)(&inner, &wanted);
	const SystemAccessibilityNode node = describe(object);
	if (is_range(node.role) && wanted != node.value) source->perform(object.node, wanted > node.value ? SYSTEM_ACCESSIBILITY_INCREMENT : SYSTEM_ACCESSIBILITY_DECREMENT); // 只能一步一步改变
}

static bool call_properties(Call *call) {
	if (is(call, "Set")) {
		if (call->object.type == OBJECT_NODE) set_property(call->object, &call->arguments);
		return true;
	}
	const char *interface = read_string(&call->arguments);
	if (is(call, "Get")) {
		const char *name = read_string(&call->arguments);
		for (size_t i = 0; i < SDL_arraysize(properties); i++) {
			if (SDL_strcmp(properties[i].interface, interface) != 0 || SDL_strcmp(properties[i].name, name) != 0) continue;
			append_property(&call->reply, call->object, &properties[i]);
			return true;
		}
		return false;
	}
	if (!is(call, "GetAll")) return false;
	DBusMessageIter array, entry;
	C(message_iter_open_container)(&call->reply, 'a', "{sv}", &array);
	for (size_t i = 0; i < SDL_arraysize(properties); i++) {
		if (SDL_strcmp(properties[i].interface, interface) != 0) continue;
		C(message_iter_open_container)(&array, 'e', NULL, &entry);
		append_string(&entry, properties[i].name);
		append_property(&entry, call->object, &properties[i]);
		C(message_iter_close_container)(&array, &entry);
	}
	C(message_iter_close_container)(&call->reply, &array);
	return true;
}

static int handled; // 这一次回复了多少个

static int handle_message(DBusConnection *from, DBusMessage *message, void *data) {
	(void)data;
	handled++;
	enum { METHOD_CALL = 1 };
	const char *interface = C(message_get_interface)(message), *path = C(message_get_path)(message);
	Call call = {.object = find_object(path), .member = C(message_get_member)(message)};
	if (C(message_get_type)(message) != METHOD_CALL || !interface || !call.member) return NOT_HANDLED;
	DBusMessage *reply = C(message_new_method_return)(message);
	if (!reply) return NOT_HANDLED;
	C(message_iter_init)(message, &call.arguments);
	C(message_iter_init_append)(reply, &call.reply);
	bool ok = false;
	if (SDL_strcmp(path, "/org/a11y/atspi/cache") == 0 && is(&call, "GetItems")) append_empty_array(&call.reply, "((so)(so)(so)iiassusau)"), ok = true; // 让读屏软件逐个读取
	else if (!call.object.type) ok = false;
	else if (SDL_strcmp(interface, ATSPI "Accessible") == 0) ok = call_accessible(&call);
	else if (SDL_strcmp(interface, "org.freedesktop.DBus.Properties") == 0) ok = call_properties(&call);
	else if (SDL_strcmp(interface, ATSPI "Component") == 0) ok = call_component(&call);
	else if (SDL_strcmp(interface, ATSPI "Action") == 0) ok = call_action(&call);
	else if (SDL_strcmp(interface, ATSPI "Text") == 0) ok = call_text(&call);
	else if (SDL_strcmp(interface, ATSPI "EditableText") == 0) ok = call_editable(&call);
	else if (SDL_strcmp(interface, ATSPI "Application") == 0 && is(&call, "GetLocale")) append_string(&call.reply, ""), ok = true;
	if (!ok) {
		C(message_unref)(reply);
		reply = C(message_new_error)(message, "org.freedesktop.DBus.Error.UnknownMethod", "Not supported");
	}
	if (reply && !C(message_get_no_reply)(message)) C(connection_send)(from, reply, NULL);
	if (reply) C(message_unref)(reply);
	return HANDLED;
}

// MARK: ---通知---
// 参数为 (说明, 数值, 数值, 内容, 属性)，内容为 text 或者 0。
static void emit(Object object, const char *interface, const char *name, const char *detail, int first, int second, const char *text) {
	char path[96];
	write_path(object, path, sizeof path);
	DBusMessage *signal = connection ? C(message_new_signal)(path, interface, name) : NULL;
	if (!signal) return;
	DBusMessageIter iter, inner;
	C(message_iter_init_append)(signal, &iter);
	append_string(&iter, detail);
	append_int(&iter, first);
	append_int(&iter, second);
	C(message_iter_open_container)(&iter, 'v', text ? "s" : "i", &inner);
	if (text) append_string(&inner, text);
	else append_int(&inner, 0);
	C(message_iter_close_container)(&iter, &inner);
	append_empty_array(&iter, "{sv}");
	C(connection_send)(connection, signal, NULL);
	C(message_unref)(signal);
}

#define OBJECT_EVENT ATSPI "Event.Object"
static void notify_window(SDL_Window *window) {
	const SDL_WindowID id = SDL_GetWindowID(window);
	if (id == active_window) return;
	SDL_Window *old = SDL_GetWindowFromID(active_window);
	active_window = id;
	if (old) emit((Object){OBJECT_WINDOW, old, NULL}, ATSPI "Event.Window", "Deactivate", "", 0, 0, SDL_GetWindowTitle(old));
	emit((Object){OBJECT_WINDOW, window, NULL}, ATSPI "Event.Window", "Activate", "", 0, 0, SDL_GetWindowTitle(window));
	emit((Object){OBJECT_WINDOW, window, NULL}, OBJECT_EVENT, "StateChanged", "active", 1, 0, NULL);
}

void system_accessibility_notify(SDL_Window *window, const void *node, SystemAccessibilityChange change) {
	if (!connection) return;
	const Object object = node ? (Object){OBJECT_NODE, window, node} : (Object){OBJECT_WINDOW, window, NULL};
	const SystemAccessibilityNode values = describe(object);
	notify_window(window);
	switch (change) {
		case SYSTEM_ACCESSIBILITY_FOCUS: emit(object, OBJECT_EVENT, "StateChanged", "focused", 1, 0, NULL); break;
		case SYSTEM_ACCESSIBILITY_VALUE:
			if (values.has_text) emit(object, OBJECT_EVENT, "TextChanged", "insert", 0, count_characters(values.text, SDL_strlen(values.text)), values.text);
			else if (is_toggle(values.role)) emit(object, OBJECT_EVENT, "StateChanged", "checked", values.value == 1, 0, NULL);
			else emit(object, OBJECT_EVENT, "PropertyChange", "accessible-value", 0, 0, NULL);
			break;
		case SYSTEM_ACCESSIBILITY_SELECTION:
			if (!values.has_text) break;
			emit(object, OBJECT_EVENT, "TextCaretMoved", "", count_characters(values.text, values.selection_end), 0, NULL);
			emit(object, OBJECT_EVENT, "TextSelectionChanged", "", 0, 0, NULL);
			break;
		case SYSTEM_ACCESSIBILITY_LAYOUT: emit(object, OBJECT_EVENT, "ChildrenChanged", "add", 0, 0, NULL); break;
	}
	C(connection_flush)(connection);
}

void system_accessibility_forget(const void *node) {
	if (!connection) return;
	char path[96];
	SDL_snprintf(path, sizeof path, PATH_PREFIX "n%" SDL_PRIx64, (Uint64)(uintptr_t)node);
	if (!SDL_HasProperty(known, path)) return;
	emit((Object){OBJECT_NODE, NULL, node}, OBJECT_EVENT, "StateChanged", "defunct", 1, 0, NULL);
	SDL_ClearProperty(known, path);
}

// MARK: ---连接---
// 会话总线上的属性，是否正在使用辅助功能。
static bool read_enabled(const char *name) {
	DBusMessage *call = C(message_new_method_call)("org.a11y.Bus", "/org/a11y/bus", "org.freedesktop.DBus.Properties", "Get");
	DBusMessageIter iter, inner;
	dbus_bool_t enabled = false;
	if (!call) return false;
	C(message_iter_init_append)(call, &iter);
	append_string(&iter, "org.a11y.Status");
	append_string(&iter, name);
	DBusMessage *reply = C(connection_send_with_reply_and_block)(session, call, CALL_TIMEOUT, NULL);
	C(message_unref)(call);
	if (!reply) return false;
	if (C(message_iter_init)(reply, &iter) && C(message_iter_get_arg_type)(&iter) == 'v') {
		C(message_iter_recurse)(&iter, &inner);
		if (C(message_iter_get_arg_type)(&inner) == 'b') C(message_iter_get_basic)(&inner, &enabled);
	}
	C(message_unref)(reply);
	return enabled;
}

static DBusConnection *open_bus(void) {
	DBusMessage *call = C(message_new_method_call)("org.a11y.Bus", "/org/a11y/bus", "org.a11y.Bus", "GetAddress");
	DBusMessage *reply = call ? C(connection_send_with_reply_and_block)(session, call, CALL_TIMEOUT, NULL) : NULL;
	DBusMessageIter iter;
	if (call) C(message_unref)(call);
	DBusConnection *opened = NULL;
	if (reply && C(message_iter_init)(reply, &iter)) {
		opened = C(connection_open_private)(read_string(&iter), NULL);
		if (opened) C(connection_set_exit_on_disconnect)(opened, false);
		if (opened && !C(bus_register)(opened, NULL)) opened = NULL;
	}
	if (reply) C(message_unref)(reply);
	return opened;
}

// 把应用加到桌面上。
static void embed(void) {
	DBusMessage *call = C(message_new_method_call)(ATSPI "Registry", ROOT_PATH, ATSPI "Socket", "Embed");
	DBusMessageIter iter, inner;
	if (!call) return;
	C(message_iter_init_append)(call, &iter);
	append_reference(&iter, own_name, ROOT_PATH);
	DBusMessage *reply = C(connection_send_with_reply_and_block)(connection, call, CALL_TIMEOUT, NULL);
	C(message_unref)(call);
	if (!reply) return;
	if (C(message_iter_init)(reply, &iter) && C(message_iter_get_arg_type)(&iter) == 'r') {
		C(message_iter_recurse)(&iter, &inner);
		SDL_strlcpy(parent_name, read_string(&inner), sizeof parent_name);
		SDL_strlcpy(parent_path, read_string(&inner), sizeof parent_path);
	}
	C(message_unref)(reply);
}

static void connect_bus(void) {
	static const DBusObjectPathVTable table = {.message = handle_message};
	if (connection || !(read_enabled("IsEnabled") || read_enabled("ScreenReaderEnabled"))) return;
	connection = open_bus();
	if (!connection) return;
	own_name = C(bus_get_unique_name)(connection);
	C(connection_register_fallback)(connection, "/org/a11y/atspi", &table, NULL);
	embed();
}

// 打开或者安装读屏软件之后再连接。
static int handle_session(DBusConnection *from, DBusMessage *message, void *data) {
	(void)from;
	(void)data;
	const char *member = C(message_get_member)(message), *path = C(message_get_path)(message);
	if (member && path && SDL_strcmp(member, "PropertiesChanged") == 0 && SDL_strcmp(path, "/org/a11y/bus") == 0) *(bool *)data = true;
	return NOT_HANDLED;
}

// 有新的消息时唤醒主循环，处理完再等下一次。
static int SDLCALL watch(void *data) {
	(void)data;
	for (;;) {
		struct pollfd descriptors[2] = {{.fd = -1, .events = POLLIN}, {.fd = -1, .events = POLLIN}};
		C(connection_get_unix_fd)(session, &descriptors[0].fd);
		if (connection) C(connection_get_unix_fd)(connection, &descriptors[1].fd);
		if (poll(descriptors, 2, -1) < 0) continue;
		if ((descriptors[0].revents | descriptors[1].revents) & (POLLHUP | POLLERR | POLLNVAL)) return 0; // 总线关闭了
		wake_event_push();
		SDL_WaitSemaphore(processed);
	}
}

static void drain(DBusConnection *from) {
	C(connection_read_write)(from, 0);
	while (C(connection_dispatch)(from) == DISPATCH_REMAINS) {} // 还有没处理的消息
	C(connection_flush)(from);
}

bool system_accessibility_is_active(void) {
	static bool changed;
	if (!session) return false;
	static bool filtering;
	if (!filtering) filtering = C(connection_add_filter)(session, handle_session, &changed, NULL);
	drain(session);
	if (changed) connect_bus();
	changed = false;
	// 读屏软件一个接一个地读取，紧接着还有时一起处理，不必每次都等到下一帧。
	const Uint64 start = SDL_GetTicks();
	handled = 0;
	if (connection) drain(connection);
	for (int before = 0; connection && before != handled && SDL_GetTicks() - start < BATCH_TIME;) {
		before = handled;
		C(connection_read_write)(connection, NEXT_TIME);
		drain(connection);
	}
	if (!SDL_GetSemaphoreValue(processed)) SDL_SignalSemaphore(processed);
	return connection;
}

void system_accessibility_attach(SDL_Window *window, const SystemAccessibilitySource *provider) {
	(void)window;
	static bool tried;
	const char *driver = SDL_GetCurrentVideoDriver();
	source = provider;
	if (tried || !driver || SDL_strcmp(driver, "dummy") == 0 || SDL_strcmp(driver, "offscreen") == 0) return;
	tried = true;
	if (!load()) return;
	session = C(bus_get_private)(BUS_SESSION, NULL);
	if (!session) return;
	C(connection_set_exit_on_disconnect)(session, false);
	known = SDL_CreateProperties();
	C(bus_add_match)(session, "type='signal',path='/org/a11y/bus',interface='org.freedesktop.DBus.Properties'", NULL);
	connect_bus();
	processed = SDL_CreateSemaphore(0);
	watcher = processed ? SDL_CreateThread(watch, "orielui.accessibility", NULL) : NULL;
	if (watcher) SDL_DetachThread(watcher); // 一直运行到程序结束
}
