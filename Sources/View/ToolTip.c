#include "Graphics/Renderer.h"
#include "TextDraw.h"
#include "ViewInternal.h"

// 指针停在视图上时显示的提示，由自己画在窗口的最上面。

// 以下数值从 NSToolTipManager 中读取。
#define SHOW_DELAY SDL_MS_TO_NS(1500)
#define QUICK_DELAY SDL_MS_TO_NS(250) // 刚刚显示过其他提示时
#define QUICK_TIME SDL_MS_TO_NS(500)  // 消失之后多久以内算刚刚
#define FADE_DELAY SDL_MS_TO_NS(250)  // 离开之后，先保持不变再淡出
#define FADE_TIME SDL_MS_TO_NS(500)
#define FONT_SIZE 11.0f
#define MARGIN_X 6.0f
#define MARGIN_Y 3.0f
#define CORNER_RADIUS 5.0f
#define POINTER_DISTANCE 18.0f // 与指针的距离
// 以下从 NSToolTipStringDrawingLayoutManager 中读取，很长的文字接近黄金比例。
#define MIN_WRAP_WIDTH 250.0f
#define MAX_WRAP_WIDTH 500.0f
#define GOLDEN_RATIO 1.618034f
#define RATIO_TOLERANCE 0.0809015f
#define SHORT_LINE 0.33f // 最后一行不到这么宽时，加宽到能放进上一行

// 指针所在的、有提示的视图。
static struct {
	const View *root;
	View *view;    // 没有时为 NULL
	Uint64 due;    // 到这时显示
	bool waiting;  // 还没有显示。按下鼠标或按键之后为假，再次进入时才重新开始
	bool changed;  // view 已经销毁，需要重新查找
} pointed;

// 正在显示的提示，text 为 NULL 时没有。
static struct {
	View base;
	const View *root;
	char *text;
	TextLayout *layout;
	const TextLine *lines;
	int line_count;
	float height;
	Uint64 hidden_time; // 开始消失的时间，0 表示仍在显示
} shown;

static const View *last_root; // 上一个提示在哪个窗口中、什么时候消失
static Uint64 last_time;
static bool aborted; // 立即消失，下一次更新时记下时间

// MARK: ---排版---
static SDL_FPoint wrap(float width) {
	shown.lines = text_layout_wrap(shown.layout, width, 0, 0, &shown.line_count, &shown.height);
	SDL_FPoint size = {1, SDL_max(shown.height, 1)};
	for (int i = 0; i < shown.line_count; i++) size.x = SDL_max(size.x, shown.lines[i].width);
	return size;
}

static float get_ratio(SDL_FPoint size) {
	return size.x / size.y;
}

// 每一段最多两行，而且第二行都很短时，返回加宽多少能让它们变成一行，否则为 0。
static float get_short_line(float width) {
	float widest = 0;
	for (int i = 0, first = 0; i < shown.line_count; i++) {
		const TextLine *line = &shown.lines[i];
		bool ends = i + 1 == shown.line_count || shown.text[line->start_index + line->length - 1] == '\n';
		if (!ends) continue;
		if (i - first > 1) return 0;
		if (i > first) widest = SDL_max(widest, line->width);
		first = i + 1;
	}
	return widest / width <= SHORT_LINE ? widest : 0;
}

