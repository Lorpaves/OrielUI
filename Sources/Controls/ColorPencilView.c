#include "ColorPencilView.h"
#include <stdlib.h>

// 以下从 macOS 27 的 NSColorPickerPencilView 的 _calculateFrameForPencil:atRow:column: 中读取，铅笔的形状自己画。
#define WIDTH 226.0f
#define HEIGHT 243.0f
#define TOP 24.0f          // 上面为名称
#define ROW_COUNT 4.55319f // 高度相当于几行，最下面一行露出一部分
#define RAISE_RATIO 0.4f   // 升高行距的多少
#define RAISE_TIME 0.12f   // 秒
#define PENCIL_WIDTH 19.0f // 以下为默认大小时的，随宽度放大
#define TIP_HEIGHT 28.0f   // 笔尖和木头的部分
#define CORNER_RADIUS 8.0f
#define NAME_SIZE 11.0f

enum { COLUMN_COUNT = 12, PENCIL_ROWS = PENCIL_COUNT / COLUMN_COUNT };

static ColorPencilView *to_pencils(const View *view) {
	return TO_VIEW(view, ColorPencilView);
}

// MARK: ---位置---
static float get_pitch(const View *view) {
	return (view->height - TOP) / ROW_COUNT;
}

static SDL_FPoint get_tip(const ColorPencilView *pencils, int index) {
	const View *view = &pencils->base;
	const float column = (float)(index % COLUMN_COUNT), row = (float)(index / COLUMN_COUNT);
	return (SDL_FPoint){view->x + SDL_roundf(column * view->width / COLUMN_COUNT), view->y + TOP + (row - pencils->raised[index] * RAISE_RATIO) * get_pitch(view)};
}

// 前面的一行盖住后面的。
static int find_pencil(const ColorPencilView *pencils, SDL_FPoint point) {
	const View *view = &pencils->base;
	if (point.x < view->x || point.x >= view->x + view->width || point.y >= view->y + view->height) return -1;
	const int column = SDL_min((int)((point.x - view->x) * COLUMN_COUNT / view->width), COLUMN_COUNT - 1);
	for (int row = PENCIL_ROWS - 1; row >= 0; row--) {
		const int index = row * COLUMN_COUNT + column;
		if (point.y >= get_tip(pencils, index).y) return index;
	}
	return -1;
}

static Size SDLCALL fitting_size(View *view, float width, float height) {
	(void)view, (void)width, (void)height;
	return (Size){WIDTH, HEIGHT};
}

static bool SDLCALL layout_subviews(View *view, LayoutStep step) {
	View *name = &to_pencils(view)->name.base;
	if (step != LAYOUT_POSITION) return true;
	view_layout_in(name, (SDL_FRect){view->x + (view->width - name->width) / 2, view->y, name->width, name->height});
	return true;
}

// MARK: ---绘制---
static SDL_Color shade(SDL_Color color, float amount) {
	const float target = amount > 0 ? 255 : 0, part = SDL_fabsf(amount);
	const Uint8 parts[] = {color.r, color.g, color.b};
	Uint8 result[3];
	for (int i = 0; i < 3; i++) result[i] = (Uint8)SDL_lroundf((float)parts[i] + (target - (float)parts[i]) * part);
	return (SDL_Color){result[0], result[1], result[2], 255};
}

static bool draw_pencil(ColorPencilView *pencils, int index, ViewDrawContext *ctx) {
	static ControlSymbol symbols[] = {
		{.data = "M7.6 .6Q9.5 -.4 11.4 .6L14.1 11.2Q9.5 12.8 4.9 11.2Z", .size = {PENCIL_WIDTH, TIP_HEIGHT}},
		{.data = "M4.9 11.2Q9.5 12.8 14.1 11.2L19 27.4Q15.8 26.2 12.7 27.2Q9.5 26 6.3 27.2Q3.2 26.2 0 27.4Z", .size = {PENCIL_WIDTH, TIP_HEIGHT}},
		{.data = "M10.4 .3L11.4 .6L14.1 11.2L19 27.4Q15.8 26.2 13.2 27.1L12 11.7Z", .size = {PENCIL_WIDTH, TIP_HEIGHT}}
	};
	static const SDL_Color wood = {230, 213, 176, 255}, shadow = {120, 90, 40, 46};
	const SDL_Color color = named_color_get_color(&pencil_colors[index]);
	const SDL_FPoint tip = get_tip(pencils, index);
	const float scale = pencils->base.width / WIDTH;
	const SDL_FRect rect = {tip.x, tip.y, PENCIL_WIDTH * scale, TIP_HEIGHT * scale};
	const float top = tip.y + rect.h - 1.5f * scale;
	// 圆柱的明暗，绘制时按地址区分，不能使用局部变量。
	pencils->bodies[index] = (Gradient){.end = {1, 0}, .stop_count = 5, .stops = {{shade(color, -0.45f), 0}, {shade(color, -0.1f), 0.3f}, {shade(color, 0.25f), 0.62f}, {shade(color, 0), 0.75f}, {shade(color, -0.35f), 1}}};
	const View body = {.x = tip.x, .y = top, .width = rect.w, .height = SDL_max(pencils->base.y + pencils->base.height - top, 0), .opacity = 1, .background = background_gradient(&pencils->bodies[index])};
	const SDL_Color colors[] = {color, wood, shadow};
	if (!view_draw_background(&body, ctx)) return false;
	for (int i = 0; i < 3; i++) if (!control_draw_symbol(&symbols[i], rect, colors[i], &pencils->caches[i], ctx)) return false;
	return true;
}

