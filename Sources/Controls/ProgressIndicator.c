#include "ProgressIndicator.h"
#include "ControlDraw.h"
#include "Foundation/utils.h"
#include "Graphics/Renderer.h"
#include "View/ImageDraw.h"
#include "View/PathDraw.h"
#include <stdlib.h>

#define VALUE_ANIMATION ANIMATION_EASE_IN_OUT(0.5f)
#define DEFAULT_LENGTH 100.0f // 父视图的大小由内容决定时

// 以下从 macOS 27 的 NSProgressIndicator 的图层、动画和图片读取。
typedef struct Metrics {
	float bar_height, bar_frame_height; // 长条，以及它占的高度
	float spinner, ring;                // 转圈和圆环的直径
} Metrics;

static const Metrics metrics[CONTROL_SIZE_COUNT] = {
	[CONTROL_SIZE_REGULAR] = {8, 20, 32, 32}, [CONTROL_SIZE_SMALL] = {6, 12, 16, 16},
	[CONTROL_SIZE_MINI] = {6, 12, 10, 16}, [CONTROL_SIZE_LARGE] = {8, 20, 32, 32},
	[CONTROL_SIZE_EXTRA_LARGE] = {8, 20, 32, 32}
};

#define EMPTY_LENGTH 4.8f    // 进度为 0 时仍然露出一点
#define FILL_INSET 0.1f      // 填充向左偏移高度的多少
#define RING_WIDTH 5.0f
#define SPOKE_COUNT 8
#define SPOKE_WIDTH 0.125f   // 相对于直径
#define SPOKE_LENGTH 0.3125f
#define SPIN_STEPS 24        // 一圈分成多少步
#define SPIN_INTERVAL (SDL_MS_TO_NS(800) / SPIN_STEPS) // 0.8 秒一圈

// 来回移动的一段：每一趟移动 MOVE_TIME，再等到 PASS_TIME，下一趟左右相反。
#define PASS_TIME 0.95f
#define MOVE_TIME 0.83f
#define PILL_START -44.0f    // 左边缘从哪里开始
#define PILL_END 4.0f        // 到离右端多远为止

static const Metrics *get_metrics(const ProgressIndicator *indicator) {
	return &metrics[indicator->control_size];
}

static bool is_moving(const ProgressIndicator *indicator) {
	return indicator->indeterminate && indicator->animating;
}

// MARK: ---布局---
static Size SDLCALL fitting_size(View *view, float width, float height) {
	(void)width;
	(void)height;
	const ProgressIndicator *indicator = TO_VIEW(view, ProgressIndicator);
	const Metrics *m = get_metrics(indicator);
	if (indicator->style == PROGRESS_INDICATOR_STYLE_BAR) return (Size){DEFAULT_LENGTH, m->bar_frame_height};
	float diameter = indicator->indeterminate ? m->spinner : m->ring;
	return (Size){diameter, diameter};
}

static float SDLCALL get_min_width(View *view) {
	return TO_VIEW(view, ProgressIndicator)->style == PROGRESS_INDICATOR_STYLE_BAR ? 0 : fitting_size(view, 0, 0).width;
}

static float SDLCALL get_min_height(View *view) {
	return fitting_size(view, 0, 0).height;
}

// MARK: ---长条---
static SDL_Color get_gray(bool dark, float opacity) {
	Uint8 level = dark ? 255 : 0;
	return (SDL_Color){level, level, level, (Uint8)SDL_lroundf(opacity * 255)};
}

static SDL_Color get_fill_color(const ProgressIndicator *indicator, const ViewDrawContext *ctx) {
	Uint8 level = indicator->style == PROGRESS_INDICATOR_STYLE_BAR ? 170 : 185;
	return view_window_is_active(ctx) ? color_resolve(COLOR_ACCENT, ctx->dark) : (SDL_Color){level, level, level, 255};
}

typedef struct Key {
	float time, value;
} Key;

