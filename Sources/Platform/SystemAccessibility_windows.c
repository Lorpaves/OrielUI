// 用 UI Automation 提供窗口中的元素，供“讲述人”和 NVDA 等使用。
#define COBJMACROS
#define CINTERFACE
#define WIN32_LEAN_AND_MEAN
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00
#endif
#include "SystemAccessibility.h"
#include <windows.h>
#include <ole2.h>
#include <uiautomation.h>

static const SystemAccessibilitySource *source;
static bool active;
static const wchar_t original_property[] = L"OrielUIAccessibilityProc";

// 每个接口在结构体中各占一个指针，方法中由它找回元素。
typedef struct Element {
	IRawElementProviderSimple simple;
	IRawElementProviderFragment fragment;
	IRawElementProviderFragmentRoot root; // 只有窗口的最外层使用
	IInvokeProvider invoke;
	IToggleProvider toggle;
	IValueProvider value;
	IRangeValueProvider range;
	ISelectionItemProvider selection_item;
	IExpandCollapseProvider expand;
	LONG references;
	SDL_WindowID window;
	const void *node; // 窗口的最外层为 NULL
	bool is_root, dead;
	struct Element *next; // 还在使用的
} Element;
static Element *elements;

#define FROM(pointer, member) ((Element *)((char *)(pointer) - offsetof(Element, member)))

static Element *get_element(SDL_Window *window, const void *node);

// MARK: ---工具---
static HWND get_handle(SDL_Window *window) {
	return window ? SDL_GetPointerProperty(SDL_GetWindowProperties(window), SDL_PROP_WINDOW_WIN32_HWND_POINTER, NULL) : NULL;
}

static BSTR create_bstr(const char *text) {
	const int count = text ? MultiByteToWideChar(CP_UTF8, 0, text, -1, NULL, 0) : 0;
	BSTR string = count > 0 ? SysAllocStringLen(NULL, (UINT)count - 1) : NULL;
	if (string) MultiByteToWideChar(CP_UTF8, 0, text, -1, string, count);
	return string;
}

static char *create_utf8(const wchar_t *text) {
	const int count = text ? WideCharToMultiByte(CP_UTF8, 0, text, -1, NULL, 0, NULL, NULL) : 0;
	char *string = count > 0 ? SDL_malloc((size_t)count) : NULL;
	if (string) WideCharToMultiByte(CP_UTF8, 0, text, -1, string, count, NULL, NULL);
	return string;
}

// 元素已经销毁时返回 false。
static bool describe(const Element *element, SystemAccessibilityNode *node) {
	*node = (SystemAccessibilityNode){.enabled = true};
	SDL_Window *window = SDL_GetWindowFromID(element->window);
	if (element->dead || !window) return false;
	active = true;
	if (element->node) source->describe(element->node, node);
	else node->label = SDL_GetWindowTitle(window);
	return true;
}

static bool is_range(AccessibilityRole role) {
	return role == ACCESSIBILITY_ROLE_SLIDER || role == ACCESSIBILITY_ROLE_STEPPER || role == ACCESSIBILITY_ROLE_PROGRESS_INDICATOR;
}

static bool is_toggle(AccessibilityRole role) {
	return role == ACCESSIBILITY_ROLE_CHECK_BOX || role == ACCESSIBILITY_ROLE_SWITCH;
}

static bool is_selectable(AccessibilityRole role) {
	return role == ACCESSIBILITY_ROLE_RADIO_BUTTON || role == ACCESSIBILITY_ROLE_ROW || role == ACCESSIBILITY_ROLE_TAB;
}

static bool is_invokable(AccessibilityRole role) {
	return role == ACCESSIBILITY_ROLE_BUTTON || role == ACCESSIBILITY_ROLE_MENU_BUTTON || role == ACCESSIBILITY_ROLE_POP_UP_BUTTON || role == ACCESSIBILITY_ROLE_COLOR_WELL || role == ACCESSIBILITY_ROLE_MENU_ITEM;
}

