#include "Dragging.h"
#include "Graphics/Renderer.h"
#include "ImageDraw.h"
#include "ViewInternal.h"

// 在窗口中拖动时由我们自己处理，主循环照常运行，各个系统相同。拖出窗口后交给系统，
// 这时主循环停在 SDL_PumpEvents 中，直到松开，所以在系统的回调中更新和绘制。

// 以下数值来自 AppKit 的 NSDragDestination 和 NSMorphingDragImageController。
#define PERIODIC_INTERVAL SDL_MS_TO_NS(50)
#define AUTOSCROLL_DELAY 0.4
#define SLIDE_BACK_TIME SDL_MS_TO_NS(150)

typedef enum DragKind {
	DRAG_NONE,
	DRAG_LOCAL,   // 在自己的窗口中拖动
	DRAG_SYSTEM,  // 从自己的窗口拖出后，由系统处理
	DRAG_EXTERNAL // 来自其他应用
} DragKind;

static struct {
	DragKind kind;
	const View *root;
	SDL_WindowID window;
	View *source, *target;   // 视图销毁时清空
	DraggingSource rules;
	DraggingItem *items;     // 复制的一份，frame 换算到窗口中的位置
	int item_count;
	bool contents_known;     // 可以交给接收的一方
	DragTypes types;
	SDL_FPoint start, location;
	DragOperation allowed, operation; // 来源允许的操作，target 接受的操作
	Uint64 edge_time, scroll_time;    // 开始停在边缘的时间，上次滚动的时间
	Uint64 update_time;               // 上次询问 target 的时间
	double held;                      // 已经滚动了多久
	bool stays_inside;                // 系统不支持拖出窗口
	SDL_FRect *landing;               // 松开后预览图滑到哪里，没有时为 NULL
} drag;

// 松开之后，预览图滑回原来的位置，或者滑到放下的地方。
static struct {
	const View *root;
	View *source, *target;
	DraggingSource rules;
	DraggingItem *items; // frame 为开始滑动的位置
	SDL_FRect *frames;   // 滑到哪里
	int item_count;
	DragOperation operation;
	DragTypes types;
	SDL_FPoint location;
	Uint64 start; // 0 表示还没有开始
	float progress;
} returning;

// MARK: ---内容---
static void free_items(DraggingItem *items, int count) {
	for (int i = 0; i < count; i++) {
		SDL_free((char *)items[i].text);
		SDL_free((char *)items[i].url);
		SDL_free((char *)items[i].file);
		SDL_DestroySurface(items[i].image);
	}
	SDL_free(items);
}

static const char *copy_string(const char *text) {
	return text ? SDL_strdup(text) : NULL;
}

static bool add_item(const DraggingItem *item) {
	DraggingItem *items = SDL_realloc(drag.items, (size_t)(drag.item_count + 1) * sizeof *items);
	if (!items) return false;
	drag.items = items;
	DraggingItem *copy = &items[drag.item_count++];
	*copy = (DraggingItem){.text = copy_string(item->text), .url = copy_string(item->url), .file = copy_string(item->file), .image = item->image, .frame = item->frame};
	if (copy->image) copy->image->refcount++;
	return true;
}

static DragTypes get_types(const DraggingItem *items, int count) {
	DragTypes types = 0;
	for (int i = 0; i < count; i++) {
		if (items[i].text) types |= DRAG_TYPE_TEXT;
		if (items[i].url) types |= DRAG_TYPE_URL;
		if (items[i].file) types |= DRAG_TYPE_FILE;
	}
	return types ? types : DRAG_TYPE_PRIVATE;
}

static void clear_drag(void) {
	free_items(drag.items, drag.item_count);
	SDL_free(drag.landing);
	SDL_zero(drag);
}

// MARK: ---接收---
SDL_FPoint dragging_info_get_location(const DraggingInfo *info, const View *view) {
	return view_convert_from_root(view, info->location);
}

static DraggingInfo get_info(void) {
	return (DraggingInfo){
		.location = drag.location, .source_operations = drag.allowed, .types = drag.types, .source = drag.source,
		.items = drag.contents_known ? drag.items : NULL, .item_count = drag.contents_known ? drag.item_count : 0
	};
}

