#include "ColorFavoritesView.h"
#include "ColorDrag.h"
#include "ControlDraw.h"
#include <stdlib.h>

// 以下从 macOS 27 的 NSColorPanelFavoritesList 和 NSColorPanelFavoriteSwatchView 中读取。
#define CELL_SIZE 17.0f
#define CELL_PITCH 19.0f
#define CELL_RADIUS 4.0f
#define DRAG_DISTANCE 3.0f

enum { MIN_COLUMNS = 10, MIN_ROWS = 4 };

static ColorFavoritesView *to_favorites(const View *view) {
	return TO_VIEW(view, ColorFavoritesView);
}

// 越宽每行越多，与系统相同。
static int get_columns(float width) {
	return (int)SDL_clamp((width + CELL_PITCH - CELL_SIZE) / CELL_PITCH, 1.0f, (float)(COLOR_FAVORITE_COUNT / MIN_ROWS)); // 计算尺寸时 width 可能没有限制
}

// 至少四行，变窄之后放不下的收藏再往下排。
static int get_count(const ColorFavoritesView *favorites, int columns) {
	int count = COLOR_FAVORITE_COUNT;
	while (count && !favorites->colors[count - 1].a) count--;
	return SDL_min(SDL_max((count + columns - 1) / columns, MIN_ROWS) * columns, COLOR_FAVORITE_COUNT);
}

static SDL_FRect get_cell(const View *view, int index) {
	const int columns = get_columns(view->width), column = index % columns, row = index / columns;
	return (SDL_FRect){view->x + (float)column * CELL_PITCH, view->y + (float)row * CELL_PITCH, CELL_SIZE, CELL_SIZE};
}

static int find_cell(const View *view, SDL_FPoint point) {
	const int count = get_count(to_favorites(view), get_columns(view->width));
	for (int i = 0; i < count; i++) {
		const SDL_FRect cell = get_cell(view, i);
		if (SDL_PointInRectFloat(&point, &cell)) return i;
	}
	return -1;
}

static Size SDLCALL fitting_size(View *view, float width, float height) {
	(void)height;
	const int columns = view->sizing_rule_horizontal == SIZING_RULE_GROW && width > 0 ? get_columns(width) : MIN_COLUMNS, rows = (get_count(to_favorites(view), columns) + columns - 1) / columns;
	return (Size){CELL_PITCH * MIN_COLUMNS - 2, CELL_PITCH * (float)rows - 2};
}

static bool SDLCALL draw_content(const View *view, ViewDrawContext *ctx) {
	const ColorFavoritesView *favorites = to_favorites(view);
	const int count = get_count(favorites, get_columns(view->width));
	for (int i = 0; i < count; i++) {
		const SDL_FRect cell = get_cell(view, i);
		const bool marked = i == favorites->target || (i == favorites->selected && view->is_first_responder);
		const View swatch = {
			.x = cell.x, .y = cell.y, .width = cell.w, .height = cell.h, .opacity = 1, .corner_radius = {CELL_RADIUS, CELL_RADIUS, CELL_RADIUS, CELL_RADIUS},
			.background = background_color(favorites->colors[i]), .border = {.width = marked ? 2 : 1, .color = marked ? COLOR_ACCENT : COLOR_TERTIARY_LABEL}
		};
		if (!view_draw_background(&swatch, ctx)) return false;
	}
	return true;
}

static const ViewClass favorites_class = {.fitting_size = fitting_size, .draw_content = draw_content};

void color_favorites_view_set_color(ColorFavoritesView *favorites, int index, SDL_Color color) {
	if (index < 0 || index >= COLOR_FAVORITE_COUNT) return;
	favorites->colors[index] = color;
	view_set_needs_layout(&favorites->base); // 行数可能改变
	view_set_needs_display(&favorites->base);
}

static void send_change(ColorFavoritesView *favorites) {
	view_set_needs_layout(&favorites->base);
	view_set_needs_display(&favorites->base);
	if (favorites->on_change) favorites->on_change(favorites);
}

// MARK: ---拖放---
static void SDLCALL drag_ended(View *view, SDL_FPoint location, DragOperation operation) {
	(void)location;
	ColorFavoritesView *favorites = to_favorites(view);
	const int index = favorites->pressed;
	favorites->pressed = -1;
	if (operation != DRAG_OPERATION_DELETE || index < 0) return; // 拖到废纸篓
	favorites->colors[index] = (SDL_Color){0};
	send_change(favorites);
}