// 返回文字的大小，分行的结果在 shown 中。
static SDL_FPoint lay_out(void) {
	SDL_FPoint size = wrap(MIN_WRAP_WIDTH);
	if (shown.line_count <= 1) return size;
	SDL_FPoint natural = wrap(1e6f);
	// 按面积估计行数，得到宽度的范围，再逐步接近。
	float area = natural.x * natural.y, count = SDL_sqrtf(area / GOLDEN_RATIO) / natural.y, rounded = SDL_roundf(count);
	count = SDL_max(SDL_fabsf(count - rounded) < 0.125f ? rounded : SDL_floorf(count), 1);
	float low = SDL_max(area / (natural.y * count), MIN_WRAP_WIDTH), high = SDL_clamp(area / (natural.y * count) * 1.2f, low, MAX_WRAP_WIDTH);
	low = SDL_min(low, MAX_WRAP_WIDTH);
	if (low > MIN_WRAP_WIDTH && get_ratio(wrap(low)) >= GOLDEN_RATIO) low = MIN_WRAP_WIDTH;
	if (get_ratio(wrap(high)) <= GOLDEN_RATIO) high = SDL_clamp(natural.x, low, MAX_WRAP_WIDTH);
	float best = high, difference = SDL_fabsf(get_ratio(wrap(high)) - GOLDEN_RATIO);
	while (high - low >= 4 && difference >= RATIO_TOLERANCE) {
		float middle = (low + high) / 2, ratio = get_ratio(wrap(middle));
		if (ratio < GOLDEN_RATIO) low = middle;
		else high = middle;
		if (SDL_fabsf(ratio - GOLDEN_RATIO) >= difference) continue;
		best = middle;
		difference = SDL_fabsf(ratio - GOLDEN_RATIO);
	}
	size = wrap(best);
	float extra = get_short_line(size.x);
	return extra > 0 ? wrap(size.x + extra) : size;
}

// MARK: ---显示和消失---
static void clear_shown(void) {
	text_layout_destroy(shown.layout);
	SDL_free(shown.text);
	shown.layout = NULL;
	shown.text = NULL;
	shown.lines = NULL;
	shown.root = NULL;
	shown.line_count = 0;
	shown.hidden_time = 0;
	view_set_needs_display(NULL);
}

static bool is_shown(void) {
	return shown.text && !shown.hidden_time;
}

static void hide(Uint64 now) {
	if (!is_shown()) return;
	shown.hidden_time = now;
	last_root = shown.root;
	last_time = now;
}

void view_abort_tool_tip(void) {
	pointed.waiting = false;
	if (!is_shown()) return;
	last_root = shown.root;
	aborted = true;
	clear_shown();
}

static bool SDLCALL draw_text(const View *view, ViewDrawContext *ctx) {
	const TextBlock block = {
		.text = shown.text, .layout = shown.layout, .lines = shown.lines, .line_count = shown.line_count, .height = shown.height,
		.font = font_manager_get_font(FONT_SIZE, FONT_WEIGHT_REGULAR), .color = COLOR_LABEL
	};
	return text_block_draw(&block, view, ctx);
}

static const char *get_string(View *view, SDL_FPoint location) {
	bool custom = view->responder && view->responder->string_for_tool_tip;
	return custom ? view->responder->string_for_tool_tip(view, view_convert_from_root(view, location)) : view->tool_tip;
}

// location 为指针的位置。放在它的下面，放不下时放在上面，左右不超出窗口。
static void show(View *view, SDL_FPoint location) {
	static const ViewClass tool_tip_class = {.draw_content = draw_text, .draws_single_layer = true, .get_drawn_bounds = view_draws_nearby};
	const View *root = pointed.root;
	const char *text = get_string(view, location);
	pointed.waiting = false;
	if (!text || !*text || !pointed.view) return; // 回调中可能销毁了 view
	clear_shown();
	TTF_Font *font = font_manager_get_font(FONT_SIZE, FONT_WEIGHT_REGULAR);
	shown.text = font ? SDL_strdup(text) : NULL;
	shown.layout = shown.text ? text_layout_measure(NULL, shown.text, NULL, font, NULL) : NULL;
	if (!shown.layout) {
		clear_shown();
		return;
	}
	SDL_FPoint size = lay_out();
	View *base = &shown.base;
	view_init(base);
	shown.root = root;
	base->view_class = &tool_tip_class;
	base->padding = (EdgeInset){MARGIN_Y, MARGIN_Y, MARGIN_X, MARGIN_X};
	base->width = SDL_ceilf(size.x + MARGIN_X * 2);
	base->height = SDL_ceilf(size.y + MARGIN_Y * 2);
	base->corner_radius = (CornerRadii){CORNER_RADIUS, CORNER_RADIUS, CORNER_RADIUS, CORNER_RADIUS};
	base->background = background_material(material_get_dynamic(MATERIAL_SIDEBAR)); // NSVisualEffectMaterialToolTip 的数值与侧边栏相同
	base->border = (Border){.width = 0.5f, .color = color_create_dynamic((SDL_Color){0, 0, 0, 40}, (SDL_Color){255, 255, 255, 45})};
	base->shadow = (Shadow){.color = {0, 0, 0, 255}, .radius = 6, .offset_y = 2, .opacity = 0.2f};
	float right = root->x + root->width, bottom = root->y + root->height, tip = location.y + 1;
	base->x = SDL_max(location.x + base->width > right ? right - base->width - 1 : location.x, root->x);
	base->y = tip + POINTER_DISTANCE;
	if (base->y + base->height > bottom) base->y = SDL_max(tip - POINTER_DISTANCE - base->height, root->y);
}

