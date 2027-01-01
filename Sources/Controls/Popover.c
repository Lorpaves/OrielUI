#include "Popover.h"
#include "ControlDraw.h"
#include "Foundation/CallbackContext.h"
#include "Graphics/Path.h"
#include "Platform/SystemPopup.h"
#include "View/EventMonitor.h"
#include "View/Window.h"
#include <stdlib.h>

// 以下从 macOS 27 的 NSPopoverFrame 的轮廓中读取。
#define CORNER_RADIUS 20.0f
#define CORNER_EXTENT 1.5287f // 连续圆角从半径的多少倍处开始弯
#define ARROW_SPACE 13.0f // 内容到锚点的距离
#define ARROW_HALF 16.0f  // 箭头底部宽度的一半
// 打开时从箭头的尖端放大，同时淡入，关闭时相反。以下从系统的每一帧中读取。
#define OPEN_ANIMATION ANIMATION_SPRING(0.32f, 0.2f)
#define CLOSE_ANIMATION ANIMATION_SPRING(0.35f, 0.15f)
#define SETTLE_TIME 0.5 // 打开时，之后看不出变化
#define FADE_ANIMATION ANIMATION_LINEAR(0.25f) // 系统设置为减弱动态效果时，只淡入淡出，不缩放
#define SMALLEST_SCALE 0.001f
#define OVERSHOOT 0.0153f // 打开时最多比原来大多少，小窗口需要留出这些地方

#define MEASURE_SIZE 10000.0f // 计算内容的大小时，先放在这么大的地方
#define PLAIN_GAP 4.0f        // 小窗口没有箭头时，到锚点的距离

enum { MAX_ELEMENTS = 32 };

typedef struct PopoverPanel {
	View base;        // 占满所在的窗口
	View frame;       // 弹出框，包括箭头的位置
	View body;        // 放置内容
	Popover *popover; // 已经关闭，正在缩回去时为 NULL
	Popover *closed;  // 正在缩回去时，原来属于哪一个
	Window *window;   // 单独的小窗口，画在锚点的窗口里面时为 NULL
	EventMonitor *monitor;
	SDL_FRect anchor;      // 现在对着的锚点，相对于锚点的窗口
	SDL_FRect rect;        // frame 在锚点的窗口中的位置
	PopoverEdge edge;
	float arrow;           // 箭头的中心到 frame 左边或上边的距离
	EdgeInset insets;      // 箭头占据的地方。不能用 frame 的 padding，clip_path 会缩进去
	EdgeInset margin;      // 小窗口比 rect 多出的地方，放大到超过原来的大小时使用
	Size fit, placed;      // 内容需要的大小，以及 rect 使用的
	View *previous;        // 显示之前的第一响应者，只在画在窗口里面时使用
	ControlSymbol outline; // 用来画边框
	struct PathCache *outline_cache;
	float from, progress; // 动画开始时和现在打开了多少，1 为完全打开，中间会超过一些
	Uint64 start;         // 动画开始的时间，0 为还没有开始
	bool moving, closing, was_key, takes_key;
	bool fades;           // 这次动画只淡入淡出
} PopoverPanel;

static View *get_root(View *view) {
	while (view->parent) view = view->parent;
	return view;
}

// MARK: ---轮廓---
typedef struct Outline {
	SystemPathElement elements[MAX_ELEMENTS];
	int count;
	bool flips, swaps; // 箭头在上面的轮廓，翻转或者交换 x 和 y 之后得到其他方向
	float height;
} Outline;

static SDL_FPoint place_point(const Outline *outline, float x, float y) {
	if (outline->flips) y = outline->height - y;
	return outline->swaps ? (SDL_FPoint){y, x} : (SDL_FPoint){x, y};
}

static void add_point(Outline *outline, float x, float y) {
	outline->elements[outline->count] = (SystemPathElement){outline->count ? SYSTEM_PATH_LINE : SYSTEM_PATH_MOVE, {place_point(outline, x, y)}};
	outline->count++;
}

static void add_curve(Outline *outline, float x1, float y1, float x2, float y2, float x, float y) {
	outline->elements[outline->count++] = (SystemPathElement){SYSTEM_PATH_CURVE, {place_point(outline, x1, y1), place_point(outline, x2, y2), place_point(outline, x, y)}};
}