static float interpolate(const Key *keys, int count, float time) {
	for (int i = 1; i < count; i++) {
		if (time <= keys[i].time) return keys[i - 1].value + (keys[i].value - keys[i - 1].value) * (time - keys[i - 1].time) / (keys[i].time - keys[i - 1].time);
	}
	return keys[count - 1].value;
}

#define INTERPOLATE(keys, time) interpolate(keys, (int)SDL_arraysize(keys), time)

static bool draw_pill(ProgressIndicator *indicator, SDL_FRect track, ViewDrawContext *ctx) {
	// 长度以秒为单位，其他的以移动的过程为单位。
	static const Key lengths[] = {{0, 80}, {0.008f, 80}, {0.174f, 200}, {0.747f, 200}, {MOVE_TIME, 80}};
	static const Key tails[] = {{0, 1}, {0.1f, 1}, {0.35f, 0}, {0.55f, 0}, {0.85f, 1}, {1, 1}};
	static const Key widths[] = {{0, 0.6f}, {0.05f, 1}, {0.818f, 1}, {1, 0.6f}}, heights[] = {{0, 1}, {0.05f, 0.7f}, {0.58f, 1}, {1, 1}};
	float time = (float)(indicator->elapsed % (Uint64)(PASS_TIME * 2 * SDL_NS_PER_SECOND)) / SDL_NS_PER_SECOND;
	bool returns = time >= PASS_TIME;
	time = SDL_min(returns ? time - PASS_TIME : time, MOVE_TIME);
	const float moved = time / MOVE_TIME;
	float x = PILL_START + (track.w - PILL_END - PILL_START) * animation_get_progress(ANIMATION_EASE_IN_OUT(1), moved);
	float width = INTERPOLATE(lengths, time) * INTERPOLATE(widths, moved), height = track.h * INTERPOLATE(heights, moved);
	if (returns) x = track.w - x - width;

	// 前端是实色，后面逐渐变淡。
	SDL_Color color = get_fill_color(indicator, ctx), tail = color;
	tail.a = (Uint8)SDL_lroundf(255 * INTERPOLATE(tails, moved));
	indicator->pill = (Gradient){
		.start = {returns ? 0 : 1, 0}, .end = {returns ? 1 : 0, 0}, .stop_count = 3, .stops = {{color, 0}, {color, 0.4f}, {tail, 1}}
	};
	View pill;
	view_init(&pill);
	pill.x = track.x + x;
	pill.y = track.y + (track.h - height) / 2;
	pill.width = width;
	pill.height = height;
	pill.corner_radius = (CornerRadii){height / 2, height / 2, height / 2, height / 2};
	pill.background = background_gradient(&indicator->pill);
	return view_draw_background(&pill, ctx);
}

static bool draw_bar(ProgressIndicator *indicator, ViewDrawContext ctx) {
	const View *view = &indicator->base;
	const float height = get_metrics(indicator)->bar_height;
	View track;
	view_init(&track);
	track.x = view->x;
	track.y = view->y + (view->height - height) / 2;
	track.width = view->width;
	track.height = height;
	track.corner_radius = (CornerRadii){height / 2, height / 2, height / 2, height / 2};
	track.background = background_color(get_gray(ctx.dark, ctx.dark ? 0.08f : 0.06f));
	track.border = (Border){.width = 0.5f, .color = get_gray(ctx.dark, ctx.dark ? 0.04f : 0.07f)};
	if (!view_draw_background(&track, &ctx)) return false;
	track.border.color.a = 0; // 填充盖住边框
	if (!view_clip_to_bounds(&track, &ctx)) return false;
	SDL_FRect bounds = {track.x, track.y, track.width, track.height};
	if (indicator->indeterminate) return draw_pill(indicator, bounds, &ctx);
	SDL_FRect fill = {bounds.x - height * FILL_INSET, bounds.y, SDL_max(EMPTY_LENGTH, bounds.w * indicator->position), height};
	return control_draw_shape(fill, height / 2, get_fill_color(indicator, &ctx), &ctx);
}