static bool has_value(const SystemAccessibilityNode *node) {
	return node->has_text || node->role == ACCESSIBILITY_ROLE_DATE_FIELD || node->role == ACCESSIBILITY_ROLE_POP_UP_BUTTON || node->role == ACCESSIBILITY_ROLE_SECURE_TEXT_FIELD;
}

static CONTROLTYPEID get_control_type(AccessibilityRole role) {
	switch (role) {
		case ACCESSIBILITY_ROLE_BUTTON:
		case ACCESSIBILITY_ROLE_COLOR_WELL:
		case ACCESSIBILITY_ROLE_MENU_BUTTON:
		case ACCESSIBILITY_ROLE_SWITCH:
		case ACCESSIBILITY_ROLE_DISCLOSURE_TRIANGLE: return UIA_ButtonControlTypeId;
		case ACCESSIBILITY_ROLE_CHECK_BOX: return UIA_CheckBoxControlTypeId;
		case ACCESSIBILITY_ROLE_RADIO_BUTTON: return UIA_RadioButtonControlTypeId;
		case ACCESSIBILITY_ROLE_SLIDER: return UIA_SliderControlTypeId;
		case ACCESSIBILITY_ROLE_STEPPER: return UIA_SpinnerControlTypeId;
		case ACCESSIBILITY_ROLE_PROGRESS_INDICATOR:
		case ACCESSIBILITY_ROLE_BUSY_INDICATOR: return UIA_ProgressBarControlTypeId;
		case ACCESSIBILITY_ROLE_POP_UP_BUTTON:
		case ACCESSIBILITY_ROLE_COMBO_BOX: return UIA_ComboBoxControlTypeId;
		case ACCESSIBILITY_ROLE_TEXT_FIELD:
		case ACCESSIBILITY_ROLE_SEARCH_FIELD:
		case ACCESSIBILITY_ROLE_DATE_FIELD:
		case ACCESSIBILITY_ROLE_SECURE_TEXT_FIELD: return UIA_EditControlTypeId;
		case ACCESSIBILITY_ROLE_TEXT_AREA: return UIA_DocumentControlTypeId;
		case ACCESSIBILITY_ROLE_TAB_GROUP: return UIA_TabControlTypeId;
		case ACCESSIBILITY_ROLE_TAB: return UIA_TabItemControlTypeId;
		case ACCESSIBILITY_ROLE_CALENDAR: return UIA_CalendarControlTypeId;
		case ACCESSIBILITY_ROLE_TABLE: return UIA_ListControlTypeId;
		case ACCESSIBILITY_ROLE_OUTLINE: return UIA_TreeControlTypeId;
		case ACCESSIBILITY_ROLE_ROW: return UIA_ListItemControlTypeId;
		case ACCESSIBILITY_ROLE_STATIC_TEXT: return UIA_TextControlTypeId;
		case ACCESSIBILITY_ROLE_IMAGE: return UIA_ImageControlTypeId;
		case ACCESSIBILITY_ROLE_TOOLBAR: return UIA_ToolBarControlTypeId;
		case ACCESSIBILITY_ROLE_MENU_ITEM: return UIA_MenuItemControlTypeId;
		default: return UIA_GroupControlTypeId;
	}
}

static struct UiaRect to_screen(const Element *element, SDL_FRect rect) {
	SDL_Window *window = SDL_GetWindowFromID(element->window);
	const float density = SDL_GetWindowPixelDensity(window), scale = SDL_GetWindowDisplayScale(window), unit = density > 0 && scale > 0 ? scale / density : 1; // 与 View 中的相同
	POINT corner = {(LONG)(rect.x * unit), (LONG)(rect.y * unit)};
	ClientToScreen(get_handle(window), &corner);
	return (struct UiaRect){corner.x, corner.y, rect.w * unit, rect.h * unit};
}