static const DraggingDestination *get_destination(const View *view) {
	return view->responder ? view->responder->dragging_destination : NULL;
}

static bool accepts(const View *view, const DraggingInfo *info) {
	const DraggingDestination *destination = get_destination(view);
	return destination && (destination->accepts ? destination->accepts(view, info) : destination->types & info->types);
}

static View *find_target(const View *root) {
	DraggingInfo info = get_info();
	View *view = view_hit_test((View *)root, drag.location);
	while (view && !accepts(view, &info)) view = view->parent;
	return view;
}

static void leave_target(void) {
	View *target = drag.target;
	drag.target = NULL;
	drag.operation = DRAG_OPERATION_NONE;
	if (!target || !get_destination(target)->exited) return;
	DraggingInfo info = get_info();
	get_destination(target)->exited(target, &info);
	view_set_needs_display(target);
}

// 找到指针下面的视图，询问它是否接受。
static void update_target(void) {
	View *target = drag.root ? find_target(drag.root) : NULL;
	bool entered = target != drag.target;
	if (entered) {
		leave_target();
		target = drag.root ? find_target(drag.root) : NULL; // 回调中可能已经改变
	}
	if (!target) return;
	const DraggingDestination *destination = get_destination(target);
	DragOperation (SDLCALL *method)(View *view, const DraggingInfo *info) = entered ? destination->entered : destination->updated;
	drag.target = target;
	if (entered && !method) method = destination->updated;
	if (!method) {
		drag.operation &= drag.allowed;
		return;
	}
	DraggingInfo info = get_info();
	if (entered) view_set_needs_display(target);
	DragOperation operation = method(target, &info);
	drag.operation = drag.target ? operation & drag.allowed : DRAG_OPERATION_NONE; // 回调中可能销毁了 target
}

// 松开，返回完成的操作。
static DragOperation perform_drop(void) {
	update_target();
	DragOperation operation = drag.operation;
	if (operation && drag.target) {
		View *target = drag.target;
		DraggingInfo info = get_info();
		bool (SDLCALL *perform)(View *view, const DraggingInfo *info) = get_destination(target)->perform;
		view_set_needs_display(target);
		if (!perform || !perform(target, &info)) operation = DRAG_OPERATION_NONE;
	} else {
		operation = DRAG_OPERATION_NONE;
	}
	if (!operation || drag.kind != DRAG_LOCAL) {
		SDL_free(drag.landing);
		drag.landing = NULL;
	}
	if (drag.landing) return operation; // 滑到之后才结束，见 end_session
	View *target = drag.target;
	if (target && get_destination(target)->ended) {
		DraggingInfo info = get_info();
		get_destination(target)->ended(target, &info);
	}
	drag.target = NULL;
	return operation;
}

void dragging_animate_to(const SDL_FRect *frames, int count) {
	if (drag.kind != DRAG_LOCAL || count != drag.item_count) return;
	SDL_free(drag.landing);
	drag.landing = SDL_malloc((size_t)count * sizeof *frames);
	if (drag.landing) SDL_memcpy(drag.landing, frames, (size_t)count * sizeof *frames);
}

static bool has_destination(const View *view, const DraggingInfo *info) {
	const DraggingDestination *destination = get_destination(view);
	bool found = destination && (!destination->accepts || destination->accepts(view, info));
	for (const View *child = view->first_child; child && !found; child = child->next_sibling) found = has_destination(child, info);
	return found;
}

// MARK: ---来源---
// 与系统相同，按住的键限制允许的操作。
static DragOperation filter_operations(DragOperation operations) {
	if (drag.rules.ignores_modifier_keys) return operations;
	SDL_Keymod keys = SDL_GetModState();
#ifdef SDL_PLATFORM_APPLE
	if (keys & SDL_KMOD_ALT) return operations & DRAG_OPERATION_COPY;
	if (keys & SDL_KMOD_CTRL) return operations & DRAG_OPERATION_LINK;
	if (keys & SDL_KMOD_GUI) return operations & DRAG_OPERATION_GENERIC;
#else
	if (keys & SDL_KMOD_CTRL && keys & SDL_KMOD_SHIFT) return operations & DRAG_OPERATION_LINK;
	if (keys & SDL_KMOD_CTRL) return operations & DRAG_OPERATION_COPY;
	if (keys & SDL_KMOD_SHIFT) return operations & DRAG_OPERATION_MOVE;
#endif
	return operations;
}