// 连续圆角，从一边走到另一边。(ax, ay) 和 (bx, by) 为从角开始，沿着两条边的方向。
static void add_corner(Outline *outline, float x, float y, float ax, float ay, float bx, float by, float radius) {
	static const float c[] = {CORNER_EXTENT, 1.0885f, 0.8684f, 0.6315f, 0.0749f, 0.3728f, 0.1691f};
	#define ALONG(a, b) x + (ax * (a) + bx * (b)) * radius, y + (ay * (a) + by * (b)) * radius
	add_point(outline, ALONG(c[0], 0));
	add_curve(outline, ALONG(c[1], 0), ALONG(c[2], 0), ALONG(c[3], c[4]));
	add_curve(outline, ALONG(c[5], c[6]), ALONG(c[6], c[5]), ALONG(c[4], c[3]));
	add_curve(outline, ALONG(0, c[2]), ALONG(0, c[1]), ALONG(0, c[0]));
	#undef ALONG
}

// arrow 小于 0 时没有箭头。
static void build_outline(Outline *outline, Size size, PopoverEdge edge, float arrow) {
	const bool swaps = edge == POPOVER_EDGE_LEFT || edge == POPOVER_EDGE_RIGHT;
	const float width = swaps ? size.height : size.width, height = swaps ? size.width : size.height, top = arrow < 0 ? 0 : ARROW_SPACE;
	const float radius = SDL_min(CORNER_RADIUS, SDL_min(width, height - top) / 2 / CORNER_EXTENT);
	// 很窄时，箭头两边的圆角小一些，不与箭头重叠。
	const float left = arrow < 0 ? radius : SDL_clamp((arrow - ARROW_HALF) / CORNER_EXTENT, 0, radius), right = arrow < 0 ? radius : SDL_clamp((width - arrow - ARROW_HALF) / CORNER_EXTENT, 0, radius);
	*outline = (Outline){.flips = edge == POPOVER_EDGE_TOP || edge == POPOVER_EDGE_LEFT, .swaps = swaps, .height = height};
	add_corner(outline, 0, top, 0, 1, 1, 0, left);
	if (arrow >= 0) {
		add_point(outline, arrow - ARROW_HALF, top);
		add_curve(outline, arrow - 13.9f, top, arrow - 11.9f, top - 0.8f, arrow - 10.4f, top - 2.3f);
		add_point(outline, arrow - 3.9f, top - 9);
		add_curve(outline, arrow - 1.75f, top - 11.2f, arrow + 1.75f, top - 11.2f, arrow + 3.9f, top - 9);
		add_point(outline, arrow + 10.4f, top - 2.3f);
		add_curve(outline, arrow + 11.9f, top - 0.8f, arrow + 13.9f, top, arrow + ARROW_HALF, top);
	}
	add_corner(outline, width, top, -1, 0, 0, 1, right);
	add_corner(outline, width, height, 0, -1, -1, 0, radius);
	add_corner(outline, 0, height, 1, 0, 0, -1, radius);
}

static Path *create_path(const Outline *outline) {
	Path *path = path_create();
	for (int i = 0; path && i < outline->count; i++) {
		const SDL_FPoint *p = outline->elements[i].points;
		if (outline->elements[i].verb == SYSTEM_PATH_MOVE) path_move_to(path, p[0].x, p[0].y);
		else if (outline->elements[i].verb == SYSTEM_PATH_LINE) path_line_to(path, p[0].x, p[0].y);
		else path_curve_to(path, p[0].x, p[0].y, p[1].x, p[1].y, p[2].x, p[2].y);
	}
	if (path) path_close(path);
	return path;
}

// MARK: ---位置---
static SDL_FRect get_anchor(const Popover *popover) {
	const SDL_FRect rect = popover->anchor_rect;
	const SDL_FPoint origin = {popover->anchor->x, popover->anchor->y}; // anchor_rect 相对于 anchor，移动之后仍然有效
	const SDL_FPoint from = view_convert_to_root(popover->anchor, (SDL_FPoint){origin.x + rect.x, origin.y + rect.y});
	const SDL_FPoint to = view_convert_to_root(popover->anchor, (SDL_FPoint){origin.x + rect.x + rect.w, origin.y + rect.y + rect.h});
	return (SDL_FRect){SDL_min(from.x, to.x), SDL_min(from.y, to.y), SDL_fabsf(to.x - from.x), SDL_fabsf(to.y - from.y)};
}

// 可以占据的范围，相对于锚点的窗口。owner 为 NULL 时不能超出窗口。
static SDL_FRect get_limits(const View *root, const Window *owner) {
	const SDL_FRect inside = {0, 0, root->width, root->height};
	SDL_Rect screen;
	int x, y;
	SDL_DisplayID display = owner ? SDL_GetDisplayForWindow(owner->handle) : 0;
	if (!display || !SDL_GetWindowPosition(owner->handle, &x, &y) || !SDL_GetDisplayUsableBounds(display, &screen)) return inside;
	const float unit = view_get_window_unit(owner->handle);
	return (SDL_FRect){(float)(screen.x - x) / unit, (float)(screen.y - y) / unit, (float)screen.w / unit, (float)screen.h / unit};
}