// MARK: ---引用---
static HRESULT query(Element *element, REFIID id, void **out) {
	*out = NULL;
	if (IsEqualIID(id, &IID_IUnknown) || IsEqualIID(id, &IID_IRawElementProviderSimple)) *out = &element->simple;
	else if (IsEqualIID(id, &IID_IRawElementProviderFragment)) *out = &element->fragment;
	else if (IsEqualIID(id, &IID_IRawElementProviderFragmentRoot) && element->is_root) *out = &element->root;
	else if (IsEqualIID(id, &IID_IInvokeProvider)) *out = &element->invoke;
	else if (IsEqualIID(id, &IID_IToggleProvider)) *out = &element->toggle;
	else if (IsEqualIID(id, &IID_IValueProvider)) *out = &element->value;
	else if (IsEqualIID(id, &IID_IRangeValueProvider)) *out = &element->range;
	else if (IsEqualIID(id, &IID_ISelectionItemProvider)) *out = &element->selection_item;
	else if (IsEqualIID(id, &IID_IExpandCollapseProvider)) *out = &element->expand;
	if (!*out) return E_NOINTERFACE;
	InterlockedIncrement(&element->references);
	return S_OK;
}

static ULONG release(Element *element) {
	const LONG count = InterlockedDecrement(&element->references);
	if (count) return (ULONG)count;
	Element **link = &elements;
	while (*link && *link != element) link = &(*link)->next;
	if (*link) *link = element->next;
	SDL_free(element);
	return 0;
}

// 每个接口的前三个方法相同。
#define UNKNOWN_METHODS(type, member) \
	static HRESULT STDMETHODCALLTYPE member##_query(type *self, REFIID id, void **out) { return query(FROM(self, member), id, out); } \
	static ULONG STDMETHODCALLTYPE member##_add_ref(type *self) { return (ULONG)InterlockedIncrement(&FROM(self, member)->references); } \
	static ULONG STDMETHODCALLTYPE member##_release(type *self) { return release(FROM(self, member)); }
UNKNOWN_METHODS(IRawElementProviderSimple, simple)
UNKNOWN_METHODS(IRawElementProviderFragment, fragment)
UNKNOWN_METHODS(IRawElementProviderFragmentRoot, root)
UNKNOWN_METHODS(IInvokeProvider, invoke)
UNKNOWN_METHODS(IToggleProvider, toggle)
UNKNOWN_METHODS(IValueProvider, value)
UNKNOWN_METHODS(IRangeValueProvider, range)
UNKNOWN_METHODS(ISelectionItemProvider, selection_item)
UNKNOWN_METHODS(IExpandCollapseProvider, expand)
#define UNKNOWN(member) member##_query, member##_add_ref, member##_release

// MARK: ---属性---
static HRESULT STDMETHODCALLTYPE get_options(IRawElementProviderSimple *self, enum ProviderOptions *out) {
	(void)self;
	*out = ProviderOptions_ServerSideProvider | ProviderOptions_UseComThreading; // 都在主线程调用
	return S_OK;
}

static HRESULT STDMETHODCALLTYPE get_pattern(IRawElementProviderSimple *self, PATTERNID pattern, IUnknown **out) {
	Element *element = FROM(self, simple);
	SystemAccessibilityNode node;
	*out = NULL;
	if (!describe(element, &node)) return UIA_E_ELEMENTNOTAVAILABLE;
	if (pattern == UIA_InvokePatternId && is_invokable(node.role)) *out = (IUnknown *)&element->invoke;
	else if (pattern == UIA_TogglePatternId && is_toggle(node.role)) *out = (IUnknown *)&element->toggle;
	else if (pattern == UIA_ValuePatternId && has_value(&node)) *out = (IUnknown *)&element->value;
	else if (pattern == UIA_RangeValuePatternId && is_range(node.role)) *out = (IUnknown *)&element->range;
	else if (pattern == UIA_SelectionItemPatternId && is_selectable(node.role)) *out = (IUnknown *)&element->selection_item;
	else if (pattern == UIA_ExpandCollapsePatternId && node.role == ACCESSIBILITY_ROLE_DISCLOSURE_TRIANGLE) *out = (IUnknown *)&element->expand;
	if (*out) InterlockedIncrement(&element->references);
	return S_OK;
}

static void set_bool(VARIANT *out, bool value) {
	out->vt = VT_BOOL;
	out->boolVal = value ? VARIANT_TRUE : VARIANT_FALSE;
}