static SDL_FPoint get_offset(void) {
	return (SDL_FPoint){drag.location.x - drag.start.x, drag.location.y - drag.start.y};
}

static void end_returning(void) {
	View *target = returning.target;
	DraggingInfo info = {.location = returning.location, .source_operations = returning.operation, .types = returning.types, .source = returning.source};
	returning.target = NULL;
	if (target && get_destination(target)->ended) {
		view_set_needs_display(target);
		get_destination(target)->ended(target, &info); // 可能销毁 source
	}
	View *source = returning.source;
	void (SDLCALL *ended)(View *view, SDL_FPoint location, DragOperation operation) = returning.rules.ended;
	DragOperation operation = returning.operation;
	free_items(returning.items, returning.item_count);
	SDL_free(returning.frames);
	SDL_zero(returning);
	if (!source) return;
	view_set_needs_display(source);
	if (ended) ended(source, info.location, operation);
}

// 取消时预览图先滑回原来的位置，放下时滑到 landing，再告诉双方。slides 为假时已经由系统移动过。
static void end_session(DragOperation operation, bool slides) {
	View *source = drag.source;
	DraggingSource rules = drag.rules;
	SDL_FPoint location = drag.location, offset = get_offset();
	SDL_FRect *frames = slides && drag.root ? drag.landing : NULL;
	if (slides && drag.root && !frames && !operation) {
		frames = SDL_malloc((size_t)drag.item_count * sizeof *frames);
		for (int i = 0; frames && i < drag.item_count; i++) frames[i] = drag.items[i].frame;
	}
	if (frames) {
		returning.root = drag.root;
		returning.source = source;
		returning.target = drag.landing ? drag.target : NULL;
		returning.rules = rules;
		returning.items = drag.items;
		returning.item_count = drag.item_count;
		returning.frames = frames;
		returning.operation = operation;
		returning.types = drag.types;
		returning.location = location;
		for (int i = 0; i < drag.item_count; i++) {
			returning.items[i].frame.x += offset.x;
			returning.items[i].frame.y += offset.y;
		}
		drag.items = NULL;
		drag.item_count = 0;
		drag.landing = NULL;
		clear_drag();
		view_set_needs_display(source);
		return;
	}
	clear_drag();
	view_set_needs_display(source);
	if (source && rules.ended) rules.ended(source, location, operation);
}

SDL_Surface *view_create_dragging_image(View *view) {
	Touch touch;
	SDL_FPoint start;
	SDL_WindowID window;
	const View *root;
	Renderer *renderer = view && view_get_touch(&touch, &start, &root, &window) ? renderer_find(SDL_GetWindowFromID(window)) : NULL;
	return renderer ? view_cache_display(view, renderer, 0) : NULL;
}