// MARK: ---圆形---
static SDL_FRect get_circle(const ProgressIndicator *indicator, float diameter) {
	const View *view = &indicator->base;
	return (SDL_FRect){view->x + (view->width - diameter) / 2, view->y + (view->height - diameter) / 2, diameter, diameter};
}

// 把 path 画到 bounds，unit 为 path 的坐标中 bounds 的边长。style 为 NULL 时填充。
static bool draw_path(PathCache *cache, const Path *path, float unit, const StrokeStyle *style, SDL_FRect bounds, SDL_Color color, ViewDrawContext *ctx) {
	const View area = {.x = bounds.x, .y = bounds.y, .width = bounds.w, .height = bounds.h};
	SDL_FRect rect;
	if (!path || !path_cache_update(cache, path, &area, (SDL_FRect){0, 0, unit, unit}, style, false, ctx, &rect)) return false;
	return !cache->mask.surface || image_draw_mask(ctx, cache->mask.surface, rect, color);
}

// 第 index 条的形状，从正上方开始顺时针排列，直径为 1。
static Path *create_spoke(int index) {
	const float radius = SPOKE_WIDTH / 2, angle = (float)index * 360 / SPOKE_COUNT - 90;
	const float x = SDL_cosf(angle * SDL_PI_F / 180), y = SDL_sinf(angle * SDL_PI_F / 180);
	const float outer = 0.5f - radius, inner = 0.5f - SPOKE_LENGTH + radius;
	Path *path = path_create();
	if (!path) return NULL;
	path_add_arc(path, 0.5f + x * outer, 0.5f + y * outer, radius, angle - 90, 180);
	path_add_arc(path, 0.5f + x * inner, 0.5f + y * inner, radius, angle + 90, 180);
	path_close(path);
	return path;
}

static bool draw_spinner(ProgressIndicator *indicator, ViewDrawContext *ctx) {
	static Path *paths[SPOKE_COUNT]; // 一直保留，所有转圈共用
	const SDL_FRect bounds = get_circle(indicator, get_metrics(indicator)->spinner);
	const int step = (int)(indicator->elapsed / SPIN_INTERVAL % SPIN_STEPS);
	for (int i = 0; i < SPOKE_COUNT; i++) {
		// 每一条先用 3 步变深，再逐渐变浅，后一条比前一条晚 3 步。
		static const Key opacities[] = {{0, 0.549f}, {21, 0.059f}, {SPIN_STEPS, 0.549f}};
		int age = (step - i * SPIN_STEPS / SPOKE_COUNT + SPIN_STEPS) % SPIN_STEPS;
		SDL_Color color = get_gray(ctx->dark, INTERPOLATE(opacities, (float)age));
		if (i % 2 == 0) { // 横和竖的直接画圆角矩形
			float x = i == 2 ? 1 - SPOKE_LENGTH : i == 6 ? 0 : 0.5f - SPOKE_WIDTH / 2, y = i == 4 ? 1 - SPOKE_LENGTH : i == 0 ? 0 : 0.5f - SPOKE_WIDTH / 2;
			float width = i % 4 ? SPOKE_LENGTH : SPOKE_WIDTH, height = i % 4 ? SPOKE_WIDTH : SPOKE_LENGTH;
			SDL_FRect rect = {bounds.x + x * bounds.w, bounds.y + y * bounds.h, width * bounds.w, height * bounds.h};
			if (!control_draw_shape(rect, SPOKE_WIDTH * bounds.w / 2, color, ctx)) return false;
			continue;
		}
		if (!paths[i]) paths[i] = create_spoke(i);
		if (!draw_path(&indicator->caches[i / 2], paths[i], 1, NULL, bounds, color, ctx)) return false;
	}
	return true;
}