static PopoverEdge get_opposite(PopoverEdge edge) {
	switch (edge) {
		case POPOVER_EDGE_BOTTOM: return POPOVER_EDGE_TOP;
		case POPOVER_EDGE_TOP: return POPOVER_EDGE_BOTTOM;
		case POPOVER_EDGE_LEFT: return POPOVER_EDGE_RIGHT;
		default: return POPOVER_EDGE_LEFT;
	}
}

static bool fits(SDL_FRect anchor, SDL_FRect limits, Size size, float gap, PopoverEdge edge) {
	switch (edge) {
		case POPOVER_EDGE_BOTTOM: return anchor.y + anchor.h + gap + size.height <= limits.y + limits.h;
		case POPOVER_EDGE_TOP: return anchor.y - gap - size.height >= limits.y;
		case POPOVER_EDGE_LEFT: return anchor.x - gap - size.width >= limits.x;
		default: return anchor.x + anchor.w + gap + size.width <= limits.x + limits.w;
	}
}

// 那一边放不下时，依次换到对面和旁边。都放不下时仍然使用原来的。
static bool choose_edge(PopoverEdge preferred, SDL_FRect anchor, SDL_FRect limits, Size size, float gap, PopoverEdge *edge) {
	const bool vertical = preferred == POPOVER_EDGE_BOTTOM || preferred == POPOVER_EDGE_TOP;
	const PopoverEdge edges[] = {
		preferred, get_opposite(preferred), vertical ? POPOVER_EDGE_RIGHT : POPOVER_EDGE_BOTTOM, vertical ? POPOVER_EDGE_LEFT : POPOVER_EDGE_TOP
	};
	const bool narrow = size.width <= limits.w && size.height <= limits.h;
	*edge = preferred;
	for (int i = 0; i < 4 && narrow; i++) {
		if (!fits(anchor, limits, size, gap, edges[i])) continue;
		*edge = edges[i];
		return true;
	}
	return false;
}

static float slide_into(float start, float length, float low, float size) {
	return SDL_max(low, SDL_min(start, low + size - length));
}

// 对着锚点的中间，超出范围时移进来，箭头仍然指着锚点。
static void place(PopoverPanel *panel, SDL_FRect limits, float gap) {
	const SDL_FRect anchor = panel->anchor;
	const Size body = panel->fit;
	const bool arrow = gap == ARROW_SPACE;
	const bool vertical = panel->edge == POPOVER_EDGE_BOTTOM || panel->edge == POPOVER_EDGE_TOP;
	SDL_FRect rect = {0, 0, body.width + (arrow && !vertical ? gap : 0), body.height + (arrow && vertical ? gap : 0)};
	const float apart = arrow ? 0 : gap, middle_x = anchor.x + anchor.w / 2, middle_y = anchor.y + anchor.h / 2;
	if (vertical) {
		rect.x = panel->popover->hides_arrow ? anchor.x : middle_x - rect.w / 2;
		rect.x = slide_into(rect.x, rect.w, limits.x, limits.w);
		rect.y = panel->edge == POPOVER_EDGE_BOTTOM ? anchor.y + anchor.h + apart : anchor.y - apart - rect.h;
	} else {
		rect.x = panel->edge == POPOVER_EDGE_RIGHT ? anchor.x + anchor.w + apart : anchor.x - apart - rect.w;
		rect.y = slide_into(middle_y - rect.h / 2, rect.h, limits.y, limits.h);
	}
	const float length = vertical ? rect.w : rect.h, inset = SDL_min(length / 2, CORNER_RADIUS * CORNER_EXTENT + ARROW_HALF);
	panel->rect = rect;
	panel->placed = body;
	panel->arrow = arrow ? SDL_clamp(vertical ? middle_x - rect.x : middle_y - rect.y, inset, length - inset) : -1;
	panel->insets = (EdgeInset){
		.top = arrow && panel->edge == POPOVER_EDGE_BOTTOM ? gap : 0, .bottom = arrow && panel->edge == POPOVER_EDGE_TOP ? gap : 0,
		.left = arrow && panel->edge == POPOVER_EDGE_RIGHT ? gap : 0, .right = arrow && panel->edge == POPOVER_EDGE_LEFT ? gap : 0
	};
}

// 箭头的尖端，没有箭头时为最靠近锚点的地方，相对于 rect。
static SDL_FPoint get_tip(const PopoverPanel *panel) {
	const SDL_FRect rect = panel->rect, anchor = panel->anchor;
	const float x = SDL_clamp(anchor.x + anchor.w / 2 - rect.x, 0, rect.w), y = SDL_clamp(anchor.y + anchor.h / 2 - rect.y, 0, rect.h);
	switch (panel->edge) {
		case POPOVER_EDGE_BOTTOM: return (SDL_FPoint){panel->arrow < 0 ? x : panel->arrow, 0};
		case POPOVER_EDGE_TOP: return (SDL_FPoint){panel->arrow < 0 ? x : panel->arrow, rect.h};
		case POPOVER_EDGE_LEFT: return (SDL_FPoint){rect.w, panel->arrow < 0 ? y : panel->arrow};
		default: return (SDL_FPoint){0, panel->arrow < 0 ? y : panel->arrow};
	}
}