bool view_begin_dragging_session(View *view, const DraggingItem *items, int count, const DraggingSource *source) {
	Touch touch;
	SDL_FPoint start;
	SDL_WindowID window;
	const View *root;
	if (!view || !items || count <= 0 || !source) return SDL_SetError("Missing view, items or source");
	const View *top = view;
	while (top->parent) top = top->parent;
	// 按下之后窗口的内容可能已经整个换掉，root 只用来比较。
	if (drag.kind != DRAG_NONE || !view_get_touch(&touch, &start, &root, &window) || top != root) return SDL_SetError("Dragging must begin while the mouse button is down");
	if (returning.root) end_returning();
	Renderer *renderer = renderer_find(SDL_GetWindowFromID(window));
	for (int i = 0; i < count; i++) {
		DraggingItem item = items[i];
		SDL_Surface *created = NULL;
		bool shown = item.frame.w >= 0;
		if (item.frame.w <= 0) item.frame = (SDL_FRect){view->x, view->y, view->width, view->height};
		// 之后 view 可能改变样子，所以现在就画好。
		if (!item.image && shown && renderer) item.image = created = view_cache_display_in_rect(view, item.frame, renderer, 0);
		SDL_FPoint origin = view_convert_to_root(view, (SDL_FPoint){item.frame.x, item.frame.y});
		SDL_FPoint right = view_convert_to_root(view, (SDL_FPoint){item.frame.x + item.frame.w, item.frame.y});
		SDL_FPoint bottom = view_convert_to_root(view, (SDL_FPoint){item.frame.x, item.frame.y + item.frame.h});
		float width = SDL_sqrtf((right.x - origin.x) * (right.x - origin.x) + (right.y - origin.y) * (right.y - origin.y));
		float height = SDL_sqrtf((bottom.x - origin.x) * (bottom.x - origin.x) + (bottom.y - origin.y) * (bottom.y - origin.y));
		if (SDL_fabsf(width - item.frame.w) > 0.01f) item.frame.w = width; // 放大之后显示得更大，换算的误差不算
		if (SDL_fabsf(height - item.frame.h) > 0.01f) item.frame.h = height;
		item.frame.x = origin.x;
		item.frame.y = origin.y;
		bool added = add_item(&item);
		SDL_DestroySurface(created);
		if (!added) {
			clear_drag();
			return false;
		}
	}
	drag.kind = DRAG_LOCAL;
	drag.root = root;
	drag.window = window;
	drag.source = view;
	drag.rules = *source;
	drag.contents_known = true;
	drag.types = get_types(drag.items, drag.item_count);
	drag.start = start;
	drag.location = touch.location;
	view_cancel_touch(); // 之后的移动和松开由这里处理，可能销毁 view
	if (!drag.root) return true;
	drag.allowed = filter_operations(drag.rules.within_application);
	update_target();
	view_set_needs_display(view);
	return true;
}

// 拖出窗口，交给系统。
static bool hand_over(void) {
	const View *root = drag.root;
	SDL_FPoint point = drag.location;
	bool inside = point.x >= root->x && point.y >= root->y && point.x < root->x + root->width && point.y < root->y + root->height;
	if (inside || drag.stays_inside || !drag.rules.outside_application) return false;
	leave_target();
	SDL_Window *window = SDL_GetWindowFromID(drag.window);
	SDL_FPoint offset = get_offset();
	for (int i = 0; i < drag.item_count; i++) {
		drag.items[i].frame.x += offset.x;
		drag.items[i].frame.y += offset.y;
	}
	bool begun = window && system_drag_begin(window, drag.items, drag.item_count, point, drag.rules.within_application, drag.rules.outside_application, drag.rules.ignores_modifier_keys);
	if (begun) {
		drag.kind = DRAG_SYSTEM; // 预览图改由系统显示
		view_set_needs_display(drag.source);
		return true;
	}
	for (int i = 0; i < drag.item_count; i++) {
		drag.items[i].frame.x -= offset.x;
		drag.items[i].frame.y -= offset.y;
	}
	drag.stays_inside = true;
	return false;
}

// MARK: ---由 ViewEvent.c 调用---
bool view_is_dragging(void) {
	return drag.kind == DRAG_LOCAL || drag.kind == DRAG_SYSTEM;
}

DragOperation view_get_dragging_operation(void) {
	return drag.operation;
}

void view_move_dragging(SDL_FPoint location) {
	if (drag.kind != DRAG_LOCAL) return;
	drag.location = location;
	view_set_needs_display(NULL);
	if (hand_over()) return;
	drag.allowed = filter_operations(drag.rules.within_application);
	update_target();
}

void view_end_dragging(bool cancelled) {
	if (drag.kind != DRAG_LOCAL) return;
	if (cancelled) leave_target();
	DragOperation operation = cancelled ? DRAG_OPERATION_NONE : perform_drop();
	end_session(operation, true);
}

void view_forget_dragging(const View *view) {
	if (drag.source == view) drag.source = NULL;
	if (drag.target == view) drag.target = NULL;
	if (returning.source == view) returning.source = NULL;
	if (returning.target == view) returning.target = NULL;
	if (returning.root == view) {
		free_items(returning.items, returning.item_count);
		SDL_free(returning.frames);
		SDL_zero(returning);
	}
	if (drag.root != view) return;
	if (drag.kind == DRAG_SYSTEM) drag.root = NULL; // 等系统结束
	else clear_drag();
}