static DragOperation SDLCALL drop_updated(View *view, const DraggingInfo *info) {
	ColorFavoritesView *favorites = to_favorites(view);
	favorites->target = find_cell(view, dragging_info_get_location(info, view));
	view_set_needs_display(view);
	return favorites->target < 0 ? DRAG_OPERATION_NONE : color_drag_get_operation(info);
}

static void SDLCALL drop_ended(View *view, const DraggingInfo *info) {
	(void)info;
	to_favorites(view)->target = -1;
	view_set_needs_display(view);
}

static bool SDLCALL perform_drop(View *view, const DraggingInfo *info) {
	ColorFavoritesView *favorites = to_favorites(view);
	const int index = find_cell(view, dragging_info_get_location(info, view));
	SDL_Color color;
	if (index < 0 || !color_drag_read(info, &color)) return false;
	const bool moves = info->source == view && favorites->pressed >= 0 && color_drag_get_operation(info) == DRAG_OPERATION_GENERIC;
	if (moves) favorites->colors[favorites->pressed] = (SDL_Color){0};
	favorites->colors[index] = color;
	favorites->selected = index;
	send_change(favorites);
	return true;
}

static const DraggingDestination destination = {.types = DRAG_TYPE_COLOR, .entered = drop_updated, .updated = drop_updated, .exited = drop_ended, .ended = drop_ended, .perform = perform_drop};

// MARK: ---响应---
static bool SDLCALL touch_began(View *view, Touch *touch) {
	ColorFavoritesView *favorites = to_favorites(view);
	favorites->press_point = touch_get_location(touch, view);
	favorites->pressed = find_cell(view, favorites->press_point);
	return true;
}

static void SDLCALL touch_moved(View *view, Touch *touch) {
	static const DraggingSource source = {.within_application = DRAG_OPERATION_COPY | DRAG_OPERATION_GENERIC, .outside_application = DRAG_OPERATION_COPY | DRAG_OPERATION_DELETE, .ended = drag_ended};
	ColorFavoritesView *favorites = to_favorites(view);
	const SDL_FPoint point = touch_get_location(touch, view);
	const int index = favorites->pressed;
	if (index < 0 || !favorites->colors[index].a) return;
	if (SDL_fabsf(point.x - favorites->press_point.x) <= DRAG_DISTANCE && SDL_fabsf(point.y - favorites->press_point.y) <= DRAG_DISTANCE) return;
	// 开始拖动时会取消按住，drag_ended 还需要知道是哪一格。
	if (color_drag_begin(view, favorites->colors[index], point, &source)) favorites->pressed = index;
}

static void SDLCALL touch_cancelled(View *view, Touch *touch) {
	(void)touch;
	to_favorites(view)->pressed = -1;
}

static void SDLCALL touch_ended(View *view, Touch *touch) {
	ColorFavoritesView *favorites = to_favorites(view);
	const int index = favorites->pressed;
	favorites->pressed = -1;
	if (index < 0 || index != find_cell(view, touch_get_location(touch, view)) || !favorites->colors[index].a) return;
	favorites->selected = index;
	view_become_first_responder(view);
	view_set_needs_display(view);
	if (favorites->on_select) favorites->on_select(favorites, favorites->colors[index]);
}

static bool SDLCALL press_began(View *view, const KeyPress *press) {
	ColorFavoritesView *favorites = to_favorites(view);
	if (!view->is_first_responder || favorites->selected < 0 || (press->key != SDLK_BACKSPACE && press->key != SDLK_DELETE)) return false;
	if (!favorites->colors[favorites->selected].a) return true;
	favorites->colors[favorites->selected] = (SDL_Color){0};
	send_change(favorites);
	return true;
}

static const ViewResponder responder = {
	.touch_began = touch_began, .touch_moved = touch_moved, .touch_ended = touch_ended, .touch_cancelled = touch_cancelled,
	.accepts_first_mouse = view_always_accepts_first_mouse, .press_began = press_began, .dragging_destination = &destination
};

ColorFavoritesView *color_favorites_view_create(void) {
	ColorFavoritesView *favorites = calloc(1, sizeof *favorites);
	if (!favorites) return NULL;
	view_init(&favorites->base);
	favorites->base.view_class = &favorites_class;
	favorites->base.responder = &responder;
	favorites->base.focus_rule = FOCUS_ALWAYS;
	favorites->base.shows_focus_ring = false;
	favorites->selected = favorites->pressed = favorites->target = -1;
	view_manage_allocation(&favorites->base);
	return favorites;
}