// 按 panel->rect 设置形状。
static void apply_shape(PopoverPanel *panel) {
	const bool dark = view_is_dark(&panel->base);
	const Size size = {panel->rect.w, panel->rect.h};
	Outline outline;
	build_outline(&outline, size, panel->edge, panel->arrow);
	if (panel->window) {
		for (int i = 0; i < outline.count; i++) {
			for (int k = 0; k < 3; k++) outline.elements[i].points[k].x += panel->margin.left, outline.elements[i].points[k].y += panel->margin.top;
		}
		if (system_popup_set_shape(panel->window->handle, outline.elements, outline.count, dark)) return;
		if (system_popup_set_corner_radius(panel->window->handle, CORNER_RADIUS, dark) > 0) return;
		panel->frame.border = (Border){.width = 1, .color = color_create_dynamic((SDL_Color){0, 0, 0, 40}, (SDL_Color){255, 255, 255, 45})};
		return;
	}
	Path *path = create_path(&outline);
	view_set_clip_path(&panel->frame, path, (SDL_FRect){0, 0, size.width, size.height}, false);
	path_destroy(panel->outline.path);
	panel->outline = (ControlSymbol){.size = size, .stroke = 1, .path = path};
}

static void move_panel(PopoverPanel *panel) {
	const Popover *popover = panel->popover;
	const View *root = get_root(popover->anchor);
	const Window *owner = panel->window ? panel->window->parent : NULL;
	SDL_FRect limits = get_limits(root, owner);
	const bool arrow = !popover->hides_arrow && (!panel->window || system_popup_supports_shape());
	const float gap = arrow ? ARROW_SPACE : popover->hides_arrow ? 0 : PLAIN_GAP;
	// 离屏幕的边缘也留出这些，否则系统会移动小窗口，箭头就不再指着锚点。
	const float extra = panel->window && system_popup_supports_shape() ? SDL_ceilf((SDL_max(panel->fit.width, panel->fit.height) + gap) * OVERSHOOT) : 0;
	limits = (SDL_FRect){limits.x + extra, limits.y + extra, limits.w - extra * 2, limits.h - extra * 2};
	panel->anchor = get_anchor(popover);
	choose_edge(popover->edge, panel->anchor, limits, panel->fit, gap, &panel->edge);
	place(panel, limits, gap);
	// 靠着锚点的一边不会移动，不能盖住锚点。
	panel->margin = (EdgeInset){
		.top = panel->edge == POPOVER_EDGE_BOTTOM ? 0 : extra, .bottom = panel->edge == POPOVER_EDGE_TOP ? 0 : extra,
		.left = panel->edge == POPOVER_EDGE_RIGHT ? 0 : extra, .right = panel->edge == POPOVER_EDGE_LEFT ? 0 : extra
	};
	const EdgeInset *margin = &panel->margin;
	const SDL_FRect rect = panel->rect;
	if (panel->window) window_set_popup_frame(panel->window, (SDL_FRect){
		rect.x - margin->left, rect.y - margin->top, rect.w + margin->left + margin->right, rect.h + margin->top + margin->bottom
	});
	apply_shape(panel);
	view_set_needs_layout(&panel->base);
}

// MARK: ---面板---
static PopoverPanel *to_panel(View *view) {
	return TO_VIEW(view, PopoverPanel);
}

// 分配大小之前，frame 已经是适合内容的大小。
static bool SDLCALL layout_panel(View *view, LayoutStep step) {
	PopoverPanel *panel = to_panel(view);
	View *frame = &panel->frame;
	const EdgeInset *margin = &panel->margin;
	const SDL_FRect rect = panel->window ? (SDL_FRect){margin->left, margin->top, view->width - margin->left - margin->right, view->height - margin->top - margin->bottom} : panel->rect;
	const bool measures = !panel->rect.w;
	if (step == LAYOUT_WIDTH) {
		panel->fit.width = frame->width;
		if (!measures) frame->width = rect.w;
	}
	if (step == LAYOUT_HEIGHT) {
		panel->fit.height = frame->height;
		if (!measures) frame->height = rect.h;
	}
	if (step == LAYOUT_POSITION) frame->x = view->x + rect.x, frame->y = view->y + rect.y;
	return true;
}

static void close_animated(PopoverPanel *panel);
static void dismiss(Popover *popover, bool animates);