static HRESULT STDMETHODCALLTYPE get_property(IRawElementProviderSimple *self, PROPERTYID property, VARIANT *out) {
	SystemAccessibilityNode node;
	Element *element = FROM(self, simple);
	VariantInit(out);
	if (!describe(element, &node)) return UIA_E_ELEMENTNOTAVAILABLE;
	const char *text = NULL;
	switch (property) {
		case UIA_ControlTypePropertyId:
			out->vt = VT_I4;
			out->lVal = element->is_root ? UIA_PaneControlTypeId : get_control_type(node.role);
			break;
		case UIA_NamePropertyId: text = node.role == ACCESSIBILITY_ROLE_POP_UP_BUTTON || node.role == ACCESSIBILITY_ROLE_RADIO_GROUP || node.role == ACCESSIBILITY_ROLE_TAB_GROUP ? NULL : node.label; break; // 这几种为选中的一项
		case UIA_HelpTextPropertyId: text = node.help && (!node.label || SDL_strcmp(node.help, node.label) != 0) ? node.help : NULL; break;
		case UIA_IsEnabledPropertyId: set_bool(out, node.enabled); break;
		case UIA_IsKeyboardFocusablePropertyId: set_bool(out, node.focusable); break;
		case UIA_HasKeyboardFocusPropertyId: set_bool(out, node.focused); break;
		case UIA_IsPasswordPropertyId: set_bool(out, node.role == ACCESSIBILITY_ROLE_SECURE_TEXT_FIELD); break;
		case UIA_IsControlElementPropertyId:
		case UIA_IsContentElementPropertyId: set_bool(out, true); break;
		case UIA_FrameworkIdPropertyId: text = "OrielUI"; break;
		default: break;
	}
	if (!text) return S_OK;
	out->bstrVal = create_bstr(text);
	if (out->bstrVal) out->vt = VT_BSTR;
	return S_OK;
}

static HRESULT STDMETHODCALLTYPE get_host(IRawElementProviderSimple *self, IRawElementProviderSimple **out) {
	const Element *element = FROM(self, simple);
	*out = NULL;
	return element->is_root ? UiaHostProviderFromHwnd(get_handle(SDL_GetWindowFromID(element->window)), out) : S_OK;
}

// MARK: ---树---
static const void **copy_children(SDL_Window *window, const void *node, int *count) {
	*count = window ? source->get_children(window, node, NULL, 0) : 0;
	const void **nodes = *count ? SDL_malloc((size_t)*count * sizeof *nodes) : NULL;
	*count = nodes ? SDL_min(source->get_children(window, node, nodes, *count), *count) : 0;
	return nodes;
}

static IRawElementProviderFragment *retain_fragment(SDL_Window *window, const void *node) {
	Element *element = get_element(window, node);
	return element ? &element->fragment : NULL;
}

static HRESULT STDMETHODCALLTYPE navigate(IRawElementProviderFragment *self, enum NavigateDirection direction, IRawElementProviderFragment **out) {
	const Element *element = FROM(self, fragment);
	SDL_Window *window = SDL_GetWindowFromID(element->window);
	*out = NULL;
	if (element->dead || !window) return UIA_E_ELEMENTNOTAVAILABLE;
	int count;
	if (direction == NavigateDirection_FirstChild || direction == NavigateDirection_LastChild) {
		const void **children = copy_children(window, element->node, &count);
		if (count) *out = retain_fragment(window, children[direction == NavigateDirection_FirstChild ? 0 : count - 1]);
		SDL_free(children);
		return S_OK;
	}
	if (element->is_root) return S_OK; // 由系统提供
	const void *parent = source->get_parent(element->node);
	if (direction == NavigateDirection_Parent) {
		*out = retain_fragment(window, parent);
		return S_OK;
	}
	const void **siblings = copy_children(window, parent, &count);
	int index = 0;
	while (index < count && siblings[index] != element->node) index++;
	index += direction == NavigateDirection_NextSibling ? 1 : -1;
	if (index >= 0 && index < count) *out = retain_fragment(window, siblings[index]);
	SDL_free(siblings);
	return S_OK;
}