// 其他应用的内容进入窗口。
static void enter_external(const View *root, SDL_WindowID window, DragTypes types, DragOperation allowed) {
	if (drag.kind != DRAG_EXTERNAL || drag.root != root) {
		if (drag.kind == DRAG_EXTERNAL) leave_target();
		clear_drag();
		drag.kind = DRAG_EXTERNAL;
		drag.root = root;
		drag.window = window;
	}
	drag.types = types;
	drag.allowed = allowed;
}

void view_handle_drop(View *root, const SDL_DropEvent *event, SDL_FPoint location) {
	if (view_is_dragging()) return;
	const DragTypes unknown = DRAG_TYPE_TEXT | DRAG_TYPE_FILE; // 松开之前不知道内容
	const DragOperation allowed = DRAG_OPERATION_COPY | DRAG_OPERATION_GENERIC;
	if (event->type == SDL_EVENT_DROP_POSITION) {
		enter_external(root, event->windowID, drag.kind == DRAG_EXTERNAL && drag.item_count ? drag.types : unknown, allowed);
		drag.location = location;
		update_target();
	} else if (event->type == SDL_EVENT_DROP_FILE || event->type == SDL_EVENT_DROP_TEXT) {
		if (drag.kind != DRAG_EXTERNAL) {
			enter_external(root, event->windowID, unknown, allowed);
			drag.location = location;
		}
		bool is_file = event->type == SDL_EVENT_DROP_FILE;
		DraggingItem *last = drag.item_count ? &drag.items[drag.item_count - 1] : NULL;
		char *joined = NULL;
		if (!is_file && last && last->text && SDL_asprintf(&joined, "%s\n%s", last->text, event->data) >= 0) { // SDL 把文字分成了几行
			SDL_free((char *)last->text);
			last->text = joined;
		} else {
			add_item(&(DraggingItem){.file = is_file ? event->data : NULL, .text = is_file ? NULL : event->data});
		}
	} else if (event->type == SDL_EVENT_DROP_COMPLETE && drag.kind == DRAG_EXTERNAL) {
		if (drag.item_count) {
			drag.types = get_types(drag.items, drag.item_count);
			drag.contents_known = true;
			perform_drop();
		} else {
			leave_target();
		}
		clear_drag();
	}
}

// MARK: ---系统的拖动---
// 主循环没有运行时更新和绘制。
static void refresh_window(SDL_Window *window, View *root) {
	Renderer *renderer = renderer_find(window);
	if (!renderer) return;
	Uint64 next;
	bool changed = view_update(root, SDL_GetTicksNS(), &next);
	changed |= view_layout_if_needed(root);
	if (!changed || view_draw(root, renderer)) return;
	view_layout(root); // 应用只用自己的变量记录需要布局，现在还没有机会执行
	if (!view_draw(root, renderer)) SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "Draw while dragging: %s", SDL_GetError());
}

// 主循环可能正在休眠，发送一个空事件让它醒来绘制。
static void wake_main_loop(SDL_Window *window) {
	static Uint32 type;
	if (!type) type = SDL_RegisterEvents(1);
	if (!SDL_HasEvent(type)) SDL_PushEvent(&(SDL_Event){.user = {.type = type, .windowID = SDL_GetWindowID(window)}});
}

static DragOperation handle_system_drag(SDL_Window *window, const SystemDragEvent *event) {
	View *root = view_find_window_root(SDL_GetWindowID(window));
	bool ours = drag.kind == DRAG_SYSTEM && event->local;
	if (event->phase == SYSTEM_DRAG_ENDED) {
		if (!ours) return DRAG_OPERATION_NONE;
		leave_target();
		drag.location = event->location;
		end_session(event->operation, false); // 系统已经把预览图移回去
		wake_main_loop(window);
		return DRAG_OPERATION_NONE;
	}
	if (!root) return SYSTEM_DRAG_IGNORED;
	DragOperation operation = DRAG_OPERATION_NONE;
	if (event->phase == SYSTEM_DRAG_EXITED) {
		leave_target();
		if (!ours) clear_drag();
	} else if (event->phase != SYSTEM_DRAG_TICK) {
		if (!ours && !has_destination(root, &(DraggingInfo){.types = event->types, .source_operations = event->operation})) return SYSTEM_DRAG_IGNORED;
		if (ours) drag.allowed = event->operation;
		else enter_external(root, SDL_GetWindowID(window), event->types, event->operation);
		drag.root = root;
		drag.location = event->location;
		if (event->phase == SYSTEM_DRAG_PERFORM) {
			for (int i = 0; !ours && i < event->item_count; i++) add_item(&event->items[i]);
			drag.contents_known = true;
			operation = perform_drop();
			if (!ours) clear_drag();
		} else {
			update_target();
			operation = drag.operation;
		}
	}
	if (ours) refresh_window(window, root);
	else wake_main_loop(window);
	return operation;
}