static bool draw_ring(ProgressIndicator *indicator, ViewDrawContext *ctx) {
	static Path *paths[2]; // 两种直径，从正上方开始顺时针一圈
	const float diameter = get_metrics(indicator)->ring;
	const SDL_FRect bounds = get_circle(indicator, diameter);
	const float position = SDL_clamp(indicator->position, 0.0f, 1.0f);
	View track;
	view_init(&track);
	track.x = bounds.x;
	track.y = bounds.y;
	track.width = track.height = diameter;
	track.corner_radius = (CornerRadii){diameter / 2, diameter / 2, diameter / 2, diameter / 2};
	track.border = (Border){.width = RING_WIDTH, .color = position < 1 ? get_gray(ctx->dark, ctx->dark ? 0.102f : 0.051f) : get_fill_color(indicator, ctx)};
	if (!view_draw_background(&track, ctx)) return false;
	if (position <= 0 || position >= 1) return true;
	Path **path = &paths[diameter < 32];
	if (!*path) {
		*path = path_create();
		if (*path) path_add_arc(*path, diameter / 2, diameter / 2, (diameter - RING_WIDTH) / 2, -90, 360);
	}
	const StrokeStyle style = {.width = RING_WIDTH, .cap = LINE_CAP_ROUND, .trim_end = position};
	return draw_path(indicator->caches, *path, diameter, &style, bounds, get_fill_color(indicator, ctx), ctx);
}

// MARK: ---绘制---
static float get_fraction(const ProgressIndicator *indicator) {
	double range = indicator->max_value - indicator->min_value;
	return range > 0 ? (float)SDL_clamp((indicator->value - indicator->min_value) / range, 0.0, 1.0) : 0;
}

static void SDLCALL prepare_draw(View *view) {
	ProgressIndicator *indicator = TO_VIEW(view, ProgressIndicator);
	indicator->position = get_fraction(indicator);
}

static void SDLCALL animatable(View *view, AnimatableList *list) {
	prepare_draw(view);
	animatable_add_number(list, &TO_VIEW(view, ProgressIndicator)->position);
}

static bool SDLCALL draw_content(const View *view, ViewDrawContext *ctx) {
	ProgressIndicator *indicator = (ProgressIndicator *)TO_VIEW(view, ProgressIndicator);
	if (indicator->indeterminate && !indicator->animating && !indicator->displayed_when_stopped) return true;
	if (view_is_drawing_to_screen()) indicator->displayed = true;
	if (is_moving(indicator) && view_is_drawing_to_screen()) {
		indicator->drawn = true;
		ctx->renderer->animating = true; // 重新看得见时，让主循环接着调用 update
	}
	if (indicator->style == PROGRESS_INDICATOR_STYLE_BAR) return draw_bar(indicator, *ctx);
	if (!indicator->caches) indicator->caches = SDL_calloc(SPOKE_COUNT / 2, sizeof *indicator->caches);
	if (!indicator->caches) return false;
	return indicator->indeterminate ? draw_spinner(indicator, ctx) : draw_ring(indicator, ctx);
}

static bool SDLCALL update(View *view, Uint64 now, Uint64 *next) {
	ProgressIndicator *indicator = TO_VIEW(view, ProgressIndicator);
	if (!is_moving(indicator) || !indicator->drawn) return false; // 看不见时停下，画出来之后继续
	if (!indicator->start_time) indicator->start_time = now;
	// 转圈只在换到下一步时更新，长条每次刷新都更新。
	const Uint64 interval = indicator->style == PROGRESS_INDICATOR_STYLE_SPINNING ? SPIN_INTERVAL : 1;
	const Uint64 elapsed = now - indicator->start_time, step = elapsed / interval;
	bool changed = step != indicator->elapsed / interval;
	view_request_update(next, interval > 1 ? indicator->start_time + (step + 1) * interval : now);
	indicator->elapsed = elapsed;
	if (changed) indicator->drawn = false;
	return changed;
}