// MARK: ---更新---
static bool is_inside(const View *view, const View *outer) {
	while (view && view != outer) view = view->parent;
	return outer && view;
}

static bool has_tool_tip(const View *view) {
	return (view->tool_tip && *view->tool_tip) || (view->responder && view->responder->string_for_tool_tip);
}

// 应用没有激活时不显示。
static bool is_application_active(const View *root) {
	return !view_get_window(root) || SDL_GetKeyboardFocus();
}

static void enter(const View *root, View *view, Uint64 now) {
	bool nested = is_shown() && is_inside(view, pointed.view); // 进入了里面的视图，没有离开外层的，立即换成里面的
	bool quick = last_time && last_root == root && now < last_time + QUICK_TIME;
	if (!nested && is_shown()) {
		quick = shown.root == root;
		hide(now);
	}
	pointed.root = root;
	pointed.view = view;
	pointed.changed = false;
	pointed.waiting = view != NULL;
	pointed.due = now + (nested ? 0 : quick ? QUICK_DELAY : SHOW_DELAY);
}

void view_update_tool_tip(View *root, Uint64 now, Uint64 *next) {
	if (aborted) last_time = now;
	aborted = false;
	View *view;
	SDL_FPoint location;
	if (view_get_pointed(root, &view, &location)) {
		while (view && !has_tool_tip(view)) view = view->parent;
		if (view && !is_application_active(root)) view = NULL;
		bool moved = pointed.root == root ? view != pointed.view || pointed.changed : view != NULL;
		if (moved) enter(root, view, now);
		if (pointed.waiting && pointed.root == root && now >= pointed.due) show(pointed.view, location);
	}
	if (pointed.waiting && pointed.root == root) view_request_update(next, SDL_max(pointed.due, now));
	if (!shown.hidden_time || shown.root != root) return;
	Uint64 start = shown.hidden_time + FADE_DELAY;
	if (now >= start + FADE_TIME) {
		clear_shown();
		return;
	}
	view_request_update(next, SDL_max(now, start));
	if (now <= start) return;
	shown.base.opacity = 1 - (float)(now - start) / (float)FADE_TIME;
	view_set_needs_display(NULL);
}

void view_forget_tool_tip(const View *view) {
	if (pointed.view == view) {
		pointed.view = NULL;
		pointed.waiting = false;
		pointed.changed = true;
	}
	if (pointed.root == view) pointed.root = NULL;
	if (last_root == view) last_root = NULL;
	if (shown.root == view) clear_shown();
}

const View *view_get_tool_tip(const char **text) {
	*text = shown.text;
	return shown.text ? &shown.base : NULL;
}

bool view_draw_tool_tip(const View *root, Renderer *renderer, bool dark) {
	return !shown.text || shown.root != root || view_build_list(&shown.base, renderer, (SDL_FPoint){0}, dark);
}
