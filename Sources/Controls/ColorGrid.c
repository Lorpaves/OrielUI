#include "ColorGrid.h"
#include "ControlDraw.h"
#include <stdlib.h>

// 以下从 macOS 27 的 NSColorPickerMatrixView 和它的 colorList 读取。
#define CELL_SIZE 18.0f
#define CORNER_RADIUS 5.0f
#define RING_WIDTH 5.0f
#define RING_RADIUS 8.0f

enum { COLUMN_COUNT = 12 };

static const Uint32 basic_colors[] = {0xFF2600, 0xFF9300, 0xFFFB00, 0x00F900, 0x00FDFF, 0x0433FF, 0xFF40FF, 0x942192, 0xAA7942, 0xFFFFFF, 0x919191, 0x000000};
static const Uint32 all_colors[] = { // 第一个为没有颜色
	0x000000, 0xFFFFFF, 0xEBEBEB, 0xD6D6D6, 0xC0C0C0, 0xAAAAAA, 0x929292, 0x7A7A7A, 0x606060, 0x444444, 0x232323, 0x000000,
	0x00364A, 0x001E57, 0x11053B, 0x2E073E, 0x3C081B, 0x5C0700, 0x5A1C00, 0x583400, 0x553D00, 0x666100, 0x4F5503, 0x263E0F,
	0x004D65, 0x002E7A, 0x1A0A53, 0x450E59, 0x561029, 0x831100, 0x7C2A00, 0x7A4A00, 0x785700, 0x8D8600, 0x6F7608, 0x38571A,
	0x006D8F, 0x0042AA, 0x2C1376, 0x61177C, 0x791A3E, 0xB51A00, 0xAD3E00, 0xA96800, 0xA77B00, 0xC4BC00, 0x9AA60E, 0x4F7A28,
	0x008CB4, 0x0056D6, 0x371A94, 0x7B219F, 0x9A244F, 0xE32400, 0xD95000, 0xD58400, 0xD29D00, 0xF5EC00, 0xC3D117, 0x669C35,
	0x00A3D7, 0x0061FF, 0x4D22B3, 0x9929BD, 0xB92D5D, 0xFF4013, 0xFF6A00, 0xFFAA00, 0xFEC700, 0xFFFC41, 0xD9EB37, 0x77BB41,
	0x00C7FC, 0x3A88FE, 0x5E30EB, 0xBE38F3, 0xE63B7A, 0xFF6251, 0xFF8647, 0xFFB43F, 0xFECB3E, 0xFFF76B, 0xE4EF65, 0x96D35F,
	0x53D5FD, 0x74A7FE, 0x874EFE, 0xD357FE, 0xED719E, 0xFF8C82, 0xFFA57D, 0xFFC677, 0xFFD877, 0xFFF995, 0xEBF38F, 0xB1DD8C,
	0x94E3FE, 0xA8C6FE, 0xB18CFE, 0xE392FE, 0xF4A4C0, 0xFFB5AF, 0xFFC4AB, 0xFFD9A8, 0xFFE4A8, 0xFFFBB9, 0xF2F7B7, 0xCCE8B5,
	0xCAF0FE, 0xD4E3FE, 0xD9CAFE, 0xF1C9FE, 0xF9D3E0, 0xFFDAD8, 0xFFE2D6, 0xFFECD5, 0xFFF2D5, 0xFEFCDD, 0xF8FADB, 0xE0EDD4
};

static const char colors_key;

SDL_Color color_grid_get_color(const ColorGrid *grid, int index) {
	return index >= 0 && index < grid->color_count ? grid->colors[index] : (SDL_Color){0};
}

static SDL_FRect get_cell(const ColorGrid *grid, int index) {
	const View *view = &grid->base;
	return (SDL_FRect){view->x + (float)(index % grid->column_count) * CELL_SIZE, view->y + (float)(index / grid->column_count) * CELL_SIZE, CELL_SIZE, CELL_SIZE};
}