void view_attach_dragging(SDL_Window *window) {
	system_drag_attach(window, handle_system_drag);
}

// MARK: ---每一帧---
// 停在边缘时滚动，返回是否正在滚动。
static bool autoscroll(Uint64 now) {
	View *view = drag.target ? view_hit_test((View *)drag.root, drag.location) : NULL;
	while (view && !(view->responder && view->responder->autoscroll && view->responder->autoscroll(view, drag.location, NULL, 0))) view = view->parent;
	if (!view) {
		drag.edge_time = 0;
		return false;
	}
	if (!drag.edge_time) {
		drag.edge_time = drag.scroll_time = now;
		drag.held = 0;
	}
	double waited = (double)(now - SDL_min(now, drag.edge_time)) / SDL_NS_PER_SECOND;
	double elapsed = (double)(now - SDL_min(now, drag.scroll_time)) / SDL_NS_PER_SECOND;
	drag.scroll_time = now;
	if (waited < AUTOSCROLL_DELAY) return true;
	elapsed = SDL_min(elapsed, 0.1);
	drag.held += elapsed;
	view->responder->autoscroll(view, drag.location, &drag.held, elapsed / ((double)PERIODIC_INTERVAL / SDL_NS_PER_SECOND));
	view_set_needs_display(view);
	return true;
}

bool view_update_dragging(const View *root, Uint64 now, Uint64 *next) {
	bool changed = false;
	if (returning.root == root) {
		if (!returning.start) returning.start = now;
		float time = (float)(now - SDL_min(now, returning.start)) / (float)SLIDE_BACK_TIME;
		returning.progress = time >= 1 ? 1 : time * time * (3 - 2 * time); // 与 NSAnimationEaseInOut 几乎相同
		changed = true;
		if (time >= 1) end_returning();
		else view_request_update(next, now);
	}
	if (drag.kind == DRAG_NONE || drag.root != root) return changed;
	bool scrolled = autoscroll(now);
	if (scrolled || now >= drag.update_time + PERIODIC_INTERVAL) {
		drag.update_time = now;
		update_target(); // 内容可能已经移到指针下面
	}
	if (drag.kind != DRAG_NONE) view_request_update(next, scrolled ? now : now + PERIODIC_INTERVAL);
	return changed;
}

bool view_draw_dragging(const View *root, ViewDrawContext *ctx) {
	bool slides = returning.root == root;
	if (!slides && (drag.kind != DRAG_LOCAL || drag.root != root)) return true;
	const DraggingItem *items = slides ? returning.items : drag.items;
	int count = slides ? returning.item_count : drag.item_count;
	SDL_FPoint offset = slides ? (SDL_FPoint){0} : get_offset();
	for (int i = 0; i < count; i++) {
		SDL_FRect frame = items[i].frame;
		frame.x += offset.x;
		frame.y += offset.y;
		if (slides) {
			const SDL_FRect *end = &returning.frames[i];
			float progress = returning.progress;
			frame = (SDL_FRect){
				frame.x + (end->x - frame.x) * progress, frame.y + (end->y - frame.y) * progress,
				frame.w + (end->w - frame.w) * progress, frame.h + (end->h - frame.h) * progress
			};
		}
		if (items[i].image && !image_draw_surface(ctx, items[i].image, frame, (SDL_FRect){0, 0, 1, 1})) return false;
	}
	return true;
}