static bool SDLCALL draw_content(const View *view, ViewDrawContext *ctx) {
	ColorPencilView *pencils = to_pencils(view);
	ViewDrawContext inner = *ctx;
	const View area = {.x = view->x, .y = view->y, .width = view->width, .height = view->height, .opacity = 1, .corner_radius = {0, 0, CORNER_RADIUS, CORNER_RADIUS}};
	if (!view_clip_to_bounds(&area, &inner)) return false;
	for (int i = 0; i < PENCIL_COUNT; i++) if (!draw_pencil(pencils, i, &inner)) return false;
	return true;
}

// 匀速升高和放下，途中可以改变方向。
static bool SDLCALL update(View *view, Uint64 now, Uint64 *next) {
	ColorPencilView *pencils = to_pencils(view);
	const float elapsed = pencils->update_time && now > pencils->update_time ? SDL_min((float)(now - pencils->update_time) / SDL_NS_PER_SECOND, 0.05f) : 1 / 120.0f;
	bool moving = false;
	for (int i = 0; i < PENCIL_COUNT; i++) {
		const float target = i == pencils->hovered || i == pencils->selected ? 1 : 0, step = elapsed / RAISE_TIME, before = pencils->raised[i];
		pencils->raised[i] = before < target ? SDL_min(before + step, target) : SDL_max(before - step, target);
		moving |= pencils->raised[i] != before;
	}
	pencils->update_time = moving ? now : 0;
	if (moving) view_request_update(next, now);
	return moving;
}

static void SDLCALL deinit_view(View *view) {
	ColorPencilView *pencils = to_pencils(view);
	for (int i = 0; i < 3; i++) control_clear_symbol(&pencils->caches[i]);
}

static const ViewClass pencils_class = {.fitting_size = fitting_size, .layout_subviews = layout_subviews, .draw_content = draw_content, .update = update, .deinit = deinit_view};

// MARK: ---选择---
static void update_name(ColorPencilView *pencils) {
	const int shown = pencils->hovered >= 0 ? pencils->hovered : pencils->selected;
	const char *name = shown < 0 ? "" : named_color_get_name(&pencil_colors[shown]);
	if (SDL_strcmp(label_get_text(&pencils->name), name) != 0) label_set_text(&pencils->name, name);
	view_set_needs_display(&pencils->base);
}

static void hover(ColorPencilView *pencils, int index) {
	if (index == pencils->hovered) return;
	pencils->hovered = index;
	update_name(pencils);
}

// 之后不能再使用 pencils，on_select 中可能已经释放。
static void choose(ColorPencilView *pencils, int index) {
	if (index < 0 || index == pencils->selected) return;
	pencils->selected = index;
	update_name(pencils);
	if (pencils->on_select) pencils->on_select(pencils, named_color_get_color(&pencil_colors[index]));
}

void color_pencil_view_set_color(ColorPencilView *pencils, SDL_Color color) {
	const Uint32 rgb = (Uint32)color.r << 16 | (Uint32)color.g << 8 | color.b;
	pencils->selected = -1;
	for (int i = 0; i < PENCIL_COUNT; i++) if (pencil_colors[i].rgb == rgb) pencils->selected = i;
	update_name(pencils);
}

// MARK: ---响应---
static void SDLCALL hover_changed(View *view, SDL_FPoint location, bool inside) {
	ColorPencilView *pencils = to_pencils(view);
	hover(pencils, inside ? find_pencil(pencils, location) : -1);
}

static void SDLCALL touch_moved(View *view, Touch *touch) {
	ColorPencilView *pencils = to_pencils(view);
	const int index = find_pencil(pencils, touch_get_location(touch, view));
	hover(pencils, index);
	choose(pencils, index);
}

static bool SDLCALL touch_began(View *view, Touch *touch) {
	view_become_first_responder(view);
	touch_moved(view, touch);
	return true;
}

static void SDLCALL touch_ended(View *view, Touch *touch) {
	if (touch->type == TOUCH_DIRECT) hover(to_pencils(view), -1);
}

static bool SDLCALL press_began(View *view, const KeyPress *press) {
	ColorPencilView *pencils = to_pencils(view);
	if (!view->is_first_responder || press->modifiers & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI)) return false;
	const int dx = press->key == SDLK_RIGHT ? 1 : press->key == SDLK_LEFT ? -1 : 0, dy = press->key == SDLK_DOWN ? 1 : press->key == SDLK_UP ? -1 : 0;
	if (!dx && !dy) return false;
	const int from = SDL_max(pencils->selected, 0), column = from % COLUMN_COUNT + dx, row = from / COLUMN_COUNT + dy;
	if (pencils->selected < 0) choose(pencils, 0);
	else if (column >= 0 && column < COLUMN_COUNT && row >= 0 && row < PENCIL_ROWS) choose(pencils, row * COLUMN_COUNT + column);
	return true;
}

static const ViewResponder responder = {
	.touch_began = touch_began, .touch_moved = touch_moved, .touch_ended = touch_ended, .touch_cancelled = touch_ended, .hover = hover_changed,
	.accepts_first_mouse = view_always_accepts_first_mouse, .press_began = press_began
};

ColorPencilView *color_pencil_view_create(void) {
	ColorPencilView *pencils = calloc(1, sizeof *pencils);
	if (!pencils) return NULL;
	view_init(&pencils->base);
	pencils->base.view_class = &pencils_class;
	pencils->base.responder = &responder;
	pencils->base.focus_rule = FOCUS_ALWAYS;
	pencils->base.shows_focus_ring = false;
	pencils->selected = pencils->hovered = -1;
	label_init(&pencils->name, "");
	label_set_font(&pencils->name, NAME_SIZE, FONT_WEIGHT_REGULAR);
	pencils->name.text_color = COLOR_LABEL;
	pencils->name.max_lines = 1;
	view_add_subview(&pencils->base, &pencils->name.base);
	view_manage_allocation(&pencils->base);
	return pencils;
}
