#include "ViewInternal.h"

// 视图进入窗口、隐藏、改变外观，以及窗口激活时，调用 ViewClass 中的方法。
// 这些状态由自己和外层的属性共同决定，属性可以直接修改，所以每次更新时与上次告诉过视图的状态比较。

enum {
	IN_WINDOW = 1,
	HIDDEN = 2,
	LIGHT = 4, DARK = 8, // 都没有时还不知道
	KEY = 16,            // 窗口正在接收键盘
	REMOVED = 32         // 在 removed 中
};

// 依次处理的变化。顺序与 AppKit 相同：先隐藏和外观，再进入窗口。离开时先失去键盘。
typedef struct Step {
	Uint8 bits;
	bool only_clears; // 只处理不再有 bits 的
	bool inner_first; // 子视图先调用
} Step;
static const Step steps[] = {{HIDDEN, false, false}, {LIGHT | DARK, false, false}, {KEY, true, false}, {IN_WINDOW, false, true}, {KEY, false, false}};

// 正在处理的最外层的视图，销毁后为 NULL。回调中销毁其他视图时会嵌套。
typedef struct Scope {
	View *view;
	struct Scope *outer;
} Scope;
static Scope *scopes;
static View *removed; // 从窗口中移除，还没有告诉它们

static bool has_methods(const View *view) {
	const ViewClass *view_class = view_get_class(view);
	return view_class->did_move_to_window || view_class->did_hide || view_class->did_unhide || view_class->did_change_effective_appearance ||
		view_class->window_did_become_key || view_class->window_did_resign_key;
}

static bool any_has_methods(const View *view) {
	bool found = has_methods(view);
	for (const View *child = view->first_child; child && !found; child = child->next_sibling) found = any_has_methods(child);
	return found;
}

// 现在的状态，outer 为父视图的。
static Uint8 get_state(const View *view, Uint8 outer) {
	Uint8 state = outer & (Uint8)~REMOVED;
	if (view->hidden || view->omitted) state |= HIDDEN;
	if (view->appearance == APPEARANCE_INHERIT) return state;
	return (Uint8)((state & ~(LIGHT | DARK)) | (view->appearance == APPEARANCE_DARK ? DARK : LIGHT));
}

// 返回是否有需要告诉的变化。没有这些方法的视图直接记下。
static bool compare(View *view, Uint8 outer) {
	Uint8 state = get_state(view, outer), known = view->internal.state & (Uint8)~REMOVED;
	bool changed = known != state && has_methods(view);
	if (!changed) view->internal.state = (Uint8)(state | (view->internal.state & REMOVED));
	for (View *child = view->first_child; child; child = child->next_sibling) changed |= compare(child, state);
	return changed;
}

static View *find_change(View *view, Uint8 outer, const Step *step, Uint8 *state) {
	Uint8 now = get_state(view, outer);
	bool changed = (now ^ view->internal.state) & step->bits && !(step->only_clears && now & step->bits);
	View *found = changed && !step->inner_first ? view : NULL;
	for (View *child = view->first_child; child && !found; child = child->next_sibling) found = find_change(child, now, step, state);
	if (!found && changed) found = view;
	if (found == view) *state = now;
	return found;
}

static void notify(View *view, Uint8 bits, Uint8 state) {
	const ViewClass *view_class = view_get_class(view);
	void (SDLCALL *method)(View *view) = view_class->did_change_effective_appearance;
	if (bits == HIDDEN) method = state & HIDDEN ? view_class->did_hide : view_class->did_unhide;
	else if (bits == IN_WINDOW) method = view_class->did_move_to_window;
	else if (bits == KEY) method = state & KEY ? view_class->window_did_become_key : view_class->window_did_resign_key;
	view->internal.state = (Uint8)((view->internal.state & ~bits) | (state & bits));
	if (!method) return;
	view_set_needs_display(view);
	method(view);
}

// 返回 view 是否仍然存在。回调中可能增删视图，所以每次从头查找，新添加的也按相同的顺序。
static bool update(View *view, Uint8 outer) {
	if (!compare(view, outer)) return true;
	Scope scope = {view, scopes};
	scopes = &scope;
	for (size_t i = 0; scope.view && i < SDL_arraysize(steps);) {
		Uint8 state;
		View *changed = find_change(view, outer, &steps[i], &state);
		if (changed) notify(changed, steps[i].bits, state);
		i = changed ? 0 : i + 1;
	}
	scopes = scope.outer;
	return scope.view != NULL;
}

// 已经离开窗口的视图，外观保持不变。
static Uint8 get_outer_state(const View *view) {
	return (Uint8)((view->internal.state & (LIGHT | DARK)) | (view->parent ? view->parent->internal.state & HIDDEN : 0));
}

static Uint8 get_window_state(View *root) {
	SDL_Window *window = view_get_window(root);
	Uint8 state = view_is_dark(root) ? DARK : LIGHT;
	if (window) state |= IN_WINDOW;
	if (window && SDL_GetWindowFlags(window) & SDL_WINDOW_INPUT_FOCUS) state |= KEY;
	return state;
}

static void clear_window(View *view) {
	view->internal.state &= (Uint8)~IN_WINDOW;
	for (View *child = view->first_child; child; child = child->next_sibling) clear_window(child);
}

static void unlist(View *view) {
	if (!(view->internal.state & REMOVED)) return;
	View **link = &removed;
	while (*link && *link != view) link = &(*link)->internal.next_removed;
	if (*link) *link = view->internal.next_removed;
	view->internal.next_removed = NULL;
	view->internal.state &= (Uint8)~REMOVED;
}

void view_note_removed(View *view) {
	// 没有这些方法的视图不需要记住，之后可以不销毁就释放内存。
	if (!(view->internal.state & IN_WINDOW) || view->internal.state & REMOVED || !any_has_methods(view)) return;
	view->internal.state |= REMOVED;
	view->internal.next_removed = removed;
	removed = view;
}

bool view_needs_state_update(View *root) {
	return removed || compare(root, get_window_state(root));
}

bool view_update_states(View *root) {
	Scope scope = {root, scopes};
	scopes = &scope;
	while (removed) {
		View *view = removed;
		unlist(view);
		if (view_get_window(view)) clear_window(view); // 换了父视图，由所在的窗口重新告诉它们
		else update(view, get_outer_state(view));
	}
	scopes = scope.outer;
	return scope.view && update(root, get_window_state(root));
}

void view_leave_window(View *view) {
	unlist(view);
	if (view->internal.state & IN_WINDOW) update(view, get_outer_state(view));
}

void view_forget_states(View *view) {
	unlist(view);
	for (Scope *scope = scopes; scope; scope = scope->outer) {
		if (scope->view == view) scope->view = NULL;
	}
}