static HRESULT STDMETHODCALLTYPE get_runtime_id(IRawElementProviderFragment *self, SAFEARRAY **out) {
	const Element *element = FROM(self, fragment);
	*out = NULL;
	if (element->is_root) return S_OK;
	const Uint64 pointer = (Uint64)(uintptr_t)element->node;
	const int parts[] = {UiaAppendRuntimeId, (int)(pointer >> 32), (int)(Uint32)pointer};
	*out = SafeArrayCreateVector(VT_I4, 0, 3);
	for (LONG i = 0; *out && i < 3; i++) SafeArrayPutElement(*out, &i, (void *)&parts[i]);
	return *out ? S_OK : E_OUTOFMEMORY;
}

static HRESULT STDMETHODCALLTYPE get_bounds(IRawElementProviderFragment *self, struct UiaRect *out) {
	const Element *element = FROM(self, fragment);
	SystemAccessibilityNode node;
	*out = (struct UiaRect){0};
	if (!describe(element, &node)) return UIA_E_ELEMENTNOTAVAILABLE;
	if (!element->is_root) *out = to_screen(element, node.frame); // 窗口的由系统提供
	return S_OK;
}

static HRESULT STDMETHODCALLTYPE get_embedded(IRawElementProviderFragment *self, SAFEARRAY **out) {
	(void)self;
	*out = NULL;
	return S_OK;
}

static HRESULT STDMETHODCALLTYPE set_focus(IRawElementProviderFragment *self) {
	const Element *element = FROM(self, fragment);
	if (element->dead) return UIA_E_ELEMENTNOTAVAILABLE;
	if (element->node) source->set_focused(element->node);
	return S_OK;
}

static HRESULT STDMETHODCALLTYPE get_root(IRawElementProviderFragment *self, IRawElementProviderFragmentRoot **out) {
	Element *root = get_element(SDL_GetWindowFromID(FROM(self, fragment)->window), NULL);
	*out = root ? &root->root : NULL;
	return root ? S_OK : UIA_E_ELEMENTNOTAVAILABLE;
}

static HRESULT STDMETHODCALLTYPE get_from_point(IRawElementProviderFragmentRoot *self, double x, double y, IRawElementProviderFragment **out) {
	const Element *element = FROM(self, root);
	SDL_Window *window = SDL_GetWindowFromID(element->window);
	*out = NULL;
	if (!window) return UIA_E_ELEMENTNOTAVAILABLE;
	const struct UiaRect unit = to_screen(element, (SDL_FRect){0, 0, 1, 1});
	const void *node = source->hit_test(window, (SDL_FPoint){(float)((x - unit.left) / unit.width), (float)((y - unit.top) / unit.height)});
	*out = retain_fragment(window, node);
	return S_OK;
}

static HRESULT STDMETHODCALLTYPE get_focus(IRawElementProviderFragmentRoot *self, IRawElementProviderFragment **out) {
	SDL_Window *window = SDL_GetWindowFromID(FROM(self, root)->window);
	const void *node = window ? source->get_focused(window) : NULL;
	*out = node ? retain_fragment(window, node) : NULL;
	return S_OK;
}

// MARK: ---操作---
static HRESULT perform(Element *element, SystemAccessibilityAction action) {
	SystemAccessibilityNode node;
	if (!describe(element, &node)) return UIA_E_ELEMENTNOTAVAILABLE;
	if (!node.enabled) return UIA_E_ELEMENTNOTENABLED;
	source->perform(element->node, action);
	return S_OK;
}

static HRESULT STDMETHODCALLTYPE invoke_invoke(IInvokeProvider *self) {
	return perform(FROM(self, invoke), SYSTEM_ACCESSIBILITY_PRESS);
}

static HRESULT STDMETHODCALLTYPE toggle_toggle(IToggleProvider *self) {
	return perform(FROM(self, toggle), SYSTEM_ACCESSIBILITY_PRESS);
}