static void SDLCALL close_from_update(View *view) {
	PopoverPanel *panel = to_panel(view);
	if (panel->popover) dismiss(panel->popover, panel->popover->animates);
}

static void forget_closed(PopoverPanel *panel) {
	if (panel->closed) panel->closed->leaving = NULL;
	panel->closed = NULL;
}

static void SDLCALL remove_panel(View *view) {
	PopoverPanel *panel = to_panel(view);
	forget_closed(panel);
	if (panel->window) window_close(panel->window); // 回到主循环之后销毁
	else view_destroy(view);
}

static void SDLCALL follow_anchor(View *view) {
	PopoverPanel *panel = to_panel(view);
	if (panel->popover) move_panel(panel);
}

static float get_scale(const PopoverPanel *panel) {
	return panel->fades ? 1 : SDL_max(panel->progress, SMALLEST_SCALE);
}

static void set_progress(PopoverPanel *panel, float progress) {
	if (progress == panel->progress) return;
	panel->progress = progress;
	const float alpha = SDL_clamp(progress, 0.0f, 1.0f), scale = get_scale(panel);
	const SDL_FPoint tip = get_tip(panel);
	if (panel->window) {
		SDL_SetWindowOpacity(panel->window->handle, alpha);
		system_popup_set_scale(panel->window->handle, scale, (SDL_FPoint){panel->margin.left + tip.x, panel->margin.top + tip.y});
		return;
	}
	Transform transform = TRANSFORM_IDENTITY;
	transform.scale_x = transform.scale_y = scale;
	view_set_opacity(&panel->base, alpha);
	view_set_anchor_point(&panel->frame, (SDL_FPoint){tip.x / panel->rect.w, tip.y / panel->rect.h});
	view_set_transform(&panel->frame, transform);
}

// 从现在的大小开始，所以随时可以打断。不保留速度，否则点了关闭还会再长大一些。
static void start_moving(PopoverPanel *panel, float from) {
	panel->from = from;
	panel->fades = animation_prefers_reduced_motion();
	panel->start = 0;
	panel->moving = true;
}

// 返回 true 时已经结束。
static bool advance(PopoverPanel *panel, Uint64 now) {
	if (!panel->start) panel->start = now;
	const double seconds = now > panel->start ? (double)(now - panel->start) / SDL_NS_PER_SECOND : 0;
	const float target = panel->closing ? 0 : 1, done = animation_get_progress(panel->fades ? FADE_ANIMATION : panel->closing ? CLOSE_ANIMATION : OPEN_ANIMATION, seconds);
	panel->moving = panel->closing || panel->fades ? done < 1 : seconds < SETTLE_TIME; // 缩到 0 之后已经看不见
	set_progress(panel, panel->moving ? panel->from + (target - panel->from) * done : target);
	return !panel->moving;
}

static SDL_Window *get_top_window(SDL_Window *window) {
	for (SDL_Window *parent; (parent = SDL_GetWindowParent(window));) window = parent;
	return window;
}

// 键盘是否在锚点的窗口，或者依附于它的小窗口中。
static bool has_keyboard(const View *view) {
	SDL_Window *focus = SDL_GetKeyboardFocus(), *window = view_get_window(view);
	return focus && (!window || get_top_window(focus) == get_top_window(window));
}

static bool SDLCALL update_panel(View *view, Uint64 now, Uint64 *next) {
	PopoverPanel *panel = to_panel(view);
	if (panel->moving) {
		if (!advance(panel, now)) view_request_update(next, now);
		else if (panel->closing) view_perform_after_update(view, remove_panel);
	}
	const Popover *popover = panel->popover;
	if (!popover) return true;
	const bool key = has_keyboard(view); // 切换到其他应用，或者点了应用的其他窗口
	const bool left = panel->was_key && !key && popover->behavior == POPOVER_BEHAVIOR_TRANSIENT;
	panel->was_key = key;
	const View *root = panel->window ? panel->window->parent->content_view : view->parent;
	if (left || get_root(popover->anchor) != root || view_is_hidden(popover->anchor)) {
		view_perform_after_update(view, close_from_update);
		return true;
	}
	const SDL_FRect anchor = get_anchor(popover);
	const bool resized = SDL_fabsf(panel->fit.width - panel->placed.width) > 0.5f || SDL_fabsf(panel->fit.height - panel->placed.height) > 0.5f;
	if (resized || !SDL_RectsEqualEpsilon(&anchor, &panel->anchor, 0.5f)) view_perform_after_update(view, follow_anchor);
	return true;
}

// 连同窗口一起销毁时，弹出框可能还在。
static void SDLCALL deinit_panel(View *view) {
	PopoverPanel *panel = to_panel(view);
	forget_closed(panel);
	control_clear_symbol(&panel->outline_cache);
	path_destroy(panel->outline.path);
	panel->outline.path = NULL;
	if (!panel->popover) return;
	panel->window = NULL;
	dismiss(panel->popover, false);
}