static int find_color(const ColorGrid *grid, SDL_FPoint location) {
	const View *view = &grid->base;
	if (!view_contains(view, location)) return -1;
	const int column = (int)((location.x - view->x) / CELL_SIZE), index = (int)((location.y - view->y) / CELL_SIZE) * grid->column_count + column;
	return column < grid->column_count && index < grid->color_count ? index : -1;
}

static void highlight(ColorGrid *grid, int index) {
	if (index != grid->highlighted) view_set_needs_display(&grid->base);
	grid->highlighted = index;
}

// MARK: ---绘制---
static Size SDLCALL fitting_size(View *view, float width, float height) {
	(void)width, (void)height;
	const ColorGrid *grid = TO_VIEW(view, ColorGrid);
	return (Size){(float)grid->column_count * CELL_SIZE, (float)((grid->color_count + grid->column_count - 1) / grid->column_count) * CELL_SIZE};
}

static bool draw_part(SDL_FRect rect, CornerRadii radii, SDL_Color color, float border, ViewDrawContext *ctx) {
	const View part = {
		.x = rect.x, .y = rect.y, .width = rect.w, .height = rect.h, .opacity = 1, .corner_radius = radii,
		.background = background_color(border > 0 ? (SDL_Color){0} : color), .border = {.width = border, .color = border > 0 ? color : (SDL_Color){0}}
	};
	return view_draw_background(&part, ctx);
}

// 表示没有颜色的红线，从左下到右上。
static bool draw_slash(const ColorGrid *grid, SDL_FRect rect, ViewDrawContext *ctx) {
	static ControlSymbol slash = {.data = "M1 11L11 1", .size = {12, 12}, .stroke = 1.6f};
	return control_draw_symbol(&slash, (SDL_FRect){rect.x + 3, rect.y + 3, 12, 12}, (SDL_Color){255, 59, 48, 255}, &((ColorGrid *)grid)->slash_cache, ctx);
}

static void SDLCALL deinit_grid(View *view) {
	control_clear_symbol(&TO_VIEW(view, ColorGrid)->slash_cache);
}

static bool SDLCALL draw_content(const View *view, ViewDrawContext *ctx) {
	const ColorGrid *grid = TO_VIEW(view, ColorGrid);
	const int rows = (grid->color_count + grid->column_count - 1) / grid->column_count;
	for (int i = 0; i < grid->color_count; i++) {
		const int column = i % grid->column_count, row = i / grid->column_count;
		const bool left = !column, right = column == grid->column_count - 1, top = !row, bottom = row == rows - 1;
		const CornerRadii radii = {left && top ? CORNER_RADIUS : 0, right && top ? CORNER_RADIUS : 0, left && bottom ? CORNER_RADIUS : 0, right && bottom ? CORNER_RADIUS : 0};
		const bool empty = !grid->colors[i].a;
		if (!draw_part(get_cell(grid, i), radii, empty ? (SDL_Color){255, 255, 255, 255} : grid->colors[i], 0, ctx)) return false;
		if (empty && !draw_slash(grid, get_cell(grid, i), ctx)) return false;
	}
	const CornerRadii radii = {CORNER_RADIUS, CORNER_RADIUS, CORNER_RADIUS, CORNER_RADIUS};
	return draw_part((SDL_FRect){view->x, view->y, view->width, view->height}, radii, color_create_dynamic((SDL_Color){0, 0, 0, 32}, (SDL_Color){255, 255, 255, 32}), 1, ctx);
}

// 指针下面的颜色外面有一圈白色，可以超出边缘。
static bool SDLCALL draw_above(const View *view, ViewDrawContext *ctx) {
	const ColorGrid *grid = TO_VIEW(view, ColorGrid);
	if (grid->highlighted < 0) return true;
	const SDL_FRect cell = get_cell(grid, grid->highlighted);
	const View ring = {
		.x = cell.x - RING_WIDTH, .y = cell.y - RING_WIDTH, .width = cell.w + RING_WIDTH * 2, .height = cell.h + RING_WIDTH * 2, .opacity = 1,
		.corner_radius = {RING_RADIUS, RING_RADIUS, RING_RADIUS, RING_RADIUS}, .border = {.width = RING_WIDTH, .color = {255, 255, 255, 255}},
		.shadow = {.color = {0, 0, 0, 255}, .radius = 3, .opacity = 0.35f}
	};
	SDL_Color color = grid->colors[grid->highlighted];
	if (!color.a) color = (SDL_Color){255, 255, 255, 255};
	return view_draw_shadow(&ring, ctx) && control_draw_shape(cell, 0, color, ctx) && (grid->colors[grid->highlighted].a || draw_slash(grid, cell, ctx)) && view_draw_background(&ring, ctx);
}