static HRESULT STDMETHODCALLTYPE toggle_get_state(IToggleProvider *self, enum ToggleState *out) {
	SystemAccessibilityNode node;
	if (!describe(FROM(self, toggle), &node)) return UIA_E_ELEMENTNOTAVAILABLE;
	*out = node.value == 2 ? ToggleState_Indeterminate : node.value == 1 ? ToggleState_On : ToggleState_Off;
	return S_OK;
}

static HRESULT STDMETHODCALLTYPE value_set(IValueProvider *self, LPCWSTR text) {
	const Element *element = FROM(self, value);
	SystemAccessibilityNode node;
	if (!describe(element, &node)) return UIA_E_ELEMENTNOTAVAILABLE;
	if (!node.enabled || node.read_only || !node.has_text) return UIA_E_ELEMENTNOTENABLED;
	char *converted = create_utf8(text);
	if (!converted) return E_OUTOFMEMORY;
	source->set_text(element->node, converted);
	SDL_free(converted);
	return S_OK;
}

static HRESULT STDMETHODCALLTYPE value_get(IValueProvider *self, BSTR *out) {
	SystemAccessibilityNode node;
	*out = NULL;
	if (!describe(FROM(self, value), &node)) return UIA_E_ELEMENTNOTAVAILABLE;
	const char *text = node.role == ACCESSIBILITY_ROLE_POP_UP_BUTTON ? node.label : node.text;
	*out = create_bstr(text ? text : "");
	return S_OK;
}

static HRESULT STDMETHODCALLTYPE value_is_read_only(IValueProvider *self, BOOL *out) {
	SystemAccessibilityNode node;
	if (!describe(FROM(self, value), &node)) return UIA_E_ELEMENTNOTAVAILABLE;
	*out = node.read_only || !node.has_text;
	return S_OK;
}

// 只能一步一步改变。
static HRESULT STDMETHODCALLTYPE range_set(IRangeValueProvider *self, double value) {
	Element *element = FROM(self, range);
	SystemAccessibilityNode node;
	if (!describe(element, &node)) return UIA_E_ELEMENTNOTAVAILABLE;
	return value == node.value ? S_OK : perform(element, value > node.value ? SYSTEM_ACCESSIBILITY_INCREMENT : SYSTEM_ACCESSIBILITY_DECREMENT);
}

#define RANGE_GETTER(name, expression) \
	static HRESULT STDMETHODCALLTYPE name(IRangeValueProvider *self, double *out) { \
		SystemAccessibilityNode node; \
		if (!describe(FROM(self, range), &node)) return UIA_E_ELEMENTNOTAVAILABLE; \
		*out = expression; \
		return S_OK; \
	}
RANGE_GETTER(range_get, node.value)
RANGE_GETTER(range_get_maximum, node.max_value)
RANGE_GETTER(range_get_minimum, node.min_value)
RANGE_GETTER(range_get_change, (node.max_value - node.min_value) / 10)

static HRESULT STDMETHODCALLTYPE range_is_read_only(IRangeValueProvider *self, BOOL *out) {
	SystemAccessibilityNode node;
	if (!describe(FROM(self, range), &node)) return UIA_E_ELEMENTNOTAVAILABLE;
	*out = node.role == ACCESSIBILITY_ROLE_PROGRESS_INDICATOR || !node.enabled;
	return S_OK;
}

static HRESULT STDMETHODCALLTYPE item_select(ISelectionItemProvider *self) {
	return perform(FROM(self, selection_item), SYSTEM_ACCESSIBILITY_PRESS);
}

static HRESULT STDMETHODCALLTYPE item_unsupported(ISelectionItemProvider *self) {
	(void)self;
	return UIA_E_INVALIDOPERATION;
}

static HRESULT STDMETHODCALLTYPE item_is_selected(ISelectionItemProvider *self, BOOL *out) {
	SystemAccessibilityNode node;
	if (!describe(FROM(self, selection_item), &node)) return UIA_E_ELEMENTNOTAVAILABLE;
	*out = node.selected || (node.role == ACCESSIBILITY_ROLE_RADIO_BUTTON && node.value);
	return S_OK;
}