static const ViewClass panel_class = {.layout_subviews = layout_panel, .update = update_panel, .deinit = deinit_panel};

// 画在锚点的窗口里面时，弹出框以外的地方仍然由下面的视图响应。
static View *SDLCALL hit_test_panel(View *view, SDL_FPoint point) {
	View *hit = view_default_hit_test(view, point);
	return hit == view ? NULL : hit;
}

static void close_by_user(Popover *popover) {
	CallbackContext *context = callback_context_retain(popover->context);
	popover_retain(popover); // 里面可能释放它
	const bool closes = !popover->should_close || popover->should_close(popover);
	if (closes && popover->shown) dismiss(popover, popover->animates);
	popover_release(popover);
	callback_context_release(context);
}

static bool SDLCALL perform_key_equivalent(View *view, const KeyPress *press) {
	Popover *popover = to_panel(view)->popover;
	if (!popover || press->key != SDLK_ESCAPE || popover->behavior == POPOVER_BEHAVIOR_APPLICATION_DEFINED) return false;
	close_by_user(popover);
	return true;
}

static const ViewResponder panel_responder = {.hit_test = hit_test_panel, .perform_key_equivalent = perform_key_equivalent};

static bool SDLCALL draw_border(const View *view, ViewDrawContext *ctx) {
	PopoverPanel *panel = to_panel(view->parent);
	if (panel->window || !panel->outline.path) return true;
	const SDL_Color color = color_create_dynamic((SDL_Color){0, 0, 0, 40}, (SDL_Color){255, 255, 255, 45});
	return control_draw_symbol(&panel->outline, (SDL_FRect){view->x, view->y, view->width, view->height}, color, &panel->outline_cache, ctx);
}

static bool SDLCALL layout_frame(View *view, LayoutStep step) {
	PopoverPanel *panel = to_panel(view->parent);
	const EdgeInset *insets = &panel->insets;
	View *body = &panel->body;
	if (step == LAYOUT_WIDTH) body->width = SDL_max(0, view->width - insets->left - insets->right);
	if (step == LAYOUT_HEIGHT) body->height = SDL_max(0, view->height - insets->top - insets->bottom);
	if (step == LAYOUT_POSITION) body->x = view->x + insets->left, body->y = view->y + insets->top;
	return true;
}

static const ViewClass frame_class = {.layout_subviews = layout_frame, .draw_above = draw_border};

// 点里面空白的地方时，不交给下面的视图。
static bool SDLCALL absorb_touch(View *view, Touch *touch) {
	(void)view, (void)touch;
	return true;
}

static const ViewResponder frame_responder = {.touch_began = absorb_touch, .accepts_first_mouse = view_always_accepts_first_mouse};

// MARK: ---关闭---
// 还没有完全打开时，小窗口比看到的大，旁边空着的地方不算弹出框。
static bool is_covered(const PopoverPanel *panel, SDL_FPoint point) {
	const SDL_FPoint tip = get_tip(panel);
	const float scale = get_scale(panel);
	const SDL_FPoint origin = {panel->margin.left + tip.x * (1 - scale), panel->margin.top + tip.y * (1 - scale)};
	return SDL_PointInRectFloat(&point, &(SDL_FRect){origin.x, origin.y, panel->rect.w * scale, panel->rect.h * scale});
}

// 事件是否来自弹出框，以及从里面打开的菜单、列表和其他弹出框。
static bool is_inside(const PopoverPanel *panel, const MonitoredEvent *event) {
	if (panel->window) {
		if (event->root == &panel->base) return is_covered(panel, event->location);
		SDL_Window *window = view_get_window(event->root);
		while (window && window != panel->window->handle) window = SDL_GetWindowParent(window);
		return window != NULL;
	}
	const View *hit = view_hit_test(event->root, event->location);
	while (hit && hit->parent && hit->parent != event->root) hit = hit->parent;
	const View *view = &panel->base;
	while (view && view != hit) view = view->next_sibling; // 之后添加的，画在它的上面
	return view && hit;
}

static bool SDLCALL close_outside(const MonitoredEvent *event, void *context) {
	Popover *popover = context;
	const PopoverPanel *panel = popover->panel;
	if (popover->behavior == POPOVER_BEHAVIOR_APPLICATION_DEFINED || is_inside(panel, event)) return true;
	const bool same = event->root == get_root(popover->anchor);
	if (!same && popover->behavior == POPOVER_BEHAVIOR_SEMITRANSIENT) return true;
	if (same && SDL_PointInRectFloat(&event->location, &panel->anchor)) return true; // 由锚点的动作决定
	close_by_user(popover);
	return true;
}

