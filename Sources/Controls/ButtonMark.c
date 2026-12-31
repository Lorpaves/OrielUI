#include "ButtonMark.h"
#include "View/ImageDraw.h"
#include "View/PathDraw.h"

// 以下从 macOS 27 的 NSButton 的图层读取。
static const ButtonMarkMetrics metrics[CONTROL_SIZE_COUNT] = {
	[CONTROL_SIZE_REGULAR] = {16, 5.5f, 6, 13}, [CONTROL_SIZE_SMALL] = {14, 4.5f, 4, 11},
	[CONTROL_SIZE_MINI] = {12, 3.5f, 4, 9}, [CONTROL_SIZE_LARGE] = {18, 6.5f, 6, 13}
};

typedef struct Glyph {
	const char *check;   // 对勾，坐标以单位为 1 的左上角开始
	SDL_FPoint origin;   // 对勾的位置
	float scale;
	float dash, dot;     // 横线的长度和圆点的直径，都在正中
} Glyph;

#define REGULAR_CHECK "M3.871 9.5C4.288 9.5 4.613 9.346 4.835 9.016L9.569 1.882C9.728 1.648 9.793 1.414 9.793 1.203C9.793.622 9.342.187 8.74.187C8.333.187 8.073.332 7.823.724" \
	"L3.85 6.958L1.858 4.576C1.639 4.319 1.389 4.2 1.046 4.2C.444 4.2 0 4.638 0 5.226C0 5.492.075 5.712.303 5.971L2.943 9.077C3.194 9.37 3.491 9.5 3.871 9.5Z"
#define SMALL_CHECK "M3.502 8.5C3.88 8.5 4.173 8.361 4.374 8.062L8.658 1.608C8.801 1.396 8.86 1.184 8.86.993C8.86.467 8.452.074 7.908.074C7.539.074 7.304.205 7.078.56" \
	"L3.484 6.2L1.681 4.045C1.483 3.813 1.256 3.705.947 3.705C.402 3.705 0 4.101 0 4.633C0 4.874.068 5.072.274 5.307L2.662 8.117C2.89 8.382 3.158 8.5 3.502 8.5Z"
#define MINI_CHECK "M2.949 7.5C3.267 7.5 3.514 7.383 3.684 7.131L7.291 1.696C7.411 1.518 7.461 1.339 7.461 1.179C7.461.736 7.117.404 6.659.404C6.349.404 6.151.515 5.961.813" \
	"L2.934 5.563L1.416 3.748C1.249 3.553 1.058 3.462.797 3.462C.338 3.462 0 3.796 0 4.244C0 4.447.057 4.614.231 4.811L2.242 7.178C2.433 7.401 2.659 7.5 2.949 7.5Z"
#define DASH_HEIGHT 2.0f

static const Glyph glyphs[CONTROL_SIZE_COUNT] = {
	[CONTROL_SIZE_REGULAR] = {REGULAR_CHECK, {3, 3.5f}, 1, 6.5f, 5}, [CONTROL_SIZE_SMALL] = {SMALL_CHECK, {2.5f, 3}, 1, 6.5f, 5},
	[CONTROL_SIZE_MINI] = {MINI_CHECK, {2.5f, 2.5f}, 1, 5.5f, 4}, [CONTROL_SIZE_LARGE] = {REGULAR_CHECK, {3, 3.5f}, 1.2f, 8, 5}
};

const ButtonMarkMetrics *button_mark_get_metrics(ControlSize size) {
	return &metrics[size];
}

static bool draw_shape(SDL_FRect rect, float radius, SDL_Color color, ViewDrawContext *ctx) {
	View part = {
		.x = rect.x, .y = rect.y, .width = rect.w, .height = rect.h, .corner_radius = {radius, radius, radius, radius},
		.background = background_color(color), .opacity = 1
	};
	return view_draw_background(&part, ctx);
}

static bool draw_check(ControlSize size, SDL_FPoint origin, SDL_Color color, struct PathCache **cache, ViewDrawContext *ctx) {
	static Path *paths[CONTROL_SIZE_COUNT]; // 所有按钮共用，一直保留
	const Glyph *glyph = &glyphs[size];
	if (!paths[size]) paths[size] = path_create_svg(glyph->check);
	if (!*cache) *cache = SDL_calloc(1, sizeof **cache);
	if (!paths[size] || !*cache) return false;
	// 把大小为 1 的范围放大到 scale，就是按倍数缩放。
	const View area = {.x = origin.x + glyph->origin.x, .y = origin.y + glyph->origin.y, .width = glyph->scale, .height = glyph->scale};
	SDL_FRect rect;
	if (!path_cache_update(*cache, paths[size], &area, (SDL_FRect){0, 0, 1, 1}, NULL, false, ctx, &rect)) return false;
	return !(*cache)->mask.surface || image_draw_mask(ctx, (*cache)->mask.surface, rect, color);
}

bool button_mark_draw(const ButtonMark *mark, SDL_FPoint origin, struct PathCache **cache, ViewDrawContext *ctx) {
	const float length = metrics[mark->size].length;
	const Glyph *glyph = &glyphs[mark->size];
	// 关闭之后不用强调色，与开关不同。
	ControlFill fill = {
		.on = mark->state != CONTROL_STATE_OFF, .pressed = mark->pressed, .enabled = mark->enabled, .accented = mark->enabled && view_window_is_active(ctx)
	};
	SDL_FRect box = {origin.x, origin.y, length, length};
	if (!draw_shape(box, mark->round ? length / 2 : metrics[mark->size].corner_radius, control_get_fill_color(fill, ctx->dark), ctx)) return false;
	if (mark->state == CONTROL_STATE_OFF) return true;
	SDL_Color color = control_get_mark_color(fill, ctx->dark);
	if (mark->state == CONTROL_STATE_ON && !mark->round) return draw_check(mark->size, origin, color, cache, ctx);
	float width = mark->state == CONTROL_STATE_MIXED ? glyph->dash : glyph->dot, height = mark->state == CONTROL_STATE_MIXED ? DASH_HEIGHT : glyph->dot;
	return draw_shape((SDL_FRect){origin.x + (length - width) / 2, origin.y + (length - height) / 2, width, height}, height / 2, color, ctx);
}

void button_mark_clear_cache(struct PathCache **cache) {
	if (*cache) path_cache_clear(*cache);
	SDL_free(*cache);
	*cache = NULL;
}