static HRESULT STDMETHODCALLTYPE item_get_container(ISelectionItemProvider *self, IRawElementProviderSimple **out) {
	const Element *element = FROM(self, selection_item);
	SDL_Window *window = SDL_GetWindowFromID(element->window);
	*out = NULL;
	if (element->dead || !window) return UIA_E_ELEMENTNOTAVAILABLE;
	Element *parent = get_element(window, source->get_parent(element->node));
	*out = parent ? &parent->simple : NULL;
	return S_OK;
}

static HRESULT change_expanded(IExpandCollapseProvider *self, bool expanded) {
	Element *element = FROM(self, expand);
	SystemAccessibilityNode node;
	if (!describe(element, &node)) return UIA_E_ELEMENTNOTAVAILABLE;
	return (node.value != 0) == expanded ? S_OK : perform(element, SYSTEM_ACCESSIBILITY_PRESS);
}

static HRESULT STDMETHODCALLTYPE expand_expand(IExpandCollapseProvider *self) {
	return change_expanded(self, true);
}

static HRESULT STDMETHODCALLTYPE expand_collapse(IExpandCollapseProvider *self) {
	return change_expanded(self, false);
}

static HRESULT STDMETHODCALLTYPE expand_get_state(IExpandCollapseProvider *self, enum ExpandCollapseState *out) {
	SystemAccessibilityNode node;
	if (!describe(FROM(self, expand), &node)) return UIA_E_ELEMENTNOTAVAILABLE;
	*out = node.value ? ExpandCollapseState_Expanded : ExpandCollapseState_Collapsed;
	return S_OK;
}

// MARK: ---元素---
static const IRawElementProviderSimpleVtbl simple_table = {UNKNOWN(simple), get_options, get_pattern, get_property, get_host};
static const IRawElementProviderFragmentVtbl fragment_table = {UNKNOWN(fragment), navigate, get_runtime_id, get_bounds, get_embedded, set_focus, get_root};
static const IRawElementProviderFragmentRootVtbl root_table = {UNKNOWN(root), get_from_point, get_focus};
static const IInvokeProviderVtbl invoke_table = {UNKNOWN(invoke), invoke_invoke};
static const IToggleProviderVtbl toggle_table = {UNKNOWN(toggle), toggle_toggle, toggle_get_state};
static const IValueProviderVtbl value_table = {UNKNOWN(value), value_set, value_get, value_is_read_only};
static const IRangeValueProviderVtbl range_table = {UNKNOWN(range), range_set, range_get, range_is_read_only, range_get_maximum, range_get_minimum, range_get_change, range_get_change};
static const ISelectionItemProviderVtbl selection_item_table = {UNKNOWN(selection_item), item_select, item_unsupported, item_unsupported, item_is_selected, item_get_container};
static const IExpandCollapseProviderVtbl expand_table = {UNKNOWN(expand), expand_expand, expand_collapse, expand_get_state};

// 返回一份引用。还在使用的同一个元素共用一个对象。
static Element *get_element(SDL_Window *window, const void *node) {
	const SDL_WindowID id = SDL_GetWindowID(window);
	for (Element *element = elements; element; element = element->next) {
		if (element->window != id || element->node != node || element->dead) continue;
		InterlockedIncrement(&element->references);
		return element;
	}
	Element *element = window ? SDL_calloc(1, sizeof *element) : NULL;
	if (!element) return NULL;
	element->simple.lpVtbl = (IRawElementProviderSimpleVtbl *)&simple_table;
	element->fragment.lpVtbl = (IRawElementProviderFragmentVtbl *)&fragment_table;
	element->root.lpVtbl = (IRawElementProviderFragmentRootVtbl *)&root_table;
	element->invoke.lpVtbl = (IInvokeProviderVtbl *)&invoke_table;
	element->toggle.lpVtbl = (IToggleProviderVtbl *)&toggle_table;
	element->value.lpVtbl = (IValueProviderVtbl *)&value_table;
	element->range.lpVtbl = (IRangeValueProviderVtbl *)&range_table;
	element->selection_item.lpVtbl = (ISelectionItemProviderVtbl *)&selection_item_table;
	element->expand.lpVtbl = (IExpandCollapseProviderVtbl *)&expand_table;
	element->references = 1;
	element->window = id;
	element->node = node;
	element->is_root = !node;
	element->next = elements;
	elements = element;
	return element;
}