static bool contains_view(const View *root, const View *view) {
	if (root == view) return true;
	for (const View *child = root->first_child; child; child = child->next_sibling) {
		if (contains_view(child, view)) return true;
	}
	return false;
}

static void close_animated(PopoverPanel *panel) {
	panel->closing = true;
	start_moving(panel, panel->progress);
	panel->base.user_interaction_enabled = false;
	view_set_needs_display(&panel->base);
	if (!panel->window) return;
	system_popup_ignore_mouse(panel->window->handle); // 不等它消失就可以点下面的内容
	if (panel->takes_key) window_resign_popup_key(panel->window);
}

static void SDLCALL anchor_destroyed(void *value) {
	Popover *popover = value;
	if (!popover->anchor) return; // 正在关闭
	popover->anchor = NULL;
	dismiss(popover, false);
}

static void dismiss(Popover *popover, bool animates) {
	PopoverPanel *panel = popover->panel;
	if (!panel) return;
	View *anchor = popover->anchor, *root = panel->base.parent;
	popover->panel = NULL;
	popover->anchor = NULL;
	popover->shown = false;
	panel->popover = NULL;
	event_remove_monitor(panel->monitor);
	if (anchor) view_set_associated_object(anchor, popover, NULL, NULL);
	const bool destroying = panel->base.internal.destroying;
	if (!destroying && root && panel->previous && view_get_first_responder(&panel->base) && contains_view(root, panel->previous)) {
		view_become_first_responder(panel->previous);
	}
	if (!destroying && animates) {
		close_animated(panel);
		panel->closed = popover;
		popover->leaving = panel;
	} else if (!destroying) {
		if (popover->content && popover->content->parent == &panel->body) view_remove_from_superview(popover->content);
		remove_panel(&panel->base);
	}
	CallbackContext *context = callback_context_retain(popover->context);
	if (popover->did_close) popover->did_close(popover);
	popover_release(popover); // 显示时持有的一份
	callback_context_release(context);
}

// MARK: ---显示---
static View *find_focusable(View *view) {
	if (view_is_hidden(view)) return NULL;
	const ViewResponder *responder = view->responder;
	if (view->focus_rule == FOCUS_ALWAYS && (!responder || !responder->can_become_first_responder || responder->can_become_first_responder(view))) return view;
	View *found = NULL;
	for (View *child = view->first_child; child && !found; child = child->next_sibling) found = find_focusable(child);
	return found;
}

static PopoverPanel *create_panel(Popover *popover) {
	PopoverPanel *panel = calloc(1, sizeof *panel);
	if (!panel) return NULL;
	View *base = &panel->base, *frame = &panel->frame, *body = &panel->body;
	view_init(base);
	view_manage_allocation(base);
	base->view_class = &panel_class;
	base->responder = &panel_responder;
	base->appearance = view_is_dark(popover->anchor) ? APPEARANCE_DARK : APPEARANCE_LIGHT;
	base->sizing_rule_horizontal = base->sizing_rule_vertical = SIZING_RULE_FIXED;
	base->width = base->height = MEASURE_SIZE;
	view_init(frame);
	frame->view_class = &frame_class;
	frame->responder = &frame_responder;
	view_init(body);
	if (popover->content_size.width > 0) body->sizing_rule_horizontal = SIZING_RULE_FIXED, body->width = popover->content_size.width;
	if (popover->content_size.height > 0) body->sizing_rule_vertical = SIZING_RULE_FIXED, body->height = popover->content_size.height;
	view_add_subview(body, popover->content);
	view_add_subview(frame, body);
	view_add_subview(base, frame);
	view_layout(base); // 得到内容的大小
	panel->progress = 1;
	return panel;
}

static bool show_in_popup(PopoverPanel *panel, Window *owner) {
	panel->window = window_create_popup(owner, panel->rect, panel->popover->becomes_key);
	if (!panel->window) return false;
	panel->frame.background = background_material_behind_window(material_get_dynamic(MATERIAL_POPOVER));
	window_set_content_view(panel->window, &panel->base);
	view_release(&panel->base);
	return true;
}

static void show_in_window(PopoverPanel *panel, View *root) {
	View *base = &panel->base;
	panel->frame.background = background_material(material_get_dynamic(MATERIAL_POPOVER));
	panel->frame.shadow = (Shadow){.color = {0, 0, 0, 255}, .radius = 22, .offset_y = 8, .opacity = 0.28f}; // 与菜单相同
	panel->previous = view_get_first_responder(root);
	base->sizing_rule_horizontal = base->sizing_rule_vertical = SIZING_RULE_GROW;
	base->floating = true;
	view_add_subview(root, base);
	view_release(base);
}