static void SDLCALL get_accessibility(const View *view, AccessibilityElement *element) {
	const ProgressIndicator *indicator = TO_VIEW(view, ProgressIndicator);
	bool busy = indicator->indeterminate && indicator->style == PROGRESS_INDICATOR_STYLE_SPINNING;
	element->role = busy ? ACCESSIBILITY_ROLE_BUSY_INDICATOR : ACCESSIBILITY_ROLE_PROGRESS_INDICATOR;
	element->value = indicator->indeterminate ? 0 : indicator->value;
	element->min_value = indicator->min_value;
	element->max_value = indicator->max_value;
	element->enabled = true;
}

// MARK: ---LifeCycle---
static void clear_caches(ProgressIndicator *indicator) {
	for (int i = 0; indicator->caches && i < SPOKE_COUNT / 2; i++) path_cache_clear(&indicator->caches[i]);
	SDL_free(indicator->caches);
	indicator->caches = NULL;
}

void progress_indicator_deinit(ProgressIndicator *indicator) {
	if (indicator) clear_caches(indicator);
}

static void SDLCALL deinit_view(View *view) {
	progress_indicator_deinit(TO_VIEW(view, ProgressIndicator));
}

static const ViewClass indicator_class = {
	.fitting_size = fitting_size, .get_min_width = get_min_width, .get_min_height = get_min_height, .prepare_draw = prepare_draw, .draw_content = draw_content,
	.get_drawn_bounds = view_draws_nearby, .update = update, .animatable = animatable, .get_accessibility = get_accessibility, .deinit = deinit_view
};

void progress_indicator_set_value(ProgressIndicator *indicator, double value) {
	value = SDL_clamp(value, indicator->min_value, indicator->max_value);
	if (value == indicator->value) return;
	animation_begin(&indicator->base, indicator->displayed ? VALUE_ANIMATION : ANIMATION_NONE);
	indicator->value = value;
	animation_end();
	view_set_needs_display(&indicator->base);
}

void progress_indicator_set_indeterminate(ProgressIndicator *indicator, bool indeterminate) {
	indicator->indeterminate = indeterminate;
	view_set_needs_layout(&indicator->base); // 最小的转圈比圆环小
}

void progress_indicator_set_control_size(ProgressIndicator *indicator, ControlSize size) {
	indicator->control_size = size;
	view_set_needs_layout(&indicator->base);
}

void progress_indicator_set_min_value(ProgressIndicator *indicator, double min_value) {
	indicator->min_value = min_value;
	view_set_needs_display(&indicator->base);
}

void progress_indicator_set_max_value(ProgressIndicator *indicator, double max_value) {
	indicator->max_value = max_value;
	view_set_needs_display(&indicator->base);
}

void progress_indicator_set_displayed_when_stopped(ProgressIndicator *indicator, bool displayed_when_stopped) {
	indicator->displayed_when_stopped = displayed_when_stopped;
	view_set_needs_display(&indicator->base);
}

static void set_animating(ProgressIndicator *indicator, bool animating) {
	if (animating == indicator->animating) return;
	indicator->animating = animating;
	indicator->drawn = false;
	indicator->start_time = indicator->elapsed = 0;
	view_set_needs_display(&indicator->base);
}

void progress_indicator_start_animation(ProgressIndicator *indicator) {
	set_animating(indicator, true);
}

void progress_indicator_stop_animation(ProgressIndicator *indicator) {
	set_animating(indicator, false);
}

void progress_indicator_init(ProgressIndicator *indicator, ProgressIndicatorStyle style) {
	*indicator = (ProgressIndicator){.style = style, .indeterminate = true, .max_value = 100, .displayed_when_stopped = true};
	view_init(&indicator->base);
	indicator->base.view_class = &indicator_class;
	if (style == PROGRESS_INDICATOR_STYLE_BAR) indicator->base.sizing_rule_horizontal = SIZING_RULE_GROW;
}

ProgressIndicator *progress_indicator_create(ProgressIndicatorStyle style) {
	ProgressIndicator *indicator = calloc(1, sizeof *indicator);
	if (!indicator) return NULL;
	progress_indicator_init(indicator, style);
	view_manage_allocation(&indicator->base);
	return indicator;
}