// MARK: ---窗口---
static LRESULT CALLBACK handle_message(HWND window, UINT message, WPARAM wparam, LPARAM lparam) {
	const WNDPROC original = (WNDPROC)GetPropW(window, original_property);
	if (message == WM_GETOBJECT && (LONG)lparam == UiaRootObjectId) {
		SDL_Window *handle = NULL;
		SDL_Window **windows = SDL_GetWindows(NULL);
		for (int i = 0; windows && windows[i] && !handle; i++) if (get_handle(windows[i]) == window) handle = windows[i];
		SDL_free(windows);
		Element *root = handle ? get_element(handle, NULL) : NULL;
		if (root) {
			active = true;
			const LRESULT result = UiaReturnRawElementProvider(window, wparam, lparam, &root->simple);
			release(root);
			return result;
		}
	}
	if (message == WM_NCDESTROY) {
		UiaReturnRawElementProvider(window, 0, 0, NULL); // 系统不再使用这个窗口的元素
		RemovePropW(window, original_property);
		SetWindowLongPtrW(window, GWLP_WNDPROC, (LONG_PTR)original);
	}
	return CallWindowProcW(original, window, message, wparam, lparam);
}

void system_accessibility_attach(SDL_Window *window, const SystemAccessibilitySource *provider) {
	const HWND handle = get_handle(window);
	source = provider;
	if (!handle || GetPropW(handle, original_property)) return;
	static bool initialized;
	if (!initialized) CoInitializeEx(NULL, COINIT_APARTMENTTHREADED); // 系统的调用由消息循环转到主线程
	initialized = true;
	const WNDPROC original = (WNDPROC)GetWindowLongPtrW(handle, GWLP_WNDPROC);
	SetPropW(handle, original_property, (HANDLE)original);
	SetWindowLongPtrW(handle, GWLP_WNDPROC, (LONG_PTR)handle_message);
}

bool system_accessibility_is_active(void) {
	return active && UiaClientsAreListening();
}

void system_accessibility_notify(SDL_Window *window, const void *node, SystemAccessibilityChange change) {
	Element *element = get_element(window, node);
	SystemAccessibilityNode values;
	if (!element) return;
	describe(element, &values);
	VARIANT old, value;
	VariantInit(&old);
	VariantInit(&value);
	switch (change) {
		case SYSTEM_ACCESSIBILITY_FOCUS: UiaRaiseAutomationEvent(&element->simple, UIA_AutomationFocusChangedEventId); break;
		case SYSTEM_ACCESSIBILITY_VALUE:
			if (values.has_text) {
				value.bstrVal = create_bstr(values.text);
				value.vt = value.bstrVal ? VT_BSTR : VT_EMPTY;
				UiaRaiseAutomationPropertyChangedEvent(&element->simple, UIA_ValueValuePropertyId, old, value);
			} else if (is_toggle(values.role)) {
				value.vt = VT_I4;
				value.lVal = values.value == 1 ? ToggleState_On : values.value == 2 ? ToggleState_Indeterminate : ToggleState_Off;
				UiaRaiseAutomationPropertyChangedEvent(&element->simple, UIA_ToggleToggleStatePropertyId, old, value);
			} else if (is_range(values.role)) {
				value.vt = VT_R8;
				value.dblVal = values.value;
				UiaRaiseAutomationPropertyChangedEvent(&element->simple, UIA_RangeValueValuePropertyId, old, value);
			}
			VariantClear(&value);
			break;
		case SYSTEM_ACCESSIBILITY_SELECTION: break; // 没有提供文字的范围
		case SYSTEM_ACCESSIBILITY_LAYOUT: UiaRaiseStructureChangedEvent(&element->simple, StructureChangeType_ChildrenInvalidated, NULL, 0); break;
	}
	release(element);
}

void system_accessibility_forget(const void *node) {
	for (Element *element = elements; element; element = element->next) if (element->node == node && node) element->dead = true;
}