static const ViewClass grid_class = {.fitting_size = fitting_size, .draw_content = draw_content, .draw_above = draw_above, .get_drawn_bounds = view_draws_nearby, .deinit = deinit_grid};

// MARK: ---响应---
static void track(ColorGrid *grid, const Touch *touch) {
	const int before = grid->highlighted, index = find_color(grid, touch_get_location(touch, &grid->base));
	highlight(grid, index);
	if (index >= 0 && index != before && grid->on_change) grid->on_change(grid, grid->colors[index]);
}

static bool SDLCALL touch_began(View *view, Touch *touch) {
	ColorGrid *grid = TO_VIEW(view, ColorGrid);
	grid->tracking = true;
	grid->highlighted = -1; // 悬停时已经突出显示，按下仍然算一次改变
	track(grid, touch);
	return true;
}

static void SDLCALL touch_moved(View *view, Touch *touch) {
	track(TO_VIEW(view, ColorGrid), touch);
}

static void SDLCALL touch_cancelled(View *view, Touch *touch) {
	(void)touch;
	TO_VIEW(view, ColorGrid)->tracking = false;
	highlight(TO_VIEW(view, ColorGrid), -1);
}

static void SDLCALL touch_ended(View *view, Touch *touch) {
	ColorGrid *grid = TO_VIEW(view, ColorGrid);
	const int index = find_color(grid, touch_get_location(touch, view));
	grid->tracking = false;
	if (touch->type == TOUCH_DIRECT) highlight(grid, -1);
	if (index >= 0 && grid->on_select) grid->on_select(grid, grid->colors[index]);
}

static bool SDLCALL can_cancel_tracking(View *view, const Touch *touch, bool vertical) {
	(void)view, (void)touch, (void)vertical;
	return false;
}

static void SDLCALL hover(View *view, SDL_FPoint location, bool inside) {
	ColorGrid *grid = TO_VIEW(view, ColorGrid);
	if (!grid->tracking) highlight(grid, inside ? find_color(grid, location) : -1);
}

static const ViewResponder responder = {
	.touch_began = touch_began, .touch_moved = touch_moved, .touch_ended = touch_ended, .touch_cancelled = touch_cancelled, .can_cancel_tracking = can_cancel_tracking,
	.accepts_first_mouse = view_always_accepts_first_mouse, .hover = hover
};

ColorGrid *color_grid_create(const SDL_Color *colors, int count, int column_count) {
	ColorGrid *grid = calloc(1, sizeof *grid);
	if (!grid) return NULL;
	View *base = &grid->base;
	view_init(base);
	view_manage_allocation(base);
	base->view_class = &grid_class;
	base->responder = &responder;
	grid->highlighted = -1;
	SDL_Color system[SDL_arraysize(all_colors)];
	if (!colors) {
		const Uint32 *source = count ? basic_colors : all_colors;
		const bool all = !count;
		count = (int)(count ? SDL_arraysize(basic_colors) : SDL_arraysize(all_colors));
		for (int i = 0; i < count; i++) system[i] = (SDL_Color){(Uint8)(source[i] >> 16), (Uint8)(source[i] >> 8), (Uint8)source[i], 255};
		if (all) system[0] = (SDL_Color){0};
		colors = system;
		if (column_count <= 0) column_count = COLUMN_COUNT;
	}
	grid->column_count = SDL_max(column_count, 1);
	grid->colors = view_copy_associated_value(base, &colors_key, colors, (size_t)count * sizeof *colors);
	if (!grid->colors) {
		view_release(base);
		return NULL;
	}
	grid->color_count = count;
	return grid;
}