bool popover_show(Popover *popover, View *anchor, const SDL_FRect *rect, PopoverEdge preferred_edge) {
	View *root = anchor ? get_root(anchor) : NULL;
	if (!popover->content || !root || root == anchor) return false;
	const SDL_FRect area = rect ? (SDL_FRect){rect->x - anchor->x, rect->y - anchor->y, rect->w, rect->h} : (SDL_FRect){0, 0, anchor->width, anchor->height};
	if (popover->shown && popover->anchor == anchor) {
		popover->anchor_rect = area;
		popover->edge = preferred_edge;
		move_panel(popover->panel);
		return true;
	}
	popover_retain(popover);
	if (popover->shown) dismiss(popover, false);
	popover->anchor = anchor;
	popover->anchor_rect = area;
	popover->edge = preferred_edge;
	PopoverPanel *panel = create_panel(popover);
	if (!panel) {
		popover->anchor = NULL;
		popover_release(popover);
		return false;
	}
	panel->popover = popover;
	popover->panel = panel;
	popover->shown = true;
	PopoverPanel *leaving = popover->leaving;
	Window *owner = window_find(view_get_window(anchor));
	const float gap = popover->hides_arrow ? 0 : ARROW_SPACE;
	bool in_window = !owner;
	if (owner && !system_popup_supports_shape() && !popover->hides_arrow) { // 小窗口没有箭头，放得下时画在窗口里面
		in_window = choose_edge(preferred_edge, get_anchor(popover), get_limits(root, NULL), panel->fit, gap, &panel->edge);
	}
	if (!in_window) {
		panel->rect = (SDL_FRect){0, 0, panel->fit.width, panel->fit.height};
		in_window = !show_in_popup(panel, owner);
	}
	if (in_window) show_in_window(panel, root);
	move_panel(panel);
	if (popover->animates) {
		const bool continues = leaving && leaving->edge == panel->edge && SDL_RectsEqualEpsilon(&leaving->rect, &panel->rect, 0.5f);
		start_moving(panel, continues ? leaving->progress : 0);
		set_progress(panel, panel->from);
	}
	view_set_associated_object(anchor, popover, popover, anchor_destroyed);
	panel->monitor = event_add_local_monitor(EVENT_MASK_MOUSE_DOWN, close_outside, popover, NULL);
	view_layout_if_needed(panel->window ? &panel->base : root);
	panel->takes_key = popover->becomes_key;
	View *first = panel->takes_key ? find_focusable(popover->content) : NULL;
	if (first) view_become_first_responder(first);
	if (panel->window) {
		window_order_front(panel->window);
		if (panel->takes_key) system_popup_make_key(panel->window->handle);
	}
	if (leaving) remove_panel(&leaving->base); // 由新的接着放大
	return true;
}

void popover_close(Popover *popover) {
	if (popover && popover->shown) dismiss(popover, popover->animates);
}

void popover_toggle(Popover *popover, View *anchor, const SDL_FRect *rect, PopoverEdge preferred_edge) {
	if (popover->shown) popover_close(popover);
	else popover_show(popover, anchor, rect, preferred_edge);
}

// MARK: ---内容---
void popover_set_content_view(Popover *popover, View *content) {
	View *old = popover->content;
	if (content == old) return;
	view_retain(content);
	popover->content = content;
	if (popover->panel) {
		if (old && old->parent == &popover->panel->body) view_remove_from_superview(old);
		if (content) view_add_subview(&popover->panel->body, content);
	}
	view_release(old);
}

void popover_set_content_size(Popover *popover, float width, float height) {
	popover->content_size = (Size){SDL_max(width, 0), SDL_max(height, 0)};
	if (!popover->panel) return;
	View *body = &popover->panel->body;
	view_set_sizing_rules(body, width > 0 ? SIZING_RULE_FIXED : SIZING_RULE_FIT, height > 0 ? SIZING_RULE_FIXED : SIZING_RULE_FIT);
	view_set_size(body, width, height);
}

void popover_set_context(Popover *popover, void *context, void (SDLCALL *destroy_context)(void *context)) {
	callback_context_replace(&popover->context, context, destroy_context);
}

void *popover_get_context(const Popover *popover) {
	return popover ? callback_context_get_value(popover->context) : NULL;
}

// MARK: ---LifeCycle---
Popover *popover_create(void) {
	Popover *popover = calloc(1, sizeof *popover);
	if (popover) popover->animates = popover->becomes_key = true, popover->references = 1;
	return popover;
}

Popover *popover_retain(Popover *popover) {
	if (popover) popover->references++;
	return popover;
}

void popover_release(Popover *popover) {
	if (!popover || --popover->references > 0) return;
	if (popover->leaving) popover->leaving->closed = NULL;
	view_release(popover->content);
	popover_set_context(popover, NULL, NULL);
	free(popover);
}
