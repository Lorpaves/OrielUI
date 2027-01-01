#include "review_demo.h"
#include "window_demo.h"
#include "Platform/SystemGlass.h"
#include "Foundation/math.h"
#include <SDL3_image/SDL_image.h>

enum {
	STAGE_WIDTH = 440, STAGE_HEIGHT = 420, SLOWDOWN = 10,
	MAX_BOXES = 80, MAX_LABELS = 56, MAX_BUTTONS = 16, MAX_GLASSES = 8, MAX_CONTROLS = 3, MAX_IMAGES = 8, MAX_SHAPES = 4, MAX_PLACED = 160,
	GRID_ITEM_COUNT = 3000, MAX_GRID_ITEMS = GRID_ITEM_COUNT + 200
};

typedef struct ReviewPage {
	const char *name;
	char *title, *action, *expected;
	void (*create)(ReviewDemo *review);
} ReviewPage;

struct ReviewDemo {
	Renderer *renderer;
	View *root, column, header, title_box, stage, footer;
	Label title, action, expected;
	Button previous, next, controls[MAX_CONTROLS];
	int page;
	bool *layout_dirty;
	SDL_Color info_color;

	// 以下为当前一页的内容，换页时全部释放。
	View boxes[MAX_BOXES];
	Label labels[MAX_LABELS];
	Button buttons[MAX_BUTTONS];
	GlassEffectView glasses[MAX_GLASSES];
	Image images[MAX_IMAGES];
	Shape shapes[MAX_SHAPES];
	Path *paths[MAX_SHAPES]; // 由 shapes 借用
	TextField fields[2];
	TableView table;
	ScrollView scroll;
	GridView grid;
	int color_count, colors[MAX_GRID_ITEMS]; // 网格最后一个分区中每一项的颜色
	Menu *menus[4];
	int menu_count;
	char *rows[12];
	int row_count;
	GlassEffectContainerView container;
	int image_count, box_count, label_count, button_count, glass_count, control_count, placed_count;
	struct { View *view; SDL_FPoint position; } placed[MAX_PLACED]; // 位置相对于父视图
	View *detached; // 从 stage 中移除，还没有销毁的视图
	Label *info;
	char info_text[96], title_text[48];
	bool dark, changed, translucent;
	int clicks, spacing, step; // step 为融合进行到哪一步

	SDL_FPoint grabbed; // 按下的位置，相对于拖动的视图
	bool slow;
	Uint64 real_time, shown_time;
};

static ReviewDemo *current; // 拖动和布局时使用

// MARK: ---放置---
static bool SDLCALL layout_placed(View *view, LayoutStep step) {
	for (int i = 0; step == LAYOUT_POSITION && i < current->placed_count; i++) {
		View *child = current->placed[i].view;
		if (child->parent != view) continue;
		child->x = view->x + current->placed[i].position.x;
		child->y = view->y + current->placed[i].position.y;
	}
	return true;
}

static const ViewClass placed_class = {.layout_subviews = layout_placed};

static void place(ReviewDemo *review, View *parent, View *view, float x, float y) {
	SDL_assert(review->placed_count < MAX_PLACED);
	review->placed[review->placed_count].view = view;
	review->placed[review->placed_count++].position = (SDL_FPoint){x, y};
	view_add_subview(parent, view);
}

static SDL_FPoint *find_position(ReviewDemo *review, const View *view) {
	for (int i = 0; i < review->placed_count; i++) {
		if (review->placed[i].view == view) return &review->placed[i].position;
	}
	return NULL;
}

static void request_layout(ReviewDemo *review) {
	view_set_needs_layout(&review->stage);
	*review->layout_dirty = true;
}

static void set_size(View *view, float width, float height) {
	view->sizing_rule_horizontal = view->sizing_rule_vertical = SIZING_RULE_FIXED;
	view->width = width;
	view->height = height;
}

static View *add_box(ReviewDemo *review, SDL_FRect frame, float radius, SDL_Color color) {
	SDL_assert(review->box_count < MAX_BOXES);
	View *box = &review->boxes[review->box_count++];
	view_init(box);
	set_size(box, frame.w, frame.h);
	box->corner_radius = (CornerRadii){radius, radius, radius, radius};
	box->background = background_color(color);
	box->alignment_x = box->alignment_y = 0.5f;
	place(review, &review->stage, box, frame.x, frame.y);
	return box;
}

static Label *create_text(ReviewDemo *review, char *text, float size, SDL_Color color) {
	SDL_assert(review->label_count < MAX_LABELS);
	Label *label = &review->labels[review->label_count++];
	label_init(label, text);
	label_set_font(label, size, FONT_WEIGHT_BOLD);
	label->text_color = color;
	return label;
}

static GlassEffectView *add_glass(ReviewDemo *review, View *parent, SDL_FRect frame, float radius, char *title) {
	SDL_assert(review->glass_count < MAX_GLASSES);
	GlassEffectView *glass = &review->glasses[review->glass_count++];
	glass_effect_view_init(glass);
	View *view = &glass->base;
	set_size(view, frame.w, frame.h);
	view->corner_radius = (CornerRadii){radius, radius, radius, radius};
	view->alignment_x = view->alignment_y = 0.5f;
	if (title) view_add_subview(view, &create_text(review, title, 16, (SDL_Color){0, 0, 0, 255})->base);
	place(review, parent, view, frame.x, frame.y);
	return glass;
}

static Button *add_glass_button(ReviewDemo *review, SDL_FRect frame, char *title, SDL_Color tint) {
	SDL_assert(review->button_count < MAX_BUTTONS);
	Button *button = &review->buttons[review->button_count++];
	button_init(button, title);
	button_set_bezel_style(button, BEZEL_STYLE_GLASS);
	button->glass.tint_color = tint;
	label_set_font(&button->label, 15, FONT_WEIGHT_BOLD);
	set_size(&button->base, frame.w, frame.h);
	button->base.padding.left = button->base.padding.right = 0;
	place(review, &review->stage, &button->base, frame.x, frame.y);
	return button;
}

// 说明现在的数值，画在内容下面。
static void add_info(ReviewDemo *review, float x, float y) {
	review->info = create_text(review, review->info_text, 14, current->info_color);
	place(review, &review->stage, &review->info->base, x, y);
}

static void update_info(ReviewDemo *review) {
	label_set_text(review->info, review->info_text);
	request_layout(review);
}

static void add_control(ReviewDemo *review, char *title, void (SDLCALL *action)(Button *, void *)) {
	SDL_assert(review->control_count < MAX_CONTROLS);
	Button *button = &review->controls[review->control_count++];
	button_set_title(button, title);
	button_set_action(button, action, review, NULL);
	view_set_hidden(button_as_view(button), false);
}

static void SDLCALL toggle_slow(Button *button, void *context) {
	ReviewDemo *review = context;
	review->slow = !review->slow;
	button_set_title(button, review->slow ? "慢放：10 倍" : "慢放：关");
	*review->layout_dirty = true;
}

// 几条颜色鲜艳的渐变，named 为真时上面有文字，用来看清玻璃后面的内容。
static void add_background(ReviewDemo *review, float height, bool named) {
	static const Gradient gradients[] = {
		{.end = {1, 1}, .stop_count = 2, .stops = {{.color = {255, 94, 58, 255}}, {.color = {255, 204, 0, 255}}}},
		{.end = {1, 1}, .stop_count = 2, .stops = {{.color = {52, 199, 89, 255}}, {.color = {0, 122, 255, 255}}}},
		{.end = {1, 1}, .stop_count = 2, .stops = {{.color = {88, 86, 214, 255}}, {.color = {255, 45, 85, 255}}}},
		{.end = {1, 1}, .stop_count = 2, .stops = {{.color = {30, 34, 60, 255}}, {.color = {120, 190, 255, 255}}}}
	};
	static char *const names[] = {"🌋 火山 Volcano", "🌿 森林 Forest", "🌸 晚霞 Sunset", "🌊 大海 Ocean"};
	int count = (int)SDL_arraysize(gradients);
	float step = (height + 10) / (float)count;
	for (int i = 0; i < count; i++) {
		View *bar = add_box(review, (SDL_FRect){0, step * (float)i, STAGE_WIDTH, step - 10}, 18, (SDL_Color){0});
		bar->background = background_gradient(&gradients[i]);
		if (named) view_add_subview(bar, &create_text(review, names[i], 28, (SDL_Color){255, 255, 255, 255})->base);
	}
}

// MARK: ---拖动---
static void update_gap(ReviewDemo *review);
static void set_drop_icons(ReviewDemo *review, float opacity);

static void SDLCALL drag_glass(GestureRecognizer *pan) {
	ReviewDemo *review = pan->userdata;
	const View *view = pan->view;
	SDL_FPoint *position = find_position(review, view);
	if (!position) return;
	if (pan->state == GESTURE_BEGAN) review->grabbed = (SDL_FPoint){pan->location.x - pan->translation.x - view->x, pan->location.y - pan->translation.y - view->y};
	position->x = SDL_clamp(pan->location.x - review->grabbed.x - review->stage.x, 0, STAGE_WIDTH - view->width);
	position->y = SDL_clamp(pan->location.y - review->grabbed.y - review->stage.y, 0, STAGE_HEIGHT - view->height);
	if (review->container.base.parent) {
		set_drop_icons(review, 1);
		update_gap(review);
	}
	request_layout(review);
}

static void make_draggable(ReviewDemo *review, View *view) {
	GestureRecognizer *pan = view_add_pan_gesture(view, drag_glass);
	if (!pan) return;
	pan->userdata = review;
	pan->cancels_touches_in_view = false; // 拖动时仍然是按下的样子
}

// MARK: ---1 按压---
static void SDLCALL count_click(Button *button, void *context) {
	(void)button;
	ReviewDemo *review = context;
	SDL_snprintf(review->info_text, sizeof review->info_text, "已点击 %d 次。按住后拖到外面再松开，不算点击", ++review->clicks);
	update_info(review);
}

static void create_press(ReviewDemo *review) {
	add_background(review, 330, false);
	const SDL_Color none = {0}, blue = {0, 122, 255, 255};
	const struct { SDL_FRect frame; char *title; SDL_Color tint; } items[] = {
		{{20, 18, 44, 44}, "♥", none}, {{92, 18, 110, 44}, "确定", none}, {{230, 18, 110, 44}, "保存", blue}, {{368, 18, 52, 44}, "＋", blue},
		{{70, 103, 300, 44}, "很宽的按钮", none}
	};
	for (size_t i = 0; i < SDL_arraysize(items); i++) {
		Button *button = add_glass_button(review, items[i].frame, items[i].title, items[i].tint);
		button_set_action(button, count_click, review, NULL);
	}
	add_glass(review, &review->stage, (SDL_FRect){120, 182, 200, 136}, 36, "玻璃面板，也能按")->effect_is_interactive = true;
	Button *push = &review->buttons[review->button_count++];
	button_init(push, "普通按钮，用来对比：不会放大");
	button_set_action(push, count_click, review, NULL);
	place(review, &review->stage, &push->base, 0, 346);
	SDL_strlcpy(review->info_text, "已点击 0 次。按住后拖到外面再松开，不算点击", sizeof review->info_text);
	add_info(review, 0, 384);
	add_control(review, "慢放：关", toggle_slow);
}

// MARK: ---2 融合---
static void update_gap(ReviewDemo *review) {
	float nearest = 1e6f;
	for (int i = 0; i < review->glass_count; i++) {
		for (int k = i + 1; k < review->glass_count; k++) {
			const SDL_FPoint *a = find_position(review, &review->glasses[i].base), *b = find_position(review, &review->glasses[k].base);
			float x = a->x - b->x, y = a->y - b->y;
			nearest = SDL_min(nearest, SDL_sqrtf(x * x + y * y) - review->glasses[i].base.width);
		}
	}
	float spacing = (float)review->spacing;
	const char *state = nearest <= 0 ? "已重叠" : nearest < spacing / 2 ? "已连上" : nearest < spacing ? "互相凸起" : "分开";
	SDL_snprintf(review->info_text, sizeof review->info_text, "最近相距 %d 点：%s。小于 %d 时凸起，小于 %d 时连上",
		(int)SDL_lroundf(SDL_max(nearest, 0)), state, review->spacing, review->spacing / 2);
	update_info(review);
}

static void set_drop_icons(ReviewDemo *review, float opacity) {
	for (int i = 0; i < 3; i += 2) review->glasses[i].base.first_child->opacity = opacity; // 合成一块后只留下中间的图标
}

// 依次为分开、连上、合成一整块。
static void SDLCALL advance_merge(Button *button, void *context) {
	ReviewDemo *review = context;
	static char *const titles[] = {"靠近", "合成一块", "分开"};
	const float distances[] = {144, 77, 0};
	review->step = (review->step + 1) % 3;
	button_set_title(button, titles[review->step]);
	animation_begin(&review->stage, ANIMATION_BOUNCY);
	for (int i = 0; i < 3; i++) {
		*find_position(review, &review->glasses[i].base) = (SDL_FPoint){184 + (float)(i - 1) * distances[review->step], 170};
	}
	set_drop_icons(review, review->step == 2 ? 0 : 1);
	update_gap(review);
	animation_end();
}

static void SDLCALL cycle_spacing(Button *button, void *context) {
	ReviewDemo *review = context;
	static char *const titles[] = {"融合距离：0", "融合距离：24", "融合距离：48"};
	review->spacing = review->spacing >= 48 ? 0 : review->spacing + 24;
	button_set_title(button, titles[review->spacing / 24]);
	glass_effect_container_view_set_spacing(&review->container, (float)review->spacing);
	update_gap(review);
}

static void create_merge(ReviewDemo *review) {
	add_background(review, 380, true);
	glass_effect_container_view_init(&review->container);
	View *group = &review->container.base;
	set_size(group, STAGE_WIDTH, 380);
	group->view_class = &placed_class;
	place(review, &review->stage, group, 0, 0);
	review->spacing = 24;
	glass_effect_container_view_set_spacing(&review->container, 24);
	static char *const names[] = {"♥", "★", "♪"};
	for (int i = 0; i < 3; i++) {
		GlassEffectView *drop = add_glass(review, group, (SDL_FRect){40 + (float)i * 144, 170, 72, 72}, 36, names[i]);
		drop->effect_is_interactive = true;
		drop->effect.tint_amount = 0;
		make_draggable(review, &drop->base);
	}
	add_info(review, 0, 394);
	update_gap(review);
	add_control(review, "靠近", advance_merge);
	add_control(review, "融合距离：24", cycle_spacing);
	add_control(review, "慢放：关", toggle_slow);
}

// MARK: ---3 折射---
static void SDLCALL resize_lenses(Button *button, void *context) {
	ReviewDemo *review = context;
	review->changed = !review->changed;
	button_set_title(button, review->changed ? "变大" : "变小");
	animation_begin(&review->stage, ANIMATION_BOUNCY);
	for (int i = 0; i < 2; i++) {
		View *lens = &review->glasses[i].base;
		lens->width = review->changed ? 110 : 200;
		lens->height = review->changed ? 50 : 130;
		float radius = review->changed ? 25 : 40;
		lens->corner_radius = (CornerRadii){radius, radius, radius, radius};
	}
	request_layout(review);
	animation_end();
}

static void create_lens(ReviewDemo *review) {
	const SDL_Color colors[] = {{255, 90, 80, 255}, {80, 190, 110, 255}, {60, 130, 250, 255}, {255, 200, 60, 255}};
	for (int i = 0; i < 4; i++) add_box(review, (SDL_FRect){(float)(i % 2) * 220, (float)(i / 2) * 210, 220, 210}, 0, colors[i]);
	for (int i = 1; i < STAGE_WIDTH / 20; i++) add_box(review, (SDL_FRect){(float)i * 20 - 0.5f, 0, 1, STAGE_HEIGHT}, 0, (SDL_Color){0, 0, 0, 255});
	for (int i = 1; i < STAGE_HEIGHT / 20; i++) add_box(review, (SDL_FRect){0, (float)i * 20 - 0.5f, STAGE_WIDTH, 1}, 0, (SDL_Color){0, 0, 0, 255});
	static char *const names[] = {"Regular", "Clear"};
	for (int i = 0; i < 2; i++) {
		GlassEffectView *lens = add_glass(review, &review->stage, (SDL_FRect){30 + (float)i * 180, 50 + (float)i * 190, 200, 130}, 40, names[i]);
		lens->effect.style = i ? GLASS_STYLE_CLEAR : GLASS_STYLE_REGULAR;
		lens->effect.tint_amount = 0;
		make_draggable(review, &lens->base);
	}
	add_control(review, "变小", resize_lenses);
}

// MARK: ---4 染色和文字颜色---
static void set_dyes(ReviewDemo *review) {
	animation_begin(&review->stage, ANIMATION_EASE_IN_OUT(0.3f));
	for (int i = 0; i < review->button_count; i++) {
		GlassEffect *glass = &review->buttons[i].glass;
		glass->dark = review->dark;
		if (glass->tint_color.a) glass->tint_color.a = review->translucent ? 128 : 255;
	}
	animation_end();
}

static void SDLCALL toggle_dark_dyes(Button *button, void *context) {
	ReviewDemo *review = context;
	review->dark = !review->dark;
	button_set_title(button, review->dark ? "外观：深色" : "外观：浅色");
	set_dyes(review);
	request_layout(review);
}

static void SDLCALL toggle_translucent(Button *button, void *context) {
	ReviewDemo *review = context;
	review->translucent = !review->translucent;
	button_set_title(button, review->translucent ? "染色：半透明" : "染色：不透明");
	set_dyes(review);
	request_layout(review);
}

static void create_color(ReviewDemo *review) {
	add_background(review, STAGE_HEIGHT, false);
	static const struct { char *name; SDL_Color color; } dyes[] = {
		{"没有染色", {0}}, {"蓝", {0, 122, 255, 255}}, {"红", {255, 59, 48, 255}}, {"黄", {255, 204, 0, 255}},
		{"绿", {52, 199, 89, 255}}, {"橙", {255, 149, 0, 255}}, {"紫", {175, 82, 222, 255}}, {"粉", {255, 45, 85, 255}},
		{"浅蓝", {170, 210, 255, 255}}, {"浅粉", {255, 190, 210, 255}}, {"浅绿", {180, 240, 190, 255}}, {"灰", {142, 142, 147, 255}},
		{"白", {255, 255, 255, 255}}, {"黑", {0, 0, 0, 255}}, {"深蓝", {20, 40, 120, 255}}, {"棕", {128, 80, 40, 255}}
	};
	for (int i = 0; i < (int)SDL_arraysize(dyes); i++) {
		add_glass_button(review, (SDL_FRect){12 + (float)(i % 4) * 107, 27 + (float)(i / 4) * 107.5f, 95, 44}, dyes[i].name, dyes[i].color);
	}
	add_control(review, "外观：浅色", toggle_dark_dyes);
	add_control(review, "染色：不透明", toggle_translucent);
}

// MARK: ---5 色调---
static void set_tints(ReviewDemo *review) {
	animation_begin(&review->stage, ANIMATION_EASE_IN_OUT(0.3f));
	for (int i = 0; i < review->glass_count; i++) {
		GlassEffect *effect = &review->glasses[i].effect;
		effect->dark = review->dark;
		TO_VIEW(review->glasses[i].base.first_child, Label)->text_color = glass_get_content_color(effect);
	}
	animation_end();
}

static void SDLCALL toggle_dark_tints(Button *button, void *context) {
	ReviewDemo *review = context;
	review->dark = !review->dark;
	button_set_title(button, review->dark ? "外观：深色" : "外观：浅色");
	set_tints(review);
	request_layout(review);
}

static void update_system_tint(ReviewDemo *review) {
	SDL_snprintf(review->info_text, sizeof review->info_text, "跟随系统，现在是 %.2f", system_glass_get_tint_amount());
	update_info(review);
}

static void create_tint(ReviewDemo *review) {
	add_background(review, STAGE_HEIGHT, true);
	GlassEffectView *system = add_glass(review, &review->stage, (SDL_FRect){20, 40, 400, 130}, 36, NULL);
	review->info = create_text(review, review->info_text, 18, (SDL_Color){0, 0, 0, 255});
	view_add_subview(&system->base, &review->info->base);
	update_system_tint(review);
	static char *const names[] = {"0", "0.25", "0.5", "0.75", "1"};
	for (int i = 0; i < 5; i++) {
		add_glass(review, &review->stage, (SDL_FRect){(float)i * 90, 235, 80, 140}, 28, names[i])->effect.tint_amount = (float)i * 0.25f;
	}
	add_control(review, "外观：浅色", toggle_dark_tints);
}

// MARK: ---6 毛玻璃---
static void create_material(ReviewDemo *review) {
	add_background(review, STAGE_HEIGHT, true);
	static char *const names[MATERIAL_KIND_COUNT] = {
		[MATERIAL_MENU] = "菜单 Menu", [MATERIAL_POPOVER] = "弹出面板 Popover", [MATERIAL_SIDEBAR] = "侧边栏 Sidebar", [MATERIAL_HEADER] = "标题行 Header",
		[MATERIAL_TITLEBAR] = "标题栏 Titlebar", [MATERIAL_HUD] = "悬浮面板 HUD", [MATERIAL_FULLSCREEN] = "全屏 Fullscreen"
	};
	for (int i = 0; i < MATERIAL_KIND_COUNT * 2; i++) {
		bool dark = i % 2;
		View *panel = add_box(review, (SDL_FRect){10 + (float)dark * 215, 8 + (float)(i / 2) * 59, 205, 50}, 12, (SDL_Color){0});
		panel->background = background_material(material_get((MaterialKind)(i / 2), dark));
		view_add_subview(panel, &create_text(review, names[i / 2], 14, dark ? (SDL_Color){255, 255, 255, 230} : (SDL_Color){0, 0, 0, 216})->base);
	}
}

// MARK: ---7 内阴影---
static void set_inner_shadows(ReviewDemo *review) {
	bool changed = review->changed;
	const Shadow shadows[] = {
		{.color = {0, 0, 0, 255}, .radius = 4, .opacity = 0.5f}, {.color = {0, 0, 0, 255}, .radius = 18, .opacity = 0.5f},
		{.color = {0, 0, 0, 255}, .radius = 8, .offset_y = changed ? -8 : 8, .opacity = 0.5f}, {.color = {0, 0, 0, 255}, .radius = 8, .offset_x = changed ? -8 : 8, .opacity = 0.5f},
		{.color = {220, 0, 60, 255}, .radius = 12, .opacity = 0.8f}, {.color = {0, 0, 60, 255}, .radius = 10, .offset_y = changed ? -6 : 6, .opacity = 0.6f}
	};
	for (int i = 0; i < (int)SDL_arraysize(shadows); i++) review->boxes[i].inner_shadow = shadows[i];
}

static void SDLCALL toggle_inner_shadows(Button *button, void *context) {
	(void)button;
	ReviewDemo *review = context;
	review->changed = !review->changed;
	animation_begin(&review->stage, ANIMATION_EASE_IN_OUT(0.6f));
	set_inner_shadows(review);
	animation_end();
}

static void create_inner_shadow(ReviewDemo *review) {
	static char *const names[] = {"模糊 4", "模糊 18", "向下偏移 8", "向右偏移 8", "红色", "边框以内"};
	for (int i = 0; i < 6; i++) {
		View *box = add_box(review, (SDL_FRect){10 + (float)(i % 2) * 220, 10 + (float)(i / 2) * 138, 200, 118}, 24, (SDL_Color){244, 246, 250, 255});
		view_add_subview(box, &create_text(review, names[i], 16, current->info_color)->base);
	}
	review->boxes[5].border = (Border){.width = 6, .color = {0, 122, 255, 255}};
	set_inner_shadows(review);
	add_control(review, "反转偏移的方向", toggle_inner_shadows);
}

// MARK: ---8 混合模式---
static void create_blend(ReviewDemo *review) {
	static char *const names[] = {
		"正常", "正片叠底", "滤色", "叠加", "变暗", "变亮", "颜色减淡", "颜色加深", "柔光", "强光", "差值", "排除", "色相", "饱和度", "颜色", "明度", "加深", "加亮"
	};
	static const Gradient rainbow = {.end = {0, 1}, .stop_count = 5, .stops = {
		{.color = {255, 59, 48, 255}}, {.color = {255, 204, 0, 255}}, {.color = {52, 199, 89, 255}}, {.color = {0, 122, 255, 255}}, {.color = {175, 82, 222, 255}}}};
	static const Gradient ink = {.end = {1, 0}, .stop_count = 4, .stops = {
		{.color = {0, 0, 0, 255}}, {.color = {200, 60, 40, 255}}, {.color = {128, 128, 128, 255}}, {.color = {255, 255, 255, 255}}}};
	for (int i = 0; i < (int)SDL_arraysize(names); i++) {
		float x = 2 + (float)(i % 5) * 89, y = 2 + (float)(i / 5) * 105;
		add_box(review, (SDL_FRect){x, y, 80, 74}, 10, (SDL_Color){0})->background = background_gradient(&rainbow);
		View *front = add_box(review, (SDL_FRect){x + 10, y + 10, 60, 54}, 10, (SDL_Color){0});
		front->background = background_gradient(&ink);
		front->blend_mode = (BlendMode)i;
		place(review, &review->stage, &create_text(review, names[i], 12, current->info_color)->base, x + 4, y + 78);
	}
}

// MARK: ---9 图片的九宫格和平铺---
static SDL_Surface *paint(int size, SDL_Color (*get_color)(float x, float y)) {
	SDL_Surface *surface = SDL_CreateSurface(size * 2, size * 2, SDL_PIXELFORMAT_RGBA32); // 按高分屏的精度
	for (int y = 0; surface && y < size * 2; y++) {
		for (int x = 0; x < size * 2; x++) {
			SDL_Color c = get_color(((float)x + 0.5f) / 2, ((float)y + 0.5f) / 2);
			SDL_WriteSurfacePixel(surface, x, y, c.r, c.g, c.b, c.a);
		}
	}
	return surface;
}

// 48 点的花边：四角是圆点，四边每 8 点一个小点，中间是浅色的斜纹。
static SDL_Color paint_frame(float x, float y) {
	float left = SDL_min(x, 48 - x), top = SDL_min(y, 48 - y), edge = SDL_min(left, top);
	if (SDL_sqrtf((left - 8) * (left - 8) + (top - 8) * (top - 8)) < 6.5f) return (SDL_Color){220, 50, 70, 255};
	if (left < 16 && top < 16 && edge < 3) return (SDL_Color){40, 60, 120, 255};
	if (edge < 3) return (SDL_Color){40, 60, 120, 255};
	float along = SDL_fmodf(left < top ? y : x, 8) - 4;
	if ((left >= 16 || top >= 16) && SDL_sqrtf((edge - 8) * (edge - 8) + along * along) < 2.5f) return (SDL_Color){240, 160, 30, 255};
	return SDL_fmodf(x + y, 8) < 4 ? (SDL_Color){255, 248, 230, 255} : (SDL_Color){250, 236, 205, 255};
}

// 40 点的聊天气泡，左下角有一个小尾巴。
static SDL_Color paint_bubble(float x, float y) {
	float dx = SDL_max(SDL_max(22 - x, x - 24), 0), dy = SDL_max(SDL_max(16 - y, y - 24), 0);
	bool inside = SDL_sqrtf(dx * dx + dy * dy) < 16 || (y > 26 && y < 40 && x > 2 + (40 - y) * 0.45f && x < 18 && (x - 2) * (x - 2) + (y - 26) * (y - 26) > 0);
	return inside ? (SDL_Color){30, 130, 255, 255} : (SDL_Color){30, 130, 255, 0};
}

static SDL_Color paint_checker(float x, float y) {
	return (x < 8) == (y < 8) ? (SDL_Color){205, 205, 210, 255} : (SDL_Color){255, 255, 255, 255};
}

// 24 点的鱼鳞纹，四边能接上。
static SDL_Color paint_scales(float x, float y) {
	SDL_Color colors[] = {{20, 120, 150, 255}, {60, 170, 190, 255}, {130, 215, 215, 255}};
	for (int row = 2; row >= -1; row--) {
		for (int column = -1; column < 3; column++) {
			float cx = (float)column * 24 + (row & 1 ? 0 : 12), cy = (float)row * 12;
			float d = SDL_sqrtf((x - cx) * (x - cx) + (y - cy) * (y - cy));
			if (y >= cy && d < 12.5f) return colors[d < 4 ? 2 : d < 8 ? 1 : 0];
		}
	}
	return colors[0];
}

static Image *add_image(ReviewDemo *review, SDL_FRect frame, int size, SDL_Color (*get_color)(float x, float y)) {
	SDL_assert(review->image_count < MAX_IMAGES);
	Image *image = &review->images[review->image_count++];
	image_init(image, NULL);
	image->surface = paint(size, get_color);
	image->natural_width = image->natural_height = size;
	image->fit = IMAGE_FIT_FILL;
	if (frame.w > 0) set_size(&image->base, frame.w, frame.h);
	place(review, &review->stage, &image->base, frame.x, frame.y);
	return image;
}

static void add_caption(ReviewDemo *review, char *text, float x, float y) {
	place(review, &review->stage, &create_text(review, text, 13, current->info_color)->base, x, y);
}

static void SDLCALL switch_resizing(Button *button, void *context) {
	ReviewDemo *review = context;
	review->translucent = !review->translucent;
	button_set_title(button, review->translucent ? "花边：平铺" : "花边：拉伸");
	review->images[2].resizing_mode = review->translucent ? IMAGE_RESIZING_TILE : IMAGE_RESIZING_STRETCH;
	request_layout(review);
}

static void SDLCALL resize_images(Button *button, void *context) {
	(void)button;
	ReviewDemo *review = context;
	review->changed = !review->changed;
	animation_begin(&review->stage, ANIMATION_EASE_IN_OUT(0.8f));
	for (int i = 1; i < 3; i++) set_size(&review->images[i].base, review->changed ? 100 : 165, review->changed ? 64 : 100);
	for (int i = 4; i < 6; i++) set_size(&review->images[i].base, review->changed ? 120 : 210, review->changed ? 60 : 96);
	request_layout(review);
	animation_end();
}

static void SDLCALL change_message(Button *button, void *context) {
	(void)button;
	static char *const messages[] = {"你好", "你好，周末有空吗？", "你好，周末有空吗？天气不错，我们可以去公园走走，顺便试试那家新开的面馆。"};
	ReviewDemo *review = context;
	animation_begin(&review->stage, ANIMATION_SNAPPY);
	Label *message = TO_VIEW(review->images[3].base.first_child, Label);
	review->clicks = (review->clicks + 1) % 3;
	label_set_text(message, messages[review->clicks]);
	request_layout(review);
	animation_end();
}

static void create_image(ReviewDemo *review) {
	add_image(review, (SDL_FRect){4, 26, 48, 48}, 48, paint_frame);
	add_caption(review, "原图", 14, 80);
	add_image(review, (SDL_FRect){80, 0, 165, 100}, 48, paint_frame);
	add_caption(review, "直接拉伸：四角变形", 80, 106);
	Image *frame = add_image(review, (SDL_FRect){268, 0, 165, 100}, 48, paint_frame);
	frame->cap_insets = (EdgeInset){16, 16, 16, 16};
	add_caption(review, "九宫格：四角不变", 268, 106);

	Image *bubble = add_image(review, (SDL_FRect){0, 142, 0, 0}, 40, paint_bubble);
	bubble->cap_insets = (EdgeInset){.top = 17, .bottom = 17, .left = 23, .right = 17};
	bubble->base.padding = (EdgeInset){.top = 10, .bottom = 10, .left = 20, .right = 14};
	bubble->base.max_width = 330;
	Label *message = create_text(review, "你好", 16, (SDL_Color){255, 255, 255, 255});
	view_add_subview(&bubble->base, &message->base);

	for (int i = 0; i < 2; i++) {
		Image *pattern = add_image(review, (SDL_FRect){(float)i * 225, 270, 210, 96}, i ? 24 : 16, i ? paint_scales : paint_checker);
		pattern->resizing_mode = IMAGE_RESIZING_TILE;
		pattern->base.corner_radius = (CornerRadii){14, 14, 14, 14};
		add_caption(review, i ? "平铺：24 点的鱼鳞纹" : "平铺：16 点的方格", (float)i * 225, 372);
	}
	add_control(review, "花边：拉伸", switch_resizing);
	add_control(review, "加长文字", change_message);
	add_control(review, "改变大小", resize_images);
}

// MARK: ---10 深色模式---
static void update_theme(ReviewDemo *review) {
	SDL_snprintf(review->info_text, sizeof review->info_text, "系统现在是%s，这里显示的是%s",
		SDL_GetSystemTheme() == SDL_SYSTEM_THEME_DARK ? "深色" : "浅色", view_is_dark(review->root) ? "深色" : "浅色");
	update_info(review);
}

static void SDLCALL cycle_appearance(Button *button, void *context) {
	ReviewDemo *review = context;
	static char *const titles[] = {"外观：跟随系统", "外观：浅色", "外观：深色"};
	Appearance next = (Appearance)((review->root->appearance + 1) % 3);
	button_set_title(button, titles[next]);
	animation_begin(review->root, ANIMATION_EASE_IN_OUT(0.35f));
	review->root->appearance = next;
	update_theme(review);
	animation_end();
}

static void place_field(ReviewDemo *review, View *parent, int index, float x, float y, const char *text) {
	TextField *field = &review->fields[index];
	text_field_init(field, text);
	text_field_set_placeholder(field, "提示文字");
	field->base.sizing_rule_horizontal = SIZING_RULE_FIXED;
	field->base.width = 205;
	place(review, parent, &field->base, x, y);
}

static void add_field(ReviewDemo *review, int index, float x, float y, const char *text) {
	place_field(review, &review->stage, index, x, y, text);
}

static void create_dark(ReviewDemo *review) {
	review->root->appearance = APPEARANCE_INHERIT;
	const struct { char *text; SDL_Color color; } texts[] = {
		{"主要文字 Label", COLOR_LABEL}, {"次要文字 Secondary", COLOR_SECONDARY_LABEL}, {"更淡的文字 Tertiary", COLOR_TERTIARY_LABEL}, {"链接 Link", COLOR_LINK}
	};
	for (int i = 0; i < 4; i++) place(review, &review->stage, &create_text(review, texts[i].text, 16, texts[i].color)->base, 0, (float)i * 27);

	Button *push = &review->buttons[review->button_count++], *disabled = &review->buttons[review->button_count++];
	button_init(push, "普通按钮");
	place(review, &review->stage, &push->base, 235, 0);
	button_init(disabled, "已禁用");
	disabled->enabled = false;
	place(review, &review->stage, &disabled->base, 330, 0);
	add_field(review, 0, 235, 38, "");
	add_field(review, 1, 235, 74, "输入框中的文字");

	const SDL_Color colors[] = {
		COLOR_ACCENT, SYSTEM_COLOR(RED), SYSTEM_COLOR(ORANGE), SYSTEM_COLOR(YELLOW), SYSTEM_COLOR(GREEN), SYSTEM_COLOR(MINT), SYSTEM_COLOR(CYAN),
		SYSTEM_COLOR(BLUE), SYSTEM_COLOR(INDIGO), SYSTEM_COLOR(PURPLE), SYSTEM_COLOR(PINK), SYSTEM_COLOR(BROWN), SYSTEM_COLOR(GRAY)
	};
	for (int i = 0; i < (int)SDL_arraysize(colors); i++) add_box(review, (SDL_FRect){(float)i * 34, 120, 26, 26}, 13, colors[i]);

	// 列表：选中的行用强调色，没有焦点时用灰色，分隔线很淡。
	static char *const rows[] = {"选中的行", "没有焦点时选中的行", "普通的行"};
	View *list = add_box(review, (SDL_FRect){0, 162, 205, 108}, 12, COLOR_WINDOW_BACKGROUND);
	list->border = (Border){.width = 1, .color = COLOR_SEPARATOR};
	for (int i = 0; i < 3; i++) {
		View *row = add_box(review, (SDL_FRect){6, 168 + (float)i * 33, 193, 30}, 7, i == 0 ? COLOR_SELECTED_CONTENT : i == 1 ? COLOR_UNEMPHASIZED_SELECTION : (SDL_Color){0});
		view_add_subview(row, &create_text(review, rows[i], 14, i ? COLOR_LABEL : (SDL_Color){255, 255, 255, 255})->base);
	}
	View *card = add_box(review, (SDL_FRect){235, 162, 205, 108}, 12, color_create_dynamic((SDL_Color){255, 243, 205, 255}, (SDL_Color){66, 54, 22, 255}));
	view_add_subview(card, &create_text(review, "自己的一对颜色", 15, color_create_dynamic((SDL_Color){120, 80, 0, 255}, (SDL_Color){255, 214, 120, 255}))->base);

	// 毛玻璃和液态玻璃也跟随外观。
	static const Gradient gradient = {.end = {1, 0.6f}, .stop_count = 3, .stops = {{.color = {255, 94, 58, 255}}, {.color = {52, 199, 89, 255}}, {.color = {0, 122, 255, 255}}}};
	add_box(review, (SDL_FRect){0, 286, STAGE_WIDTH, 92}, 16, (SDL_Color){0})->background = background_gradient(&gradient);
	View *panel = add_box(review, (SDL_FRect){20, 304, 185, 56}, 14, (SDL_Color){0});
	panel->background = background_material(material_get_dynamic(MATERIAL_MENU));
	view_add_subview(panel, &create_text(review, "毛玻璃", 16, COLOR_LABEL)->base);
	add_glass_button(review, (SDL_FRect){235, 310, 185, 44}, "玻璃按钮", (SDL_Color){0});
	add_info(review, 0, 392);
	update_theme(review);
	add_control(review, "外观：跟随系统", cycle_appearance);
}

// MARK: ---11 右键菜单---
static void SDLCALL show_choice(MenuItem *item) {
	ReviewDemo *review = current;
	SDL_snprintf(review->info_text, sizeof review->info_text, "选择了：%s", menu_item_get_title(item));
	update_info(review);
}

static void SDLCALL toggle_choice(MenuItem *item) {
	item->state = item->state == MENU_ITEM_ON ? MENU_ITEM_OFF : MENU_ITEM_ON;
	show_choice(item);
}

static Menu *add_menu(ReviewDemo *review) {
	Menu *menu = menu_create();
	if (menu) review->menus[review->menu_count++] = menu;
	return menu;
}

static void SDLCALL pop_up_below(Button *button, void *context) {
	ReviewDemo *review = context;
	View *base = &button->base;
	menu_pop_up(review->menus[button == &review->buttons[1]], base, (SDL_FPoint){base->x, base->y + base->height + 4});
}

static int SDLCALL count_rows(TableView *table) {
	return ((ReviewDemo *)table->userdata)->row_count;
}

static View *SDLCALL create_row(TableView *table, int row) {
	ReviewDemo *review = table->userdata;
	View *cell = view_create();
	Label *label = label_create(review->rows[row]);
	cell->padding = (EdgeInset){.left = 10, .top = 6};
	view_add_subview(cell, &label->base);
	view_release(&label->base);
	return cell;
}

// 菜单针对右键点击的那一行，不一定是选中的行。
static void SDLCALL update_row_menu(Menu *menu) {
	bool clicked = current->table.clicked_row >= 0;
	for (MenuItem *item = menu->first_item; item; item = item->next) item->enabled = clicked;
}

static void SDLCALL duplicate_row(MenuItem *item) {
	(void)item;
	ReviewDemo *review = current;
	int row = review->table.clicked_row;
	if (review->row_count == (int)SDL_arraysize(review->rows)) return;
	SDL_memmove(&review->rows[row + 1], &review->rows[row], (size_t)(review->row_count++ - row) * sizeof *review->rows);
	animation_begin(&review->table.base, ANIMATION_SMOOTH);
	table_view_insert_rows(&review->table, row + 1, 1);
	animation_end();
	show_choice(item);
}

static void SDLCALL delete_row(MenuItem *item) {
	ReviewDemo *review = current;
	int row = review->table.clicked_row;
	SDL_memmove(&review->rows[row], &review->rows[row + 1], (size_t)(--review->row_count - row) * sizeof *review->rows);
	animation_begin(&review->table.base, ANIMATION_SMOOTH);
	table_view_remove_rows(&review->table, row, 1);
	animation_end();
	show_choice(item);
}

static void SDLCALL cycle_menu_appearance(Button *button, void *context) {
	ReviewDemo *review = context;
	bool dark = !view_is_dark(review->root);
	button_set_title(button, dark ? "外观：深色" : "外观：浅色");
	*review->layout_dirty = true;
	animation_begin(review->root, ANIMATION_EASE_IN_OUT(0.3f));
	review->root->appearance = dark ? APPEARANCE_DARK : APPEARANCE_LIGHT;
	animation_end();
}

static void create_menus(ReviewDemo *review) {
	add_background(review, 150, false);
	View *area = add_box(review, (SDL_FRect){0, 0, STAGE_WIDTH, 150}, 18, (SDL_Color){0});
	view_add_subview(area, &create_text(review, "在这里点右键", 24, (SDL_Color){255, 255, 255, 255})->base);
	Menu *menu = area->menu = add_menu(review), *share = menu_create(), *more = menu_create(), *row_menu, *long_menu;
	menu_add_item(menu, "打开", show_choice, SDLK_O);
	menu_add_item(menu, "重命名…", show_choice, 0);
	menu_add_item(menu, "存储为", show_choice, SDLK_S)->key_equivalent_modifiers |= SDL_KMOD_SHIFT;
	menu_add_separator(menu);
	menu_add_item(menu, "显示边栏", toggle_choice, 0)->state = MENU_ITEM_ON;
	menu_add_item(menu, "部分打开", show_choice, 0)->state = MENU_ITEM_MIXED;
	menu_add_item(menu, "不可用", show_choice, 0)->enabled = false;
	menu_add_item(menu, "共享", NULL, 0)->submenu = share;
	menu_add_item(share, "邮件", show_choice, 0);
	menu_add_item(share, "信息", show_choice, 0);
	menu_add_item(share, "更多", NULL, 0)->submenu = more;
	menu_add_item(more, "备忘录", show_choice, 0);
	menu_add_item(more, "提醒事项", show_choice, 0);
	menu_add_separator(menu);
	menu_add_item(menu, "删除", show_choice, SDLK_BACKSPACE);
	long_menu = add_menu(review);
	static char titles[40][16];
	for (int i = 0; i < 40; i++) {
		SDL_snprintf(titles[i], sizeof titles[i], "第 %d 项", i + 1);
		menu_add_item(long_menu, titles[i], show_choice, 0);
	}

	static char *const names[] = {"会议记录.txt", "照片.png", "预算.xlsx", "读书笔记.md", "旅行计划.pdf"};
	review->row_count = (int)SDL_arraysize(names);
	for (int i = 0; i < review->row_count; i++) review->rows[i] = names[i];
	row_menu = add_menu(review);
	row_menu->needs_update = update_row_menu;
	menu_add_item(row_menu, "复制这一行", duplicate_row, 0);
	menu_add_item(row_menu, "删除这一行", delete_row, 0);
	TableView *table = &review->table;
	table_view_init(table);
	table->row_count = count_rows;
	table->cell_for_row = create_row;
	table->row_height = 32;
	table->userdata = review;
	table->base.menu = row_menu;
	table->base.background = background_color(COLOR_WINDOW_BACKGROUND);
	table->base.corner_radius = (CornerRadii){12, 12, 12, 12};
	table->base.clip_to_bounds = true;
	table->base.padding = (EdgeInset){6, 6, 6, 6};
	set_size(&table->base, 210, 210);
	place(review, &review->stage, &table->base, 0, 166);
	table_view_select(table, 0);

	add_field(review, 0, 230, 166, "在输入框里 right click");
	static char *const pops[] = {"弹出菜单", "很长的菜单，可以滚动"};
	for (int i = 0; i < 2; i++) {
		Button *button = &review->buttons[review->button_count++];
		button_init(button, pops[i]);
		button_set_action(button, pop_up_below, review, NULL);
		place(review, &review->stage, &button->base, 230, 210 + (float)i * 40);
	}
	View *corner = add_box(review, (SDL_FRect){230, 300, 210, 76}, 14, COLOR_FILL);
	corner->menu = menu;
	view_add_subview(corner, &create_text(review, "靠近边缘，向左向上弹出", 14, COLOR_SECONDARY_LABEL)->base);
	SDL_strlcpy(review->info_text, "还没有选择", sizeof review->info_text);
	add_info(review, 0, 392);
	add_control(review, "外观：浅色", cycle_menu_appearance);
}

// MARK: ---12 点击和悬停---
static void show_tap(const char *name, const GestureRecognizer *tap) {
	ReviewDemo *review = current;
	SDL_snprintf(review->info_text, sizeof review->info_text, "第 %d 次：%s了%s", ++review->clicks, tap->tap_count == 2 ? "双击" : "点击", name);
	update_info(review);
}

static void SDLCALL tap_card(GestureRecognizer *tap) {
	show_tap("卡片", tap);
}

static void SDLCALL tap_badge(GestureRecognizer *tap) {
	show_tap("里面的圆点，外层的卡片不响应", tap);
}

static void SDLCALL tap_row(GestureRecognizer *tap) {
	show_tap("一行", tap);
}

// 指针经过时略微放大，离开后恢复。
static void set_lifted(View *view, bool hovering) {
	animation_begin(view, ANIMATION_SPRING(0.3f, 0.25f));
	view->transform.scale_x = view->transform.scale_y = hovering ? 1.06f : 1;
	view->shadow = (Shadow){.color = {0, 0, 0, 255}, .radius = hovering ? 18 : 6, .offset_y = hovering ? 8 : 2, .opacity = hovering ? 0.3f : 0.15f};
	animation_end();
}

static void SDLCALL lift_card(GestureRecognizer *hover) {
	if (hover->state != GESTURE_CHANGED) set_lifted(hover->view, hover->state == GESTURE_BEGAN);
}

static void SDLCALL highlight_row(GestureRecognizer *hover) {
	hover->view->background = background_color(hover->state == GESTURE_ENDED ? (SDL_Color){0} : COLOR_FILL);
}

static void create_pointer(ReviewDemo *review) {
	static const SDL_Color colors[] = {{255, 149, 0, 255}, {52, 199, 89, 255}, {88, 86, 214, 255}};
	static char *const names[] = {"普通箭头", "手形指针", "旋转之后"};
	for (int i = 0; i < 3; i++) {
		View *card = add_box(review, (SDL_FRect){(float)i * 150 + 5, 14, 130, 120}, 18, colors[i]);
		view_add_tap_gesture(card, tap_card);
		view_add_hover_gesture(card, lift_card);
		card->cursor = i == 1 ? SDL_SYSTEM_CURSOR_POINTER : SDL_SYSTEM_CURSOR_DEFAULT;
		card->transform.rotation = i == 2 ? 12 : 0;
		set_lifted(card, false);
		card->spacing = 10;
		view_add_subview(card, &create_text(review, names[i], 16, (SDL_Color){255, 255, 255, 255})->base);
		View *badge = &review->boxes[review->box_count++];
		view_init(badge);
		set_size(badge, 34, 34);
		badge->corner_radius = (CornerRadii){17, 17, 17, 17};
		badge->background = background_color((SDL_Color){255, 255, 255, 200});
		view_add_tap_gesture(badge, tap_badge);
		view_add_subview(card, badge);
	}
	ScrollView *scroll = &review->scroll;
	scroll_view_init(scroll);
	set_size(&scroll->base, 440, 210);
	scroll->base.background = background_color(COLOR_WINDOW_BACKGROUND);
	scroll->base.corner_radius = (CornerRadii){12, 12, 12, 12};
	scroll->base.padding = (EdgeInset){6, 6, 6, 6};
	static char titles[24][80];
	for (int i = 0; i < 24; i++) {
		SDL_snprintf(titles[i], sizeof titles[i], "第 %d 行，滚动时指针下面的行也会变色", i + 1);
		View *row = &review->boxes[review->box_count++];
		view_init(row);
		row->sizing_rule_horizontal = SIZING_RULE_GROW;
		row->corner_radius = (CornerRadii){6, 6, 6, 6};
		row->padding = (EdgeInset){7, 7, 10, 10};
		view_add_hover_gesture(row, highlight_row);
		view_add_tap_gesture(row, tap_row);
		Label *label = create_text(review, titles[i], 14, COLOR_LABEL);
		label_set_font(label, 14, FONT_WEIGHT_REGULAR);
		view_add_subview(row, &label->base);
		view_add_subview(&scroll->base, row);
	}
	place(review, &review->stage, &scroll->base, 0, 160);
	SDL_strlcpy(review->info_text, "还没有点击", sizeof review->info_text);
	add_info(review, 0, 392);
}

// MARK: ---13 网格---
// 有背景色和文字的一格。
typedef struct Tile {
	View base;
	Label label;
	char text[32];
} Tile;

static Tile *create_tile(void) {
	Tile *tile = SDL_calloc(1, sizeof *tile);
	view_init(&tile->base);
	view_manage_allocation(&tile->base);
	tile->base.alignment_x = tile->base.alignment_y = 0.5f;
	label_init(&tile->label, NULL);
	tile->label.max_lines = 1;
	view_add_subview(&tile->base, &tile->label.base);
	return tile;
}

static SDL_Color get_tile_color(int index) {
	static const SDL_Color colors[] = {
		{255, 69, 58, 255}, {255, 159, 10, 255}, {50, 175, 75, 255}, {0, 160, 190, 255}, {10, 120, 255, 255}, {110, 90, 230, 255}, {200, 80, 220, 255}, {255, 70, 110, 255}
	};
	return colors[index % (int)SDL_arraysize(colors)];
}

enum { GRID_CARDS, GRID_MOSAIC, GRID_TAGS, GRID_ALL, GRID_SECTIONS }; // 网格的分区
static const char *const tag_names[] = {
	"旅行", "美食", "Photography", "周末去哪儿", "音乐", "读书笔记", "C", "独立游戏", "咖啡", "城市漫步", "Design", "猫", "天文摄影", "骑行", "老电影"
};

static int SDLCALL count_grid_sections(GridView *grid) {
	(void)grid;
	return GRID_SECTIONS;
}

static int SDLCALL count_grid_items(GridView *grid, int section) {
	const int counts[] = {12, 9, (int)SDL_arraysize(tag_names), ((ReviewDemo *)grid->userdata)->color_count};
	return counts[section];
}

static View *SDLCALL create_grid_cell(GridView *grid, GridPath path) {
	const ReviewDemo *review = grid->userdata;
	bool tag = path.section == GRID_TAGS;
	Tile *tile = (Tile *)grid_view_dequeue(grid, tag ? "tag" : "tile");
	if (!tile) {
		tile = create_tile();
		float radius = tag ? 14 : 12;
		tile->base.corner_radius = (CornerRadii){radius, radius, radius, radius};
		if (tag) tile->base.padding = (EdgeInset){5, 5, 12, 12};
		label_set_font(&tile->label, tag ? 13 : 16, tag ? FONT_WEIGHT_REGULAR : FONT_WEIGHT_BOLD);
		tile->label.text_color = tag ? COLOR_LABEL : (SDL_Color){255, 255, 255, 255};
	}
	int index = path.section == GRID_ALL ? review->colors[path.item] : path.item;
	tile->base.background = background_color(tag ? COLOR_FILL : get_tile_color(index + path.section * 3));
	if (tag) SDL_strlcpy(tile->text, tag_names[path.item], sizeof tile->text);
	else SDL_snprintf(tile->text, sizeof tile->text, "%d", index + 1);
	label_set_text(&tile->label, tile->text);
	return &tile->base;
}

static View *SDLCALL create_grid_header(GridView *grid, int section) {
	static char *const names[] = {"卡片：横向滑动，每次一张", "大小不同的组合", "标签：宽度跟随文字，自动换行", "3000 项：标题停在顶部"};
	Tile *tile = (Tile *)grid_view_dequeue(grid, "header");
	if (!tile) {
		tile = create_tile();
		tile->base.alignment_x = 0;
		tile->base.background = background_color(COLOR_WINDOW_BACKGROUND);
		label_set_font(&tile->label, 14, FONT_WEIGHT_BOLD);
		tile->label.text_color = COLOR_LABEL;
	}
	label_set_text(&tile->label, names[section]);
	tile->base.padding.left = section == GRID_MOSAIC ? 3 : 0; // 这个分区的边距少 3，由每一格自己留出
	return &tile->base;
}

static const GridItem grid_full = {.width = GRID_FRACTIONAL_WIDTH(1), .height = GRID_FRACTIONAL_HEIGHT(1)};
static const GridItem grid_padded = {.width = GRID_FRACTIONAL_WIDTH(1), .height = GRID_FRACTIONAL_HEIGHT(0.5f), .content_insets = {3, 3, 3, 3}};
static const GridItem grid_large = {.width = GRID_FRACTIONAL_WIDTH(0.5f), .height = GRID_FRACTIONAL_HEIGHT(1), .content_insets = {3, 3, 3, 3}};
static const GridItem grid_tag = {.width = GRID_ESTIMATED(70), .height = GRID_ESTIMATED(28)};
static const GridGroup grid_card = {.width = GRID_FRACTIONAL_WIDTH(0.7f), .height = GRID_ABSOLUTE(110), .axis = AXIS_HORIZONTAL, .subitems = {&grid_full}};
static const GridGroup grid_pair = {.width = GRID_FRACTIONAL_WIDTH(0.25f), .height = GRID_FRACTIONAL_HEIGHT(1), .axis = AXIS_VERTICAL, .subitems = {&grid_padded}};
static const GridGroup grid_mosaic = {.width = GRID_FRACTIONAL_WIDTH(1), .height = GRID_ABSOLUTE(150), .axis = AXIS_HORIZONTAL, .subitems = {&grid_large, &grid_pair, &grid_pair}};
static const GridGroup grid_line = {.width = GRID_FRACTIONAL_WIDTH(1), .height = GRID_ESTIMATED(28), .axis = AXIS_HORIZONTAL, .subitems = {&grid_tag}, .interitem_spacing = {.value = 8}};

static const GridSection *SDLCALL get_grid_layout(GridView *grid, int section, Size container) {
	static const GridItem square = {.width = GRID_FRACTIONAL_WIDTH(1), .height = GRID_FRACTIONAL_WIDTH(0.2f)};
	static const GridItem wide = {.width = GRID_FRACTIONAL_WIDTH(1), .height = GRID_ABSOLUTE(36)};
	static const GridGroup squares = {
		.width = GRID_FRACTIONAL_WIDTH(1), .height = GRID_ESTIMATED(80), .axis = AXIS_HORIZONTAL, .subitems = {&square}, .count = 5, .interitem_spacing = {.value = 8}
	};
	static const GridGroup lines = {.width = GRID_FRACTIONAL_WIDTH(1), .height = GRID_ESTIMATED(36), .axis = AXIS_HORIZONTAL, .subitems = {&wide}};
	static const GridSection sections[] = {
		{
			.group = &grid_card, .inter_group_spacing = 10, .content_insets = {4, 12, 12, 12}, .header = {.height = GRID_ABSOLUTE(32)},
			.orthogonal_scrolling = GRID_ORTHOGONAL_GROUP_PAGING_CENTERED
		},
		{.group = &grid_mosaic, .content_insets = {0, 12, 9, 9}, .header = {.height = GRID_ABSOLUTE(32)}},
		{.group = &grid_line, .inter_group_spacing = 8, .content_insets = {4, 12, 12, 12}, .header = {.height = GRID_ABSOLUTE(32)}},
		{.group = &squares, .inter_group_spacing = 8, .content_insets = {6, 12, 12, 12}, .header = {.height = GRID_ABSOLUTE(32), .pins_to_visible_bounds = true}},
		{.group = &lines, .inter_group_spacing = 6, .content_insets = {6, 12, 12, 12}, .header = {.height = GRID_ABSOLUTE(32), .pins_to_visible_bounds = true}}
	};
	(void)container;
	return &sections[section == GRID_ALL && ((ReviewDemo *)grid->userdata)->changed ? GRID_ALL + 1 : section];
}

static void SDLCALL switch_grid_layout(Button *button, void *context) {
	ReviewDemo *review = context;
	review->changed = !review->changed;
	button_set_title(button, review->changed ? "布局：一列" : "布局：五列");
	*review->layout_dirty = true;
	animation_begin(&review->grid.base, ANIMATION_SMOOTH);
	grid_view_invalidate_layout(&review->grid);
	animation_end();
}

// 选中的项，不在最后一个分区时为第一项。
static int get_grid_position(const ReviewDemo *review) {
	GridPath path = review->grid.selected_path;
	return path.section == GRID_ALL ? path.item : 0;
}

static void SDLCALL insert_grid_item(Button *button, void *context) {
	(void)button;
	ReviewDemo *review = context;
	int item = get_grid_position(review);
	if (review->color_count == MAX_GRID_ITEMS) return;
	SDL_memmove(&review->colors[item + 1], &review->colors[item], (size_t)(review->color_count - item) * sizeof *review->colors);
	review->colors[item] = review->step++;
	review->color_count++;
	animation_begin(&review->grid.base, ANIMATION_SMOOTH);
	grid_view_insert_items(&review->grid, GRID_PATH(GRID_ALL, item), 1);
	animation_end();
}

static void SDLCALL remove_grid_item(Button *button, void *context) {
	(void)button;
	ReviewDemo *review = context;
	int item = get_grid_position(review);
	if (item >= review->color_count) return;
	SDL_memmove(&review->colors[item], &review->colors[item + 1], (size_t)(--review->color_count - item) * sizeof *review->colors);
	animation_begin(&review->grid.base, ANIMATION_SMOOTH);
	grid_view_remove_items(&review->grid, GRID_PATH(GRID_ALL, item), 1);
	animation_end();
	if (review->color_count) grid_view_select(&review->grid, GRID_PATH(GRID_ALL, SDL_min(item, review->color_count - 1)));
}

static void create_grid(ReviewDemo *review) {
	review->color_count = GRID_ITEM_COUNT;
	for (int i = 0; i < GRID_ITEM_COUNT; i++) review->colors[i] = i;
	GridView *grid = &review->grid;
	grid_view_init(grid);
	grid->userdata = review;
	grid->section_count = count_grid_sections;
	grid->item_count = count_grid_items;
	grid->layout_for_section = get_grid_layout;
	grid->cell_for_item = create_grid_cell;
	grid->header_for_section = create_grid_header;
	grid->allows_multiple_selection = true;
	grid->base.background = background_color(COLOR_WINDOW_BACKGROUND);
	grid->base.corner_radius = (CornerRadii){14, 14, 14, 14};
	set_size(&grid->base, STAGE_WIDTH, STAGE_HEIGHT);
	place(review, &review->stage, &grid->base, 0, 0);
	add_control(review, "布局：五列", switch_grid_layout);
	add_control(review, "插入", insert_grid_item);
	add_control(review, "删除选中的", remove_grid_item);
}

// MARK: ---14 渐变遮罩---
#define FADE_STOPS .stop_count = 2, .stops = {{.color = {0, 0, 0, 255}}, {.color = {0, 0, 0, 0}}}
enum { MASK_COUNT = 4, FADE_ROW_COUNT = 60, FADE_PLAIN_ROWS = 8, FADE_CARD_COUNT = 12 };

// 依次为没有遮罩、原来的方向和相反的方向。颜色不起作用，只看不透明度。
static const Gradient *get_mask(int index, int step) {
	static const Gradient masks[MASK_COUNT][2] = {
		{{.start = {0, 0}, .end = {1, 0}, FADE_STOPS}, {.start = {1, 0}, .end = {0, 0}, FADE_STOPS}},
		{{.type = GRADIENT_RADIAL, .start = {0.5f, 0.5f}, .end = {1, 1}, FADE_STOPS}, {.type = GRADIENT_RADIAL, .start = {0.15f, 0.2f}, .end = {0.75f, 1.2f}, FADE_STOPS}},
		{{.type = GRADIENT_CONIC, .start = {0.5f, 0.5f}, .end = {0.5f, 0}, FADE_STOPS}, {.type = GRADIENT_CONIC, .start = {0.5f, 0.5f}, .end = {0.5f, 1}, FADE_STOPS}},
		{{.start = {0, 0.35f}, .end = {0, 1}, FADE_STOPS}, {.start = {0, 0.65f}, .end = {0, 0}, FADE_STOPS}}
	};
	return step ? &masks[index][step - 1] : NULL;
}

static void show_masks(ReviewDemo *review) {
	static char *const titles[] = {"遮罩：没有", "遮罩：开", "遮罩：反向"};
	button_set_title(&review->controls[0], titles[review->step]);
	for (int i = 0; i < MASK_COUNT - 1; i++) review->boxes[i].mask_gradient = get_mask(i, review->step);
	review->images[0].base.mask_gradient = get_mask(MASK_COUNT - 1, review->step);
}

static void SDLCALL cycle_masks(Button *button, void *context) {
	(void)button;
	ReviewDemo *review = context;
	animation_begin(&review->stage, ANIMATION_EASE_IN_OUT(0.8f));
	review->step = (review->step + 1) % 3;
	show_masks(review);
	*review->layout_dirty = true;
	animation_end();
}

static void SDLCALL cycle_edge_fade(Button *button, void *context) {
	static const float lengths[] = {32, 80, 0};
	static char *const titles[] = {"边缘淡出：32", "边缘淡出：80", "边缘淡出：关"};
	ReviewDemo *review = context;
	review->clicks = (review->clicks + 1) % 3;
	review->table.scroll.edge_fade = review->scroll.edge_fade = lengths[review->clicks];
	button_set_title(button, titles[review->clicks]);
	*review->layout_dirty = true;
}

static int SDLCALL count_fade_rows(TableView *table) {
	(void)table;
	return FADE_ROW_COUNT;
}

// 前几行没有标题，之后每 10 行有一个。
static bool SDLCALL is_fade_header(TableView *table, int row) {
	(void)table;
	return row >= FADE_PLAIN_ROWS && (row - FADE_PLAIN_ROWS) % 10 == 0;
}

static View *SDLCALL create_fade_row(TableView *table, int row) {
	bool header = is_fade_header(table, row);
	Tile *tile = (Tile *)table_view_dequeue(table, header ? "header" : "row");
	if (!tile) {
		tile = create_tile();
		tile->base.alignment_x = 0;
		tile->base.padding.left = 14;
		if (header) tile->base.background = background_color(COLOR_WINDOW_BACKGROUND);
		label_set_font(&tile->label, header ? 14 : 16, header ? FONT_WEIGHT_BOLD : FONT_WEIGHT_REGULAR);
		tile->label.text_color = COLOR_LABEL;
	}
	SDL_snprintf(tile->text, sizeof tile->text, header ? "标题 %d" : "第 %d 行", header ? (row - FADE_PLAIN_ROWS) / 10 + 1 : row + 1);
	label_set_text(&tile->label, tile->text);
	return &tile->base;
}

static void create_mask(ReviewDemo *review) {
	static char *const names[] = {"线性", "径向", "角向"};
	static const Gradient fill = {.end = {1, 1}, .stop_count = 2, .stops = {{.color = {255, 70, 110, 255}}, {.color = {90, 80, 230, 255}}}};
	for (int i = 0; i < 3; i++) {
		View *box = add_box(review, (SDL_FRect){(float)i * 150, 0, 140, 110}, 16, (SDL_Color){0});
		box->background = background_gradient(&fill);
		view_add_subview(box, &create_text(review, names[i], 30, (SDL_Color){255, 255, 255, 255})->base);
	}
	add_image(review, (SDL_FRect){230, 126, 210, 130}, 24, paint_scales)->resizing_mode = IMAGE_RESIZING_TILE;
	review->images[0].base.corner_radius = (CornerRadii){14, 14, 14, 14};
	add_caption(review, "图片：向下淡出", 230, 262);

	TableView *table = &review->table;
	table_view_init(table);
	table->row_count = count_fade_rows;
	table->cell_for_row = create_fade_row;
	table->is_header = is_fade_header;
	table->row_height = 34;
	table->userdata = review;
	table->base.background = background_color(COLOR_WINDOW_BACKGROUND);
	table->base.corner_radius = (CornerRadii){14, 14, 14, 14};
	set_size(&table->base, 214, 294);
	place(review, &review->stage, &table->base, 0, 126);

	ScrollView *scroll = &review->scroll;
	scroll_view_init(scroll);
	scroll->horizontal = true;
	scroll->vertical = false;
	scroll->base.axis = AXIS_HORIZONTAL;
	scroll->base.spacing = 8;
	scroll->base.padding = (EdgeInset){.top = 10, .bottom = 14, .left = 10, .right = 10};
	scroll->base.background = background_color(COLOR_WINDOW_BACKGROUND);
	scroll->base.corner_radius = (CornerRadii){14, 14, 14, 14};
	set_size(&scroll->base, 210, 104);
	place(review, &review->stage, &scroll->base, 230, 290);
	for (int i = 0; i < FADE_CARD_COUNT; i++) {
		View *card = &review->boxes[review->box_count++];
		view_init(card);
		set_size(card, 64, 80);
		card->corner_radius = (CornerRadii){12, 12, 12, 12};
		card->background = background_color(get_tile_color(i));
		view_add_subview(&scroll->base, card);
	}
	add_caption(review, "横向滚动", 230, 400);
	add_control(review, "", cycle_masks);
	add_control(review, "", cycle_edge_fade);
	add_control(review, "慢放：关", toggle_slow);
	review->step = 1;
	show_masks(review);
	review->clicks = 2; // 从第一种长度开始
	button_perform_click(&review->controls[1]);
}

// MARK: ---15 滤镜---
static const Filter blur_filter[] = {FILTER_BLUR(4)}, brightness_filter[] = {FILTER_BRIGHTNESS(0.3f)}, contrast_filter[] = {FILTER_CONTRAST(1.8f)},
	saturation_filter[] = {FILTER_SATURATION(2)}, grayscale_filter[] = {FILTER_GRAYSCALE(1)}, hue_filter[] = {FILTER_HUE_ROTATION(120)},
	invert_filter[] = {FILTER_COLOR_INVERT}, multiply_filter[] = {FILTER_COLOR_MULTIPLY({255, 200, 110, 255})};
// 大卡片依次使用的几组，个数不同也能互相过渡。只模糊时使用 blur_radius。
static const Filter dimmed_filters[] = {FILTER_GRAYSCALE(1), FILTER_BRIGHTNESS(-0.25f)},
	mixed_filters[] = {FILTER_BLUR(5), FILTER_SATURATION(0.3f), FILTER_BRIGHTNESS(0.15f)};

static void show_card_filter(ReviewDemo *review) {
	static char *const titles[] = {"大卡片：原样", "大卡片：模糊", "大卡片：灰色变暗", "大卡片：三种一起"};
	const FilterList filters[] = {{NULL, 0}, {NULL, 0}, FILTERS(dimmed_filters), FILTERS(mixed_filters)};
	review->boxes[0].content_filters = filters[review->step];
	review->boxes[0].blur_radius = review->step == 1 ? 8 : 0;
	button_set_title(&review->controls[0], titles[review->step]);
	*review->layout_dirty = true;
}

static void SDLCALL cycle_card_filter(Button *button, void *context) {
	(void)button;
	ReviewDemo *review = context;
	animation_begin(&review->stage, ANIMATION_EASE_IN_OUT(0.6f));
	review->step = (review->step + 1) % 4;
	show_card_filter(review);
	animation_end();
}

static void SDLCALL count_card_click(Button *button, void *context) {
	(void)button;
	ReviewDemo *review = context;
	SDL_snprintf(review->info_text, sizeof review->info_text, "点击了 %d 次", ++review->clicks);
	update_info(review);
}

static void fill_sample(ReviewDemo *review, View *box, char *text, float size) {
	static const Gradient sky = {.end = {1, 1}, .stop_count = 3, .stops = {{.color = {30, 120, 255, 255}}, {.color = {255, 90, 130, 255}}, {.color = {255, 200, 60, 255}}}};
	box->background = background_gradient(&sky);
	view_add_subview(box, &create_text(review, text, size, (SDL_Color){255, 255, 255, 255})->base);
}

static void create_filter(ReviewDemo *review) {
	View *card = add_box(review, (SDL_FRect){10, 8, 420, 150}, 20, (SDL_Color){0});
	card->spacing = 12;
	card->axis = AXIS_VERTICAL;
	card->shadow = (Shadow){.color = {0, 0, 0, 255}, .radius = 12, .offset_y = 5, .opacity = 0.35f};
	fill_sample(review, card, "整张卡片一起处理 🌈", 26);
	Button *button = &review->buttons[review->button_count++];
	button_init(button, "模糊时也能点");
	button_set_action(button, count_card_click, review, NULL);
	view_add_subview(card, &button->base);

	static char *const names[] = {"模糊", "亮度", "对比度", "饱和度", "变灰", "色相", "反色", "染色"};
	const FilterList filters[] = {
		FILTERS(blur_filter), FILTERS(brightness_filter), FILTERS(contrast_filter), FILTERS(saturation_filter),
		FILTERS(grayscale_filter), FILTERS(hue_filter), FILTERS(invert_filter), FILTERS(multiply_filter)
	};
	for (int i = 0; i < (int)SDL_arraysize(names); i++) {
		float x = (float)(i % 4) * 110 + 5, y = (float)(i / 4) * 108 + 180;
		View *box = add_box(review, (SDL_FRect){x, y, 100, 76}, 12, (SDL_Color){0});
		fill_sample(review, box, "Aa 文字", 20);
		box->content_filters = filters[i];
		add_caption(review, names[i], x + 4, y + 80);
	}
	SDL_strlcpy(review->info_text, "点击了 0 次", sizeof review->info_text);
	add_info(review, 340, 400);
	add_control(review, "", cycle_card_filter);
	add_control(review, "慢放：关", toggle_slow);
	show_card_filter(review);
}

// MARK: ---16 三维变换---
enum { FLIP_FRONT, FLIP_BACK, TILT_CARD, GHOST_BOX, ANCHOR_BOX = GHOST_BOX + 4 }; // 在 boxes 中的位置，后两种各有四个

static void SDLCALL flip_card(GestureRecognizer *tap) {
	ReviewDemo *review = tap->userdata;
	review->changed = !review->changed;
	animation_begin(&review->stage, ANIMATION_SPRING(0.7f, 0.25f));
	review->boxes[FLIP_FRONT].transform.rotation_y = review->changed ? 180 : 0;
	review->boxes[FLIP_BACK].transform.rotation_y = review->changed ? 360 : 180;
	animation_end();
}

// 指针在哪边，哪边就向里倾斜，离开后恢复。
static void SDLCALL tilt_card(GestureRecognizer *hover) {
	View *card = hover->view;
	bool inside = hover->state != GESTURE_ENDED;
	animation_begin(card, ANIMATION_SPRING(0.35f, 0.1f));
	card->transform.rotation_y = inside ? ((hover->location.x - card->x) / card->width - 0.5f) * 40 : 0;
	card->transform.rotation_x = inside ? (0.5f - (hover->location.y - card->y) / card->height) * 40 : 0;
	animation_end();
}

static void SDLCALL turn_anchors(Button *button, void *context) {
	(void)button;
	ReviewDemo *review = context;
	review->step = !review->step;
	animation_begin(&review->stage, ANIMATION_EASE_IN_OUT(0.8f));
	for (int i = 0; i < 3; i++) review->boxes[ANCHOR_BOX + i].transform.rotation = review->step ? 30 : 0;
	View *moved = &review->boxes[ANCHOR_BOX + 3];
	moved->transform.translation = review->step ? (SDL_FPoint){0, -40} : (SDL_FPoint){0};
	animation_end();
}

static void SDLCALL cycle_perspective(Button *button, void *context) {
	static const float distances[] = {600, 250, 0};
	static char *const titles[] = {"透视：600", "透视：250", "透视：没有"};
	ReviewDemo *review = context;
	review->clicks = (review->clicks + 1) % 3;
	animation_begin(&review->stage, ANIMATION_SMOOTH);
	for (int i = FLIP_FRONT; i <= TILT_CARD; i++) review->boxes[i].transform.perspective = distances[review->clicks];
	animation_end();
	button_set_title(button, titles[review->clicks]);
	*review->layout_dirty = true;
}

static void create_transform(ReviewDemo *review) {
	static const Gradient warm = {.end = {1, 1}, .stop_count = 2, .stops = {{.color = {255, 120, 60, 255}}, {.color = {240, 50, 120, 255}}}};
	static const Gradient cool = {.end = {1, 1}, .stop_count = 2, .stops = {{.color = {40, 150, 255, 255}}, {.color = {100, 70, 230, 255}}}};
	const SDL_Color white = {255, 255, 255, 255};
	View *card[3];
	for (int i = 0; i < 3; i++) {
		card[i] = add_box(review, (SDL_FRect){i == TILT_CARD ? 235 : 25, 20, 180, 190}, 20, (SDL_Color){0});
		card[i]->background = background_gradient(i == FLIP_BACK ? &cool : &warm);
		card[i]->shadow = (Shadow){.color = {0, 0, 0, 255}, .radius = 14, .offset_y = 6, .opacity = 0.3f};
	}
	static char *const titles[] = {"正面 ♠", "背面 ♥", "移动指针"};
	for (int i = 0; i < 3; i++) view_add_subview(card[i], &create_text(review, titles[i], 28, white)->base);
	card[FLIP_BACK]->transform.rotation_y = 180;
	card[FLIP_FRONT]->double_sided = card[FLIP_BACK]->double_sided = false;
	view_add_tap_gesture(card[FLIP_FRONT], flip_card)->userdata = review;
	view_add_tap_gesture(card[FLIP_BACK], flip_card)->userdata = review;
	view_add_hover_gesture(card[TILT_CARD], tilt_card);
	add_caption(review, "点一下翻面", 80, 226);
	add_caption(review, "跟着指针倾斜", 283, 226);

	static char *const names[] = {"绕中心", "绕左上角", "绕底边中点", "平移"};
	const SDL_FPoint anchors[] = {{0.5f, 0.5f}, {0, 0}, {0.5f, 1}, {0.5f, 0.5f}};
	for (int i = 0; i < 4; i++) add_box(review, (SDL_FRect){(float)i * 110 + 25, 290, 60, 60}, 10, COLOR_FILL); // 原来的位置
	for (int i = 0; i < 4; i++) {
		View *box = add_box(review, (SDL_FRect){(float)i * 110 + 25, 290, 60, 60}, 10, (SDL_Color){0});
		box->background = background_gradient(&cool);
		box->anchor_point = anchors[i];
		add_caption(review, names[i], (float)i * 110 + 25, 380);
	}
	add_control(review, "旋转和平移", turn_anchors);
	add_control(review, "", cycle_perspective);
	add_control(review, "慢放：关", toggle_slow);
	review->clicks = 2; // 从第一种距离开始
	button_perform_click(&review->controls[1]);
}

// MARK: ---17 圆角---
enum { CORNER_SYSTEM, CORNER_CIRCLE, CORNER_PANEL_HEIGHT = 290 }; // 在 shapes 中的位置，之后两个为实际大小

// 从一条边到另一条边，每个点到这两条边的距离，相对于半径。
// 前一组由 SwiftUI 的 RoundedRectangle(style: .continuous) 得到，后一组为圆弧。
static const SDL_FPoint continuous_corner[] = {
	{1.52866495f, 0}, {1.08849001f, 0}, {0.86840701f, 0}, {0.63149399f, 0.0749114f}, {0.37282401f, 0.16906001f}, {0.16906001f, 0.37282401f},
	{0.0749114f, 0.63149399f}, {0, 0.86840701f}, {0, 1.08849001f}, {0, 1.52866495f}
};
static const SDL_FPoint circular_corner[] = {{1, 0}, {0.44771525f, 0}, {0, 0.44771525f}, {0, 1}};

static void add_rounded_rect(Path *path, SDL_FRect rect, float radius, const SDL_FPoint *corner, int count) {
	const SDL_FPoint directions[] = {{1, 0}, {0, 1}, {-1, 0}, {0, -1}}; // 顺时针经过四条边
	for (int i = 0; i < 4; i++) {
		SDL_FPoint in = directions[i], out = directions[(i + 1) % 4], points[10];
		SDL_FPoint tip = {i == 0 || i == 1 ? rect.x + rect.w : rect.x, i == 1 || i == 2 ? rect.y + rect.h : rect.y};
		for (int k = 0; k < count; k++) {
			points[k] = (SDL_FPoint){
				tip.x + (out.x * corner[k].y - in.x * corner[k].x) * radius, tip.y + (out.y * corner[k].y - in.y * corner[k].x) * radius
			};
		}
		if (i) path_line_to(path, points[0].x, points[0].y);
		else path_move_to(path, points[0].x, points[0].y);
		for (int k = 1; k + 2 < count; k += 3) path_curve_to(path, points[k].x, points[k].y, points[k + 1].x, points[k + 1].y, points[k + 2].x, points[k + 2].y);
	}
	path_close(path);
}

static void draw_corner(ReviewDemo *review, int index, SDL_FRect rect, float radius) {
	bool circular = index % 2 == CORNER_CIRCLE;
	path_clear(review->paths[index]);
	add_rounded_rect(review->paths[index], rect, radius, circular ? circular_corner : continuous_corner,
		circular ? (int)SDL_arraysize(circular_corner) : (int)SDL_arraysize(continuous_corner));
}

// 放大后移到相差最明显的地方，即圆弧与直边相接处。
static void show_corner(ReviewDemo *review) {
	float radius = review->changed ? 1500 : 180;
	SDL_FRect rect = {review->changed ? 220 - radius : 30, review->changed ? 120 : 30, radius * 5, radius * 5};
	View *own = &review->boxes[1];
	set_size(own, rect.w, rect.h);
	own->corner_radius = (CornerRadii){radius, radius, radius, radius};
	*find_position(review, own) = (SDL_FPoint){rect.x, rect.y};
	for (int i = CORNER_SYSTEM; i <= CORNER_CIRCLE; i++) {
		draw_corner(review, i, rect, radius);
		review->shapes[i].base.hidden = review->step == i + 1;
	}
	static char *const lines[] = {"曲线：都显示", "曲线：只看圆弧", "曲线：只看系统"};
	button_set_title(&review->controls[0], review->changed ? "半径：1500" : "半径：180");
	button_set_title(&review->controls[1], lines[review->step]);
	request_layout(review);
}

static void SDLCALL zoom_corner(Button *button, void *context) {
	(void)button;
	ReviewDemo *review = context;
	review->changed = !review->changed;
	show_corner(review);
}

static void SDLCALL cycle_corner_lines(Button *button, void *context) {
	(void)button;
	ReviewDemo *review = context;
	review->step = (review->step + 1) % 3;
	show_corner(review);
}

static void create_corner(ReviewDemo *review) {
	const SDL_Color own = color_create_dynamic((SDL_Color){190, 198, 212, 255}, (SDL_Color){95, 102, 118, 255});
	const SDL_Color system = {225, 40, 60, 255}, circle = {20, 110, 240, 255};
	View *panel = add_box(review, (SDL_FRect){0, 0, STAGE_WIDTH, CORNER_PANEL_HEIGHT}, 0, COLOR_WINDOW_BACKGROUND);
	panel->clip_to_bounds = true;
	panel->view_class = &placed_class;
	View *box = &review->boxes[review->box_count++];
	view_init(box);
	box->background = background_color(own);
	place(review, panel, box, 0, 0);
	for (int i = 0; i < MAX_SHAPES; i++) {
		review->paths[i] = path_create();
		Shape *shape = &review->shapes[i];
		shape_init(shape, review->paths[i]);
		bool line = i <= CORNER_CIRCLE;
		set_size(&shape->base, line ? STAGE_WIDTH : 64, line ? CORNER_PANEL_HEIGHT : 64);
		shape->fill_color = line ? (SDL_Color){0} : own;
		if (line) shape->stroke_color = i == CORNER_SYSTEM ? system : circle;
		if (line) place(review, panel, &shape->base, 0, 0);
	}

	// 下面为实际大小，半径 20。
	static char *const names[] = {"系统（红线）", "我们的（灰色）", "普通圆弧（蓝线）"};
	const SDL_Color colors[] = {system, review->info_color, circle};
	for (int i = 0; i < 3; i++) {
		float x = (float)i * 150 + 10;
		if (i == 1) {
			add_box(review, (SDL_FRect){x, 306, 64, 64}, 20, own);
		} else {
			int index = i ? 2 + CORNER_CIRCLE : 2 + CORNER_SYSTEM;
			draw_corner(review, index, (SDL_FRect){0, 0, 64, 64}, 20);
			place(review, &review->stage, &review->shapes[index].base, x, 306);
		}
		place(review, &review->stage, &create_text(review, names[i], 13, colors[i])->base, x, 378);
	}
	add_control(review, "", zoom_corner);
	add_control(review, "", cycle_corner_lines);
	show_corner(review);
}

// MARK: ---18 广色域和 HDR---
enum { WIDE_COUNT = 3, HDR_WIDTH = 400, HDR_HEIGHT = 70, HDR_BRIGHTEST = 4 };

// 同样的数值，分别按 P3 和 sRGB 解释。
static SDL_Color get_pure_color(int index, bool wide) {
	float r = index == 0, g = index == 1, b = index == 2;
	return wide ? color_create_display_p3(r, g, b, 1) : (SDL_Color){(Uint8)(r * 255), (Uint8)(g * 255), (Uint8)(b * 255), 255};
}

static Gradient wide_gradients[2]; // 依次为 sRGB 和 P3

// 从左到右，亮度从普通白色的 0 倍到 HDR_BRIGHTEST 倍。上半部分为白色，下半部分为橙色。
static SDL_Surface *create_hdr_surface(void) {
	SDL_Surface *surface = SDL_CreateSurface(HDR_WIDTH, HDR_HEIGHT, SDL_PIXELFORMAT_RGBA64_FLOAT);
	for (int y = 0; surface && y < HDR_HEIGHT; y++) {
		Uint16 *pixel = (Uint16 *)((Uint8 *)surface->pixels + (size_t)y * (size_t)surface->pitch);
		for (int x = 0; x < HDR_WIDTH; x++, pixel += 4) {
			const float color[3] = {1, y < HDR_HEIGHT / 2 ? 1 : 0.4f, y < HDR_HEIGHT / 2 ? 1 : 0.05f};
			int step = x * 8 / HDR_WIDTH + 1; // 分成 8 级，第 2 级为普通白色
			for (int i = 0; i < 3; i++) {
				float light = color[i] * (float)(step * HDR_BRIGHTEST) / 8;
				pixel[i] = half_from_float(light <= 0.0031308f ? light * 12.92f : 1.055f * SDL_powf(light, 1 / 2.4f) - 0.055f);
			}
			pixel[3] = HALF_ONE;
		}
	}
	if (!surface) return NULL;
	SDL_SetSurfaceColorspace(surface, SDL_COLORSPACE_SRGB);
	SDL_SetFloatProperty(SDL_GetSurfaceProperties(surface), SDL_PROP_SURFACE_HDR_HEADROOM_FLOAT, HDR_BRIGHTEST);
	return surface;
}

static void show_headroom(ReviewDemo *review) {
	int count = 0;
	SDL_Window **windows = SDL_GetWindows(&count);
	float headroom = count ? SDL_GetFloatProperty(SDL_GetWindowProperties(windows[0]), SDL_PROP_WINDOW_HDR_HEADROOM_FLOAT, 1) : 1;
	SDL_free(windows);
	SDL_snprintf(review->info_text, sizeof review->info_text, "这块屏幕现在最亮为普通白色的 %.1f 倍", headroom);
	update_info(review);
}

static void SDLCALL switch_gamut(Button *button, void *context) {
	ReviewDemo *review = context;
	review->changed = !review->changed;
	button_set_title(button, review->changed ? "底色：sRGB" : "底色：P3");
	*review->layout_dirty = true;
	animation_begin(&review->stage, ANIMATION_EASE_IN_OUT(0.8f));
	for (int i = 0; i < WIDE_COUNT; i++) review->boxes[i].background = background_color(get_pure_color(i, !review->changed));
	animation_end();
}

static void create_wide(ReviewDemo *review) {
	static char *const names[] = {"红", "绿", "蓝"};
	for (int i = 0; i < WIDE_COUNT; i++) {
		View *box = add_box(review, (SDL_FRect){(float)i * 150, 0, 140, 110}, 16, get_pure_color(i, true));
		// 文字为 sRGB 的同一种颜色，只有屏幕和窗口都支持广色域时才看得见。
		view_add_subview(box, &create_text(review, names[i], 64, get_pure_color(i, false))->base);
	}
	for (int k = 0; k < 2; k++) {
		wide_gradients[k] = (Gradient){.end = {1, 0}, .stop_count = 3};
		for (int i = 0; i < 3; i++) wide_gradients[k].stops[i].color = get_pure_color(i, k);
		View *bar = add_box(review, (SDL_FRect){0, (float)k * 44 + 130, STAGE_WIDTH, 40}, 10, (SDL_Color){0});
		bar->background = background_gradient(&wide_gradients[k]);
	}
	add_caption(review, "渐变：上面为 sRGB，下面为 P3", 0, 220);

	Image *image = &review->images[review->image_count++];
	image_init(image, NULL);
	image->surface = create_hdr_surface();
	image->fit = IMAGE_FIT_FILL;
	image->base.corner_radius = (CornerRadii){10, 10, 10, 10};
	set_size(&image->base, STAGE_WIDTH, HDR_HEIGHT);
	place(review, &review->stage, &image->base, 0, 256);
	add_caption(review, "HDR 图片：越往右越亮，最亮为普通白色的 4 倍", 0, 332);
	add_info(review, 0, 362);
	add_control(review, "底色：P3", switch_gamut);
	add_control(review, "慢放：关", toggle_slow);
	show_headroom(review);
}

// MARK: ---存成图片---
enum { CARD_WIDTH = 210, CARD_HEIGHT = 140, BALL_SIZE = 28 };

// 灰白相间的格子，用来看出哪里是透明的。
static void add_checkerboard(ReviewDemo *review, SDL_FRect frame) {
	View *board = add_box(review, frame, 0, (SDL_Color){255, 255, 255, 255});
	board->clip_to_bounds = true;
	const float size = 14;
	for (int y = 0; (float)y * size < frame.h; y++) {
		for (int x = y % 2; (float)x * size < frame.w; x += 2) {
			add_box(review, (SDL_FRect){frame.x + (float)x * size, frame.y + (float)y * size, SDL_min(size, frame.w - (float)x * size), SDL_min(size, frame.h - (float)y * size)}, 0, (SDL_Color){205, 208, 214, 255});
		}
	}
}

static void show_photo(ReviewDemo *review, int index, SDL_Surface *surface) {
	if (!surface) {
		SDL_snprintf(review->info_text, sizeof review->info_text, "失败：%s", SDL_GetError());
		update_info(review);
		return;
	}
	SDL_DestroySurface(review->images[index].surface);
	review->images[index].surface = surface;
}

static Image *add_photo(ReviewDemo *review, SDL_FRect frame) {
	Image *image = &review->images[review->image_count++];
	image_init(image, NULL);
	set_size(&image->base, frame.w, frame.h);
	place(review, &review->stage, &image->base, frame.x, frame.y);
	return image;
}

static void take_photo(ReviewDemo *review) {
	Uint64 start = SDL_GetTicksNS();
	SDL_Surface *surface = view_cache_display(&review->boxes[0], review->renderer, 0);
	double time = (double)(SDL_GetTicksNS() - start) / 1e6;
	if (surface) {
		SDL_snprintf(review->info_text, sizeof review->info_text, "%d × %d 像素，用了 %.1f 毫秒", surface->w, surface->h, time);
		update_info(review);
	}
	show_photo(review, 0, surface);
}

static void SDLCALL click_photo(Button *button, void *context) {
	take_photo(context);
	view_set_needs_display(&button->base);
}

static void SDLCALL move_ball(Button *button, void *context) {
	(void)button;
	ReviewDemo *review = context;
	View *ball = &review->boxes[1];
	review->changed = !review->changed;
	animation_begin(&review->stage, ANIMATION_EASE_IN_OUT(1.5f));
	ball->transform.translation.x = review->changed ? CARD_WIDTH - BALL_SIZE - 24 : 0;
	animation_end();
}

// 放在程序旁边，也就是 build 目录中。
static void SDLCALL save_photo(Button *button, void *context) {
	(void)button;
	ReviewDemo *review = context;
	View *card = &review->boxes[0];
	const float margin = 24; // 包括阴影
	SDL_FRect rect = {card->x - margin, card->y - margin, card->width + margin * 2, card->height + margin * 2};
	SDL_Surface *surface = view_cache_display_in_rect(card, rect, review->renderer, 4);
	char path[1024];
	const char *folder = SDL_GetBasePath();
	SDL_snprintf(path, sizeof path, "%ssnapshot.png", folder ? folder : "");
	bool saved = surface && IMG_SavePNG(surface, path);
	SDL_snprintf(review->info_text, sizeof review->info_text, saved ? "已存成 build/snapshot.png，4 倍，包括阴影" : "失败：%s", SDL_GetError());
	if (saved) SDL_Log("已存成 %s", path);
	SDL_DestroySurface(surface);
	update_info(review);
}

static void create_snapshot(ReviewDemo *review) {
	static const Gradient sky = {.end = {1, 1}, .stop_count = 2, .stops = {{.color = {64, 120, 255, 255}}, {.color = {255, 90, 160, 255}}}};
	View *card = add_box(review, (SDL_FRect){0, 24, CARD_WIDTH, CARD_HEIGHT}, 28, (SDL_Color){0});
	card->background = background_gradient(&sky);
	card->shadow = (Shadow){.color = {0, 0, 0, 255}, .radius = 14, .offset_y = 5, .opacity = 0.35f};
	card->axis = AXIS_VERTICAL;
	card->spacing = 10;
	card->alignment_x = 0;
	card->padding = (EdgeInset){.left = 12, .right = 12};
	View *ball = &review->boxes[review->box_count++];
	view_init(ball);
	set_size(ball, BALL_SIZE, BALL_SIZE);
	ball->corner_radius = (CornerRadii){BALL_SIZE / 2.0f, BALL_SIZE / 2.0f, BALL_SIZE / 2.0f, BALL_SIZE / 2.0f};
	ball->background = background_color((SDL_Color){255, 255, 255, 255});
	view_add_subview(card, ball);
	view_add_subview(card, &create_text(review, "正在播放的动画 🎬", 18, (SDL_Color){255, 255, 255, 255})->base);
	add_caption(review, "窗口中的卡片", 0, 0);

	add_caption(review, "存成的图片，格子是透明的地方", 230, 0);
	add_checkerboard(review, (SDL_FRect){230, 24, CARD_WIDTH, CARD_HEIGHT});
	add_photo(review, (SDL_FRect){230, 24, CARD_WIDTH, CARD_HEIGHT});
	add_info(review, 0, 184);

	// 只用来存成图片，从来没有添加到窗口中。
	View badge;
	Label text;
	view_init(&badge);
	badge.background = background_color((SDL_Color){30, 34, 60, 255});
	badge.corner_radius = (CornerRadii){6, 6, 6, 6};
	badge.padding = (EdgeInset){3, 3, 6, 6};
	label_init(&text, "清晰 Aa");
	label_set_font(&text, 12, FONT_WEIGHT_BOLD);
	text.text_color = (SDL_Color){255, 255, 255, 255};
	view_add_subview(&badge, &text.base);
	view_layout(&badge);
	float width = 205, height = width * badge.height / badge.width;
	add_caption(review, "没有放进窗口的视图：1 倍", 0, 220);
	add_photo(review, (SDL_FRect){0, 244, width, height});
	add_caption(review, "同一个视图：8 倍", 230, 220);
	add_photo(review, (SDL_FRect){230, 244, width, height});
	show_photo(review, 1, view_cache_display(&badge, review->renderer, 1));
	show_photo(review, 2, view_cache_display(&badge, review->renderer, 8));
	view_destroy(&badge);

	add_control(review, "拍照", click_photo);
	add_control(review, "移动小球", move_ball);
	add_control(review, "存成文件", save_photo);
	SDL_strlcpy(review->info_text, "点“拍照”", sizeof review->info_text);
}

// MARK: ---透出桌面---
static View *add_desktop_panel(ReviewDemo *review, SDL_FRect frame, MaterialKind kind, char *title) {
	View *panel = add_box(review, frame, 14, (SDL_Color){0});
	panel->background = background_material_behind_window(material_get_dynamic(kind));
	if (title) view_add_subview(panel, &create_text(review, title, 14, COLOR_LABEL)->base);
	return panel;
}

static void show_desktop_state(ReviewDemo *review) {
	bool visible = renderer_shows_desktop(review->renderer);
	review->step = visible;
	SDL_strlcpy(review->info_text, visible ? "现在可以透出桌面" : "现在不能透出桌面，使用不透明的颜色", sizeof review->info_text);
	update_info(review);
}

static void SDLCALL switch_desktop_appearance(Button *button, void *context) {
	ReviewDemo *review = context;
	review->dark = !review->dark;
	button_set_title(button, review->dark ? "外观：深色" : "外观：浅色");
	*review->layout_dirty = true;
	review->root->appearance = review->dark ? APPEARANCE_DARK : APPEARANCE_LIGHT;
	show_desktop_state(review);
}

static void SDLCALL move_desktop_panel(Button *button, void *context) {
	(void)button;
	ReviewDemo *review = context;
	View *panel = &review->boxes[1];
	review->changed = !review->changed;
	animation_begin(&review->stage, ANIMATION_SPRING(0.6f, 0.2f));
	panel->transform.translation.x = review->changed ? 200 : 0;
	animation_end();
}

static void SDLCALL fade_desktop_panel(Button *button, void *context) {
	ReviewDemo *review = context;
	View *panel = &review->boxes[1];
	review->translucent = !review->translucent;
	button_set_title(button, review->translucent ? "淡入" : "淡出");
	animation_begin(&review->stage, ANIMATION_EASE_IN_OUT(0.8f));
	panel->opacity = review->translucent ? 0 : 1;
	animation_end();
}

static void create_desktop(ReviewDemo *review) {
	static char *const names[] = {"菜单", "弹出面板", "标题行", "标题栏", "悬浮面板", "全屏"};
	static const MaterialKind kinds[] = {MATERIAL_MENU, MATERIAL_POPOVER, MATERIAL_HEADER, MATERIAL_TITLEBAR, MATERIAL_HUD, MATERIAL_FULLSCREEN};
	review->root->appearance = APPEARANCE_LIGHT;
	View *sidebar = add_desktop_panel(review, (SDL_FRect){0, 0, 140, 236}, MATERIAL_SIDEBAR, "侧边栏");
	sidebar->spacing = 14;
	view_add_subview(sidebar, &create_text(review, "文字始终清晰", 13, COLOR_SECONDARY_LABEL)->base);
	// 液态玻璃叠在上面。
	Button *button = add_glass_button(review, (SDL_FRect){20, 180, 100, 36}, "液态玻璃", (SDL_Color){0});
	button->label.text_color = COLOR_LABEL;
	View *panel = add_desktop_panel(review, (SDL_FRect){0, 256, 230, 90}, MATERIAL_POPOVER, "移动和淡出");
	panel->border = (Border){.width = 1, .color = COLOR_SEPARATOR};
	panel->shadow = (Shadow){.color = {0, 0, 0, 255}, .radius = 16, .offset_y = 4, .opacity = 0.3f};
	for (int i = 0; i < 6; i++) {
		add_desktop_panel(review, (SDL_FRect){(float)(i % 2) * 145 + 155, (float)(i / 2) * 82, 135, 72}, kinds[i], names[i]);
	}
	add_info(review, 0, 366);
	add_control(review, "外观：浅色", switch_desktop_appearance);
	add_control(review, "移动", move_desktop_panel);
	add_control(review, "淡出", fade_desktop_panel);
	show_desktop_state(review);
}

// MARK: ---拖放---
enum { DRAG_CARD_COUNT = 3, DROP_ROW_COUNT = 40 };

static const SDL_Color drag_colors[DRAG_CARD_COUNT] = {{0, 122, 255, 255}, {52, 199, 89, 255}, {255, 149, 0, 255}};
static char drag_photo[1024]; // 第三张卡片拖出的文件

static void show_drag_result(ReviewDemo *review, const char *text) {
	SDL_strlcpy(review->info_text, text, sizeof review->info_text);
	update_info(review);
}

static void SDLCALL drag_finished(View *view, SDL_FPoint location, DragOperation operation) {
	(void)location;
	animation_begin(view, ANIMATION_EASE_IN_OUT(0.2f));
	view->opacity = 1;
	animation_end();
	if (!operation) show_drag_result(current, "已取消，回到原来的位置");
}

static void SDLCALL drag_card(GestureRecognizer *pan) {
	if (pan->state != GESTURE_BEGAN) return;
	static const DraggingSource source = {
		.within_application = DRAG_OPERATION_MOVE | DRAG_OPERATION_COPY, .outside_application = DRAG_OPERATION_COPY, .ended = drag_finished
	};
	int index = (int)(pan->view - current->boxes);
	DraggingItem items[] = {{.text = "从 OrielUI 拖出的文字"}, {.url = "https://www.libsdl.org/"}, {.file = drag_photo}};
	if (index == 2) { // 拖动时才生成图片
		const char *folder = SDL_GetBasePath();
		SDL_snprintf(drag_photo, sizeof drag_photo, "%sdragged.png", folder ? folder : "");
		SDL_Surface *surface = view_cache_display(pan->view, current->renderer, 4);
		if (surface) IMG_SavePNG(surface, drag_photo);
		SDL_DestroySurface(surface);
	}
	if (view_begin_dragging_session(pan->view, &items[index], 1, &source)) pan->view->opacity = 0.35f;
}

static void highlight_drop(View *view, bool active) {
	animation_begin(view, ANIMATION_EASE_IN_OUT(0.15f));
	view->border = (Border){.width = active ? 3 : 1, .color = active ? COLOR_ACCENT : COLOR_SEPARATOR};
	view->transform.scale_x = view->transform.scale_y = active ? 1.03f : 1;
	animation_end();
}

static DragOperation SDLCALL drop_box_entered(View *view, const DraggingInfo *info) {
	highlight_drop(view, true);
	return info->source && info->source_operations & DRAG_OPERATION_MOVE ? DRAG_OPERATION_MOVE : DRAG_OPERATION_COPY;
}

static DragOperation SDLCALL drop_box_updated(View *view, const DraggingInfo *info) { // 途中可能按下 Option
	(void)view;
	return info->source && info->source_operations & DRAG_OPERATION_MOVE ? DRAG_OPERATION_MOVE : DRAG_OPERATION_COPY;
}

static void SDLCALL drop_box_exited(View *view, const DraggingInfo *info) {
	(void)info;
	highlight_drop(view, false);
}

static void describe_drop(const DraggingInfo *info, const char *place) {
	const DraggingItem *item = info->items;
	const char *kind = !item ? "空的" : item->file ? "文件" : item->url ? "网址" : "文字";
	const char *content = !item ? "" : item->file ? item->file : item->url ? item->url : item->text;
	const char *name = item && item->file ? SDL_strrchr(content, '/') : NULL;
	char text[96], more[24] = "";
	if (info->item_count > 1) SDL_snprintf(more, sizeof more, "，共 %d 项", info->item_count);
	SDL_snprintf(text, sizeof text, "%s收到%s%s：%.*s", place, kind, more, 30, name ? name + 1 : content);
	// 不在一个字的中间截断。
	size_t length = SDL_strlen(text);
	while (length && !SDL_utf8strnlen(text, length)) length--;
	show_drag_result(current, text);
}

static bool SDLCALL drop_box_perform(View *view, const DraggingInfo *info) {
	(void)view;
	describe_drop(info, "");
	return true;
}

static DragOperation SDLCALL drop_row_entered(View *view, const DraggingInfo *info) {
	view->background = background_color(COLOR_SELECTED_CONTENT);
	return info->source && info->source_operations & DRAG_OPERATION_MOVE ? DRAG_OPERATION_MOVE : DRAG_OPERATION_COPY;
}

static void SDLCALL drop_row_exited(View *view, const DraggingInfo *info) {
	(void)info;
	view->background = (Background){0};
}

static bool SDLCALL drop_row_perform(View *view, const DraggingInfo *info) {
	char place[32];
	SDL_snprintf(place, sizeof place, "%s", label_get_text(TO_VIEW(view->first_child, Label)));
	describe_drop(info, place);
	return true;
}

static void create_dragging(ReviewDemo *review) {
	static char *const names[DRAG_CARD_COUNT] = {"文字", "网址", "图片文件"};
	static const DraggingDestination box_destination = {
		.types = DRAG_TYPE_TEXT | DRAG_TYPE_URL | DRAG_TYPE_FILE, .entered = drop_box_entered, .updated = drop_box_updated,
		.exited = drop_box_exited, .perform = drop_box_perform, .ended = drop_box_exited
	};
	static const DraggingDestination file_destination = {
		.types = DRAG_TYPE_FILE, .entered = drop_box_entered, .updated = drop_box_updated, .exited = drop_box_exited, .perform = drop_box_perform, .ended = drop_box_exited
	};
	static const DraggingDestination row_destination = {
		.types = DRAG_TYPE_TEXT | DRAG_TYPE_URL | DRAG_TYPE_FILE, .entered = drop_row_entered, .exited = drop_row_exited, .perform = drop_row_perform, .ended = drop_row_exited
	};
	static const ViewResponder box_responder = {.dragging_destination = &box_destination}, file_responder = {.dragging_destination = &file_destination};
	static const ViewResponder row_responder = {.dragging_destination = &row_destination};
	for (int i = 0; i < DRAG_CARD_COUNT; i++) {
		View *card = add_box(review, (SDL_FRect){(float)i * 72, 24, 64, 64}, 14, drag_colors[i]);
		view_add_subview(card, &create_text(review, names[i], 13, (SDL_Color){255, 255, 255, 255})->base);
		view_add_pan_gesture(card, drag_card);
	}
	add_caption(review, "拖出去，也可以拖到别的应用", 0, 0);
	static char *const titles[] = {"都接收", "只接收文件"};
	for (int i = 0; i < 2; i++) {
		View *box = add_box(review, (SDL_FRect){0, 108 + (float)i * 118, 208, 104}, 16, COLOR_WINDOW_BACKGROUND);
		box->border = (Border){.width = 1, .color = COLOR_SEPARATOR};
		box->responder = i ? &file_responder : &box_responder;
		view_add_subview(box, &create_text(review, titles[i], 15, COLOR_SECONDARY_LABEL)->base);
	}
	add_caption(review, "拖到边缘停住，会自动滚动", 230, 0);
	ScrollView *scroll = &review->scroll;
	scroll_view_init(scroll);
	set_size(&scroll->base, 200, 306);
	scroll->base.background = background_color(COLOR_WINDOW_BACKGROUND);
	scroll->base.corner_radius = (CornerRadii){12, 12, 12, 12};
	place(review, &review->stage, &scroll->base, 230, 24);
	static char rows[DROP_ROW_COUNT][16];
	for (int i = 0; i < DROP_ROW_COUNT; i++) {
		SDL_snprintf(rows[i], sizeof rows[i], "第 %d 行", i + 1);
		View *row = &review->boxes[review->box_count++];
		view_init(row);
		set_size(row, 200, 30);
		row->alignment_y = 0.5f;
		row->padding.left = 14;
		row->responder = &row_responder;
		view_add_subview(row, &create_text(review, rows[i], 13, COLOR_LABEL)->base);
		view_add_subview(&scroll->base, row);
	}
	SDL_strlcpy(review->info_text, "按住上面的方块拖动", sizeof review->info_text);
	add_info(review, 0, 348);
	add_control(review, "慢放：关", toggle_slow);
}

// MARK: ---拖动排序---
enum { TASK_COUNT = 20, TILE_SECTIONS = 2, TILE_COUNT = 24 };

// 负数为分组的标题。
static int tasks[TASK_COUNT];
static struct { int items[TILE_COUNT], count; } tiles[TILE_SECTIONS];
static char dragged_task[32];

static const char *get_task_name(int task) {
	static char *const groups[] = {"待办", "已完成"};
	static char *const names[] = {
		"买菜", "写周报", "给妈妈打电话", "交水电费", "整理照片", "预约体检", "回复邮件", "取快递", "浇花",
		"修自行车", "续借图书", "订车票", "打扫房间", "看牙医", "练琴", "备份电脑", "洗衣服", "遛狗"
	};
	return task < 0 ? groups[-task - 1] : names[task];
}

static int SDLCALL get_task_count(TableView *table) {
	(void)table;
	return TASK_COUNT;
}

static bool SDLCALL is_task_group(TableView *table, int row) {
	(void)table;
	return tasks[row] < 0;
}

static View *SDLCALL get_task_cell(TableView *table, int row) {
	bool group = tasks[row] < 0;
	Label *label = (Label *)table_view_dequeue(table, group ? "group" : "task");
	if (!label) {
		label = label_create(NULL);
		label_set_font(label, group ? 12 : 14, group ? FONT_WEIGHT_BOLD : FONT_WEIGHT_REGULAR);
		label->text_color = group ? COLOR_SECONDARY_LABEL : COLOR_LABEL;
		label->base.padding.left = 12;
		label->base.alignment_y = 0.5f;
		if (group) label->base.background = background_color(COLOR_WINDOW_BACKGROUND);
	}
	label_set_text(label, get_task_name(tasks[row]));
	return &label->base;
}

static void show_moved(const char *name, const char *place) {
	SDL_snprintf(current->info_text, sizeof current->info_text, "%s移到了%s", name, place);
	update_info(current);
}

static void SDLCALL move_task(TableView *table, int from, int to) {
	(void)table;
	int task = tasks[from], step = from < to ? 1 : -1;
	for (int i = from; i != to; i += step) tasks[i] = tasks[i + step];
	tasks[to] = task;
	int row = to;
	while (row > 0 && tasks[row] >= 0) row--;
	show_moved(get_task_name(task), get_task_name(tasks[row]));
}

static bool SDLCALL get_task_content(TableView *table, int row, DraggingItem *item) {
	(void)table;
	SDL_strlcpy(dragged_task, get_task_name(tasks[row]), sizeof dragged_task);
	item->text = dragged_task;
	return true;
}

static int SDLCALL get_tile_sections(GridView *grid) {
	(void)grid;
	return TILE_SECTIONS;
}

static int SDLCALL get_tile_count(GridView *grid, int section) {
	(void)grid;
	return tiles[section].count;
}

static View *SDLCALL get_tile_cell(GridView *grid, GridPath path) {
	Label *label = (Label *)grid_view_dequeue(grid, "tile");
	if (!label) {
		label = label_create(NULL);
		label_set_font(label, 17, FONT_WEIGHT_BOLD);
		label->text_color = (SDL_Color){255, 255, 255, 255};
		label->base.alignment_x = label->base.alignment_y = 0.5f;
		label->base.corner_radius = (CornerRadii){10, 10, 10, 10};
	}
	static char names[TILE_COUNT][4];
	int tile = tiles[path.section].items[path.item];
	SDL_snprintf(names[tile], sizeof names[tile], "%d", tile + 1);
	label_set_text(label, names[tile]);
	float hue = (float)tile / TILE_COUNT * 2 * SDL_PI_F;
	label->base.background = background_color((SDL_Color){
		(Uint8)(130 + 100 * SDL_cosf(hue)), (Uint8)(130 + 100 * SDL_cosf(hue - 2.1f)), (Uint8)(130 + 100 * SDL_cosf(hue + 2.1f)), 255
	});
	return &label->base;
}

static View *SDLCALL get_tile_header(GridView *grid, int section) {
	Label *label = (Label *)grid_view_dequeue(grid, "header");
	if (!label) {
		label = label_create(NULL);
		label_set_font(label, 12, FONT_WEIGHT_BOLD);
		label->text_color = COLOR_SECONDARY_LABEL;
		label->base.alignment_y = 0.5f;
	}
	label_set_text(label, section ? "收藏" : "全部");
	return &label->base;
}

static void SDLCALL move_tile(GridView *grid, GridPath from, GridPath to) {
	(void)grid;
	int tile = tiles[from.section].items[from.item];
	for (int i = from.item; i < tiles[from.section].count - 1; i++) tiles[from.section].items[i] = tiles[from.section].items[i + 1];
	tiles[from.section].count--;
	for (int i = tiles[to.section].count++; i > to.item; i--) tiles[to.section].items[i] = tiles[to.section].items[i - 1];
	tiles[to.section].items[to.item] = tile;
	char name[24], place[48];
	SDL_snprintf(name, sizeof name, "方块 %d ", tile + 1);
	SDL_snprintf(place, sizeof place, "“%s”第 %d 个", to.section ? "收藏" : "全部", to.item + 1);
	show_moved(name, place);
}

static void create_reorder(ReviewDemo *review) {
	static const TableDragging task_dragging = {.move_row = move_task, .item_for_row = get_task_content, .outside_application = DRAG_OPERATION_COPY};
	static const GridDragging tile_dragging = {.move_item = move_tile};
	for (int i = 0, task = 0; i < TASK_COUNT; i++) tasks[i] = i == 0 ? -1 : i == 8 ? -2 : task++;
	for (int i = 0; i < TILE_COUNT; i++) {
		int section = i >= 14;
		tiles[section].items[section ? i - 14 : i] = i;
	}
	tiles[0].count = 14;
	tiles[1].count = TILE_COUNT - 14;

	add_caption(review, "表格", 0, 0);
	TableView *table = &review->table;
	table_view_init(table);
	table->row_count = get_task_count;
	table->cell_for_row = get_task_cell;
	table->is_header = is_task_group;
	table->row_height = 32;
	table->allows_multiple_selection = true;
	table->dragging = &task_dragging;
	set_size(&table->base, 200, 316);
	table->base.background = background_color(COLOR_WINDOW_BACKGROUND);
	table->base.corner_radius = (CornerRadii){12, 12, 12, 12};
	place(review, &review->stage, &table->base, 0, 24);

	add_caption(review, "网格", 220, 0);
	static const GridItem tile = {.width = GRID_FRACTIONAL_WIDTH(1 / 4.0f), .height = GRID_FRACTIONAL_HEIGHT(1), .content_insets = {3, 3, 3, 3}};
	static const GridGroup line = {.width = GRID_FRACTIONAL_WIDTH(1), .height = GRID_FRACTIONAL_WIDTH(1 / 4.0f), .axis = AXIS_HORIZONTAL, .subitems = {&tile}};
	static const GridSection section = {.group = &line, .header = {.height = GRID_ABSOLUTE(26)}};
	GridView *grid = &review->grid;
	grid_view_init(grid);
	grid->layout = &section;
	grid->section_count = get_tile_sections;
	grid->item_count = get_tile_count;
	grid->cell_for_item = get_tile_cell;
	grid->header_for_section = get_tile_header;
	grid->allows_multiple_selection = true;
	grid->dragging = &tile_dragging;
	grid->base.padding = (EdgeInset){6, 10, 10, 10};
	set_size(&grid->base, 220, 316);
	grid->base.background = background_color(COLOR_WINDOW_BACKGROUND);
	grid->base.corner_radius = (CornerRadii){12, 12, 12, 12};
	place(review, &review->stage, &grid->base, 220, 24);
	SDL_strlcpy(review->info_text, "按住一行或一个方块拖动", sizeof review->info_text);
	add_info(review, 0, 356);
	add_control(review, "慢放：关", toggle_slow);
}

// MARK: ---手势---
static struct { float scale, rotation; SDL_FPoint translation; } photo_start;

static void show_photo_state(const View *photo) {
	const Transform *transform = &photo->transform;
	SDL_snprintf(current->info_text, sizeof current->info_text, "%.2f 倍，%.0f 度", (double)transform->scale_x, (double)transform->rotation);
	update_info(current);
}

// 改变大小和角度，手指下面的一点保持不动。
static void transform_photo(GestureRecognizer *gesture, float scale, float rotation) {
	View *photo = gesture->view;
	SDL_FPoint before = view_convert_to_root(photo, gesture->location);
	photo->transform.scale_x = photo->transform.scale_y = SDL_clamp(scale, 0.4f, 4.0f);
	photo->transform.rotation = rotation;
	SDL_FPoint after = view_convert_to_root(photo, gesture->location);
	photo->transform.translation.x += before.x - after.x;
	photo->transform.translation.y += before.y - after.y;
	show_photo_state(photo);
}

static void SDLCALL magnify_photo(GestureRecognizer *pinch) {
	const Transform *transform = &pinch->view->transform;
	if (pinch->state == GESTURE_BEGAN) photo_start.scale = transform->scale_x;
	transform_photo(pinch, photo_start.scale * (1 + pinch->magnification), transform->rotation);
}

static void SDLCALL rotate_photo(GestureRecognizer *turn) {
	const Transform *transform = &turn->view->transform;
	if (turn->state == GESTURE_BEGAN) photo_start.rotation = transform->rotation;
	float rotation = photo_start.rotation + turn->rotation;
	if (turn->state == GESTURE_ENDED) { // 松开时转正
		float upright = SDL_roundf(rotation / 90) * 90;
		if (SDL_fabsf(rotation - upright) < 8) rotation = upright;
		animation_begin(turn->view, ANIMATION_SPRING(0.3f, 0));
	}
	transform_photo(turn, transform->scale_x, rotation);
	if (turn->state == GESTURE_ENDED) animation_end();
}

static void SDLCALL move_photo(GestureRecognizer *pan) {
	Transform *transform = &pan->view->transform;
	if (pan->state == GESTURE_BEGAN) photo_start.translation = transform->translation;
	transform->translation = (SDL_FPoint){photo_start.translation.x + pan->translation.x, photo_start.translation.y + pan->translation.y};
}

static void SDLCALL reset_photo(Button *button, void *context) {
	(void)button;
	ReviewDemo *review = context;
	animation_begin(&review->stage, ANIMATION_SPRING(0.4f, 0.15f));
	review->boxes[1].transform = TRANSFORM_IDENTITY;
	animation_end();
	show_photo_state(&review->boxes[1]);
}

static void SDLCALL press_tile(GestureRecognizer *press) {
	View *tile = press->view;
	int index = (int)(tile - &current->boxes[2]);
	if (press->state == GESTURE_CHANGED) return;
	bool held = press->state == GESTURE_BEGAN;
	animation_begin(tile, ANIMATION_SPRING(0.3f, 0.3f));
	tile->transform.scale_x = tile->transform.scale_y = held ? 1.12f : 1;
	tile->shadow.opacity = held ? 0.35f : 0;
	animation_end();
	SDL_snprintf(current->info_text, sizeof current->info_text, held ? "长按了第 %d 个" : "松开了第 %d 个", index + 1);
	update_info(current);
}

static void SDLCALL tap_tile(GestureRecognizer *tap) {
	SDL_snprintf(current->info_text, sizeof current->info_text, "点击了第 %d 个", (int)(tap->view - &current->boxes[2]) + 1);
	update_info(current);
}

static void create_gestures(ReviewDemo *review) {
	static const Gradient sunset = {.end = {1, 1}, .stop_count = 3, .stops = {{.color = {255, 149, 0, 255}}, {.color = {255, 45, 85, 255}}, {.color = {88, 86, 214, 255}}}};
	add_caption(review, "在卡片上用两指缩放和旋转，按住拖动", 0, 0);
	View *area = add_box(review, (SDL_FRect){0, 24, STAGE_WIDTH, 236}, 14, COLOR_WINDOW_BACKGROUND);
	area->clip_to_bounds = true;
	View *photo = &review->boxes[review->box_count++];
	view_init(photo);
	set_size(photo, 180, 120);
	photo->corner_radius = (CornerRadii){16, 16, 16, 16};
	photo->background = background_gradient(&sunset);
	photo->shadow = (Shadow){.color = {0, 0, 0, 255}, .radius = 14, .offset_y = 4, .opacity = 0.3f};
	photo->alignment_x = photo->alignment_y = 0.5f;
	view_add_subview(area, photo);
	view_add_subview(photo, &create_text(review, "双指试试 🖐", 18, (SDL_Color){255, 255, 255, 255})->base);
	view_add_magnification_gesture(photo, magnify_photo);
	view_add_rotation_gesture(photo, rotate_photo);
	view_add_pan_gesture(photo, move_photo);

	add_caption(review, "按住不放，或者点一下", 0, 276);
	for (int i = 0; i < 4; i++) {
		View *tile = add_box(review, (SDL_FRect){(float)i * 112, 300, 104, 56}, 12, drag_colors[i % DRAG_CARD_COUNT]);
		tile->shadow = (Shadow){.color = {0, 0, 0, 255}, .radius = 14, .offset_y = 5};
		static char *const names[] = {"一", "二", "三", "四"};
		view_add_subview(tile, &create_text(review, names[i], 17, (SDL_Color){255, 255, 255, 255})->base);
		view_add_press_gesture(tile, press_tile);
		view_add_tap_gesture(tile, tap_tile);
	}
	SDL_strlcpy(review->info_text, "1.00 倍，0 度", sizeof review->info_text);
	add_info(review, 0, 372);
	add_control(review, "复位", reset_photo);
}

// MARK: ---放大内容---
enum { MAP_COLUMNS = 6, MAP_ROWS = 4 };

static void SDLCALL show_magnification(ScrollView *scroll) {
	SDL_snprintf(current->info_text, sizeof current->info_text, "%.2f 倍", (double)scroll_view_get_magnification(scroll));
	update_info(current);
}

static void SDLCALL tap_place(GestureRecognizer *tap) {
	int index = (int)(tap->view - &current->boxes[1]);
	SDL_snprintf(current->info_text, sizeof current->info_text, "%.2f 倍，点击了第 %d 块", (double)scroll_view_get_magnification(&current->scroll), index + 1);
	update_info(current);
}

static void SDLCALL show_whole_map(Button *button, void *context) {
	(void)button;
	ReviewDemo *review = context;
	const View *map = &review->boxes[0];
	scroll_view_magnify_to_fit(&review->scroll, (SDL_FRect){map->x, map->y, map->width, map->height}, true);
}

// 以正在看的位置为中心。
static void magnify_map(ReviewDemo *review, float magnification) {
	ScrollView *scroll = &review->scroll;
	SDL_FPoint origin = scroll_view_get_offset(scroll);
	float now = scroll_view_get_magnification(scroll);
	scroll_view_set_magnification(scroll, magnification, (SDL_FPoint){
		scroll->base.x + origin.x + scroll->base.width / now / 2, scroll->base.y + origin.y + scroll->base.height / now / 2
	}, true);
}

static void SDLCALL show_actual_size(Button *button, void *context) {
	(void)button;
	magnify_map(context, 1);
}

static void SDLCALL show_triple_size(Button *button, void *context) {
	(void)button;
	magnify_map(context, 3);
}

static void create_zoom(ReviewDemo *review) {
	static const Gradient ground = {.end = {1, 1}, .stop_count = 3, .stops = {{.color = {204, 229, 214, 255}}, {.color = {190, 215, 240, 255}}, {.color = {232, 218, 240, 255}}}};
	View *map = &review->boxes[review->box_count++];
	view_init(map);
	set_size(map, 880, 680);
	map->background = background_gradient(&ground);
	map->view_class = &placed_class;
	static char names[MAP_COLUMNS * MAP_ROWS][4], notes[MAP_COLUMNS * MAP_ROWS][64];
	for (int i = 0; i < MAP_COLUMNS * MAP_ROWS; i++) {
		View *tile = &review->boxes[review->box_count++];
		view_init(tile);
		set_size(tile, 124, 134);
		tile->corner_radius = (CornerRadii){14, 14, 14, 14};
		tile->background = background_color(drag_colors[(i + i / MAP_COLUMNS) % DRAG_CARD_COUNT]);
		tile->shadow = (Shadow){.color = {0, 0, 0, 255}, .radius = 8, .offset_y = 2, .opacity = 0.2f};
		tile->alignment_x = tile->alignment_y = 0.5f;
		tile->spacing = 6;
		SDL_snprintf(names[i], sizeof names[i], "%d", i + 1);
		SDL_snprintf(notes[i], sizeof notes[i], "放大才看得清的小字 %d", i + 1);
		view_add_subview(tile, &create_text(review, names[i], 30, (SDL_Color){255, 255, 255, 255})->base);
		view_add_subview(tile, &create_text(review, notes[i], 6, (SDL_Color){255, 255, 255, 255})->base);
		view_add_tap_gesture(tile, tap_place);
		place(review, map, tile, 18 + (float)(i % MAP_COLUMNS) * 144, 28 + (float)(i / MAP_COLUMNS) * 162);
	}
	ScrollView *scroll = &review->scroll;
	scroll_view_init(scroll);
	scroll->horizontal = scroll->allows_magnification = true;
	scroll->max_magnification = 8;
	scroll->magnification_changed = show_magnification;
	scroll->base.background = background_color(COLOR_WINDOW_BACKGROUND);
	scroll->base.corner_radius = (CornerRadii){14, 14, 14, 14};
	set_size(&scroll->base, STAGE_WIDTH, 340);
	view_add_subview(&scroll->base, map);
	place(review, &review->stage, &scroll->base, 0, 0);
	SDL_strlcpy(review->info_text, "1.00 倍", sizeof review->info_text);
	add_info(review, 0, 356);
	add_control(review, "看到全部", show_whole_map);
	add_control(review, "原来的大小", show_actual_size);
	add_control(review, "放大到 3 倍", show_triple_size);
}

// MARK: ---菜单快捷键---
enum { SQUARE_COUNT = 7 };
static struct { int count; float scale; bool locked; } squares;

// 第 0 个是底板，之后是方块。
static void update_squares(ReviewDemo *review) {
	animation_begin(&review->stage, ANIMATION_SPRING(0.35f, 0.25f));
	for (int i = 0; i < SQUARE_COUNT; i++) {
		Transform *transform = &review->boxes[i + 1].transform;
		transform->scale_x = transform->scale_y = i < squares.count ? squares.scale : 0;
	}
	animation_end();
}

static void finish_command(MenuItem *item) {
	ReviewDemo *review = current;
	SDL_snprintf(review->info_text, sizeof review->info_text, "第 %d 次：%s", ++review->clicks, menu_item_get_title(item));
	update_info(review);
	update_squares(review);
}

static void SDLCALL create_square(MenuItem *item) {
	squares.count++;
	finish_command(item);
}

static void SDLCALL remove_square(MenuItem *item) {
	squares.count--;
	finish_command(item);
}

static void SDLCALL remove_all_squares(MenuItem *item) {
	squares.count = 0;
	finish_command(item);
}

// userdata 指向每次改变的倍数，0 为恢复。
static void SDLCALL zoom_squares(MenuItem *item) {
	float factor = *(const float *)item->userdata;
	squares.scale = factor > 0 ? SDL_clamp(squares.scale * factor, 0.4f, 1.35f) : 1;
	finish_command(item);
}

static void SDLCALL update_square_menu(Menu *menu) {
	for (MenuItem *item = menu->first_item; item; item = item->next)
		item->enabled = item->action == create_square ? !squares.locked && squares.count < SQUARE_COUNT : squares.count > 0;
}

static void SDLCALL toggle_locked(Button *button, void *context) {
	squares.locked = !squares.locked;
	button_set_title(button, squares.locked ? "“新建”：已关闭" : "“新建”：可用");
	request_layout(context);
}

static void create_shortcuts(ReviewDemo *review) {
	static const float larger = 1.15f, smaller = 1 / 1.15f, normal = 0;
	squares.count = 3;
	squares.scale = 1;
	squares.locked = false;
	View *area = add_box(review, (SDL_FRect){0, 0, STAGE_WIDTH, 110}, 14, COLOR_WINDOW_BACKGROUND);
	area->view_class = &placed_class;
	for (int i = 0; i < SQUARE_COUNT; i++) {
		View *square = &review->boxes[review->box_count++];
		view_init(square);
		set_size(square, 44, 44);
		square->corner_radius = (CornerRadii){10, 10, 10, 10};
		square->background = background_color(drag_colors[i % DRAG_CARD_COUNT]);
		square->transform.scale_x = square->transform.scale_y = i < squares.count;
		place(review, area, square, 15 + (float)i * 61, 33);
	}

	Menu *menu = add_menu(review), *file = menu_create(), *show = menu_create();
	menu_add_item(menu, "方块", NULL, 0)->submenu = file;
	menu_add_item(menu, "显示", NULL, 0)->submenu = show;
	file->needs_update = update_square_menu;
	menu_add_item(file, "新建", create_square, SDLK_N);
	menu_add_item(file, "删除", remove_square, SDLK_BACKSPACE)->key_equivalent_modifiers = SDL_KMOD_NONE;
	menu_add_item(file, "全部删除", remove_all_squares, SDLK_BACKSPACE)->key_equivalent_modifiers |= SDL_KMOD_SHIFT;
	menu_add_item(show, "放大", zoom_squares, SDLK_PLUS)->userdata = (void *)&larger;
	MenuItem *same = menu_add_item(show, "放大", zoom_squares, SDLK_EQUALS); // 不按 Shift 也可以
	same->hidden = same->allows_key_equivalent_when_hidden = true;
	same->userdata = (void *)&larger;
	menu_add_item(show, "缩小", zoom_squares, SDLK_MINUS)->userdata = (void *)&smaller;
	menu_add_item(show, "实际大小", zoom_squares, SDLK_0)->userdata = (void *)&normal;
	menu_set_main_menu(menu);

#ifdef SDL_PLATFORM_APPLE
	static char *const lines[] = {"新建  ⌘N", "删除  ⌫", "全部删除  ⇧⌘⌫", "放大  ⌘+ 或 ⌘=", "缩小  ⌘-", "实际大小  ⌘0"};
#else
	static char *const lines[] = {"新建  Ctrl+N", "删除  Backspace", "全部删除  Ctrl+Shift+Backspace", "放大  Ctrl++ 或 Ctrl+=", "缩小  Ctrl+-", "实际大小  Ctrl+0"};
#endif
	for (int i = 0; i < (int)SDL_arraysize(lines); i++) add_caption(review, lines[i], (float)(i / 3) * 220, 126 + (float)(i % 3) * 24);
	add_caption(review, "在输入框里打字，再按上面的快捷键", 0, 216);
	add_field(review, 0, 0, 240, "点这里打字");
	Button *button = &review->buttons[review->button_count++];
	button_init(button, "弹出主菜单");
	button_set_action(button, pop_up_below, review, NULL);
	place(review, &review->stage, &button->base, 230, 240);
	SDL_strlcpy(review->info_text, "还没有按快捷键", sizeof review->info_text);
	add_info(review, 0, 392);
	add_control(review, "“新建”：可用", toggle_locked);
}

// MARK: ---菜单栏---
static void SDLCALL show_command(MenuItem *item) {
	ReviewDemo *review = current;
	SDL_snprintf(review->info_text, sizeof review->info_text, "第 %d 次：%s", ++review->clicks, menu_item_get_title(item));
	update_info(review);
}

static void SDLCALL toggle_spinner(MenuItem *item) {
	View *spinner = &current->boxes[1];
	spinner->hidden = !spinner->hidden;
	show_command(item);
}

// userdata 为颜色的序号。
static void SDLCALL choose_color(MenuItem *item) {
	current->step = (int)(intptr_t)item->userdata;
	animation_begin(&current->stage, ANIMATION_EASE_IN_OUT(0.3f));
	current->boxes[1].background = background_color(drag_colors[current->step]);
	animation_end();
	show_command(item);
}

// 每次打开之前更新对勾。
static void SDLCALL update_color_menu(Menu *menu) {
	for (MenuItem *item = menu->first_item; item; item = item->next)
		item->state = (int)(intptr_t)item->userdata == current->step ? MENU_ITEM_ON : MENU_ITEM_OFF;
}

static void SDLCALL update_example_menu(Menu *menu) {
	menu_item_set_title(menu->first_item, current->boxes[1].hidden ? "显示方块" : "隐藏方块");
}

static void SDLCALL toggle_menu_bar(Button *button, void *context) {
	ReviewDemo *review = context;
	bool shown = menu_get_main_menu();
	menu_set_main_menu(shown ? NULL : review->menus[0]);
	button_set_title(button, shown ? "主菜单：已移除" : "主菜单：显示");
	request_layout(review);
}

static void create_menu_bar(ReviewDemo *review) {
	View *area = add_box(review, (SDL_FRect){0, 0, STAGE_WIDTH, 170}, 14, COLOR_WINDOW_BACKGROUND);
	View *spinner = &review->boxes[review->box_count++];
	view_init(spinner);
	set_size(spinner, 72, 72);
	spinner->corner_radius = (CornerRadii){16, 16, 16, 16};
	spinner->background = background_color(drag_colors[0]);
	view_add_subview(area, spinner);
	Animation turning = ANIMATION_LINEAR(4);
	turning.repeat_count = ANIMATION_FOREVER;
	animation_begin(&review->stage, turning);
	spinner->transform.rotation = 360;
	animation_end();

	Menu *menu = add_menu(review), *example = menu_create(), *color = menu_create(), *help = menu_create();
	menu_add_item(menu, "验收", NULL, 0)->submenu = menu_create_application_menu(show_command, show_command);
	menu_add_item(menu, "示例", NULL, 0)->submenu = example;
	menu_add_item(menu, "帮助", NULL, 0)->submenu = help;
	example->needs_update = update_example_menu;
	menu_add_item(example, "隐藏方块", toggle_spinner, SDLK_B);
	menu_add_item(example, "颜色", NULL, 0)->submenu = color;
	color->needs_update = update_color_menu;
	static char *const names[] = {"蓝色", "绿色", "橙色"};
	for (int i = 0; i < DRAG_CARD_COUNT; i++) menu_add_item(color, names[i], choose_color, (SDL_Keycode)('1' + i))->userdata = (void *)(intptr_t)i;
	menu_add_separator(example);
	menu_add_item(example, "部分打开", show_command, 0)->state = MENU_ITEM_MIXED;
	menu_add_item(example, "不可用", show_command, SDLK_K)->enabled = false;
	help->role = MENU_ROLE_HELP;
	menu_add_item(help, "怎样使用", show_command, SDLK_QUESTION);
	menu_set_main_menu(menu);

	Button *button = &review->buttons[review->button_count++];
	button_init(button, "在窗口里弹出");
	button_set_action(button, pop_up_below, review, NULL);
	place(review, &review->stage, &button->base, 0, 190);
	add_caption(review, "Linux 没有菜单栏，用这种方式", 130, 196);
	SDL_strlcpy(review->info_text, "还没有选择", sizeof review->info_text);
	add_info(review, 0, 392);
	add_control(review, "主菜单：显示", toggle_menu_bar);
}

// MARK: ---通用命令---
enum { FRUIT_COUNT = 8, COMMAND_STAR = COMMAND_CUSTOM };
static struct { char names[FRUIT_COUNT][24]; bool starred[FRUIT_COUNT]; int count; } fruits;

static int SDLCALL count_fruits(TableView *table) {
	(void)table;
	return fruits.count;
}

static View *SDLCALL create_fruit(TableView *table, int row) {
	Label *label = (Label *)table_view_dequeue(table, "fruit");
	if (!label) {
		label = label_create(NULL);
		label_set_font(label, 14, FONT_WEIGHT_REGULAR);
		label->base.alignment_y = 0.5f;
		label->base.padding = (EdgeInset){.left = 10};
	}
	label_set_text(label, fruits.names[row]);
	label->text_color = fruits.starred[row] ? (SDL_Color){255, 149, 0, 255} : COLOR_LABEL;
	return &label->base;
}

static void show_command_result(const char *text) {
	SDL_snprintf(current->info_text, sizeof current->info_text, "第 %d 次：%s", ++current->clicks, text);
	update_info(current);
}

// 表格的外层，只有它知道每一行是什么，所以由它响应拷贝、删除和自己的命令。
static CommandState SDLCALL validate_fruit_command(View *view, Command command, MenuItem *item) {
	(void)view;
	if (command != COMMAND_COPY && command != COMMAND_DELETE && command != (Command)COMMAND_STAR) return COMMAND_UNHANDLED;
	TableView *table = &current->table;
	bool all_starred = true;
	for (int i = 0; i < fruits.count; i++) all_starred &= !table_view_is_selected(table, i) || fruits.starred[i];
	int count = table_view_get_selected_count(table);
	if (item && command == (Command)COMMAND_STAR) menu_item_set_title(item, count && all_starred ? "取消星标" : "加星标");
	return count ? COMMAND_ENABLED : COMMAND_DISABLED;
}

static void SDLCALL perform_fruit_command(View *view, Command command) {
	(void)view;
	TableView *table = &current->table;
	char text[FRUIT_COUNT * 24] = "", message[64];
	int count = table_view_get_selected_count(table), kept = 0;
	bool all_starred = true;
	for (int i = 0; i < fruits.count; i++) all_starred &= !table_view_is_selected(table, i) || fruits.starred[i];
	for (int i = 0; i < fruits.count; i++) {
		bool selected = table_view_is_selected(table, i);
		if (selected && command == COMMAND_COPY) {
			if (*text) SDL_strlcat(text, "、", sizeof text);
			SDL_strlcat(text, fruits.names[i], sizeof text);
		}
		if (selected && command == (Command)COMMAND_STAR) fruits.starred[i] = !all_starred;
		if (selected && command == COMMAND_DELETE) continue;
		SDL_memmove(fruits.names[kept], fruits.names[i], sizeof fruits.names[0]);
		fruits.starred[kept++] = fruits.starred[i];
	}
	fruits.count = kept;
	if (command == COMMAND_COPY) SDL_SetClipboardText(text);
	else table_view_reload(table);
	SDL_snprintf(message, sizeof message, "表格%s了 %d 行", command == COMMAND_COPY ? "拷贝" : command == COMMAND_DELETE ? "删除" : "标记", count);
	show_command_result(message);
}

// 表格响应时再改成“取消星标”。
static void SDLCALL reset_star_title(Menu *menu) {
	menu_item_set_title(menu->last_item, "加星标");
}

static void SDLCALL send_toolbar_command(Button *button, void *context) {
	Command command = *(const Command *)context;
	if (!view_send_command(&button->base, command)) show_command_result("正在使用的控件不支持，或者没有选中内容");
}

static void create_commands(ReviewDemo *review) {
	static const ViewResponder responder = {.validate_command = validate_fruit_command, .perform_command = perform_fruit_command};
	static const char *const names[FRUIT_COUNT] = {"苹果", "香蕉", "橙子", "葡萄", "西瓜", "草莓", "桃子", "梨"};
	fruits.count = FRUIT_COUNT;
	for (int i = 0; i < FRUIT_COUNT; i++) {
		SDL_strlcpy(fruits.names[i], names[i], sizeof fruits.names[i]);
		fruits.starred[i] = false;
	}
	static char *const titles[] = {"拷贝", "粘贴", "全选", "删除"};
	static Command commands[] = {COMMAND_COPY, COMMAND_PASTE, COMMAND_SELECT_ALL, COMMAND_DELETE};
	for (int i = 0; i < 4; i++) {
		Button *button = &review->buttons[review->button_count++];
		button_init(button, titles[i]);
		button_set_action(button, send_toolbar_command, &commands[i], NULL);
		place(review, &review->stage, &button->base, (float)i * 70, 0);
	}
	add_caption(review, "工具栏的按钮，发送给正在使用的控件", 0, 34);

	View *box = add_box(review, (SDL_FRect){0, 60, 205, 268}, 12, COLOR_WINDOW_BACKGROUND);
	box->view_class = &placed_class;
	box->responder = &responder;
	TableView *table = &review->table;
	table_view_init(table);
	table->row_count = count_fruits;
	table->cell_for_row = create_fruit;
	table->row_height = 32;
	table->allows_multiple_selection = true;
	table->base.padding = (EdgeInset){6, 6, 6, 6};
	set_size(&table->base, 205, 268);
	place(review, box, &table->base, 0, 0);
	add_field(review, 0, 235, 60, "第一个输入框");
	add_field(review, 1, 235, 104, "第二个输入框");

	Menu *menu = add_menu(review), *edit = menu_create_edit_menu();
	menu_add_item(menu, "编辑", NULL, 0)->submenu = edit;
	menu_add_separator(edit);
	menu_add_command(edit, "加星标", (Command)COMMAND_STAR, SDLK_D);
	edit->needs_update = reset_star_title;
	menu_set_main_menu(menu);
	Button *button = &review->buttons[review->button_count++];
	button_init(button, "弹出主菜单");
	button_set_action(button, pop_up_below, review, NULL);
	place(review, &review->stage, &button->base, 235, 150);
	SDL_strlcpy(review->info_text, "点一下表格或输入框，再使用命令", sizeof review->info_text);
	add_info(review, 0, 392);
}

// MARK: ---松开按键和修饰键---
enum { MODIFIER_COUNT = 8, ROLLER_SIZE = 44, FIELD_HEIGHT = 200 };
#ifdef SDL_PLATFORM_APPLE
static const SDL_Keymod shown_modifiers[MODIFIER_COUNT] = {SDL_KMOD_CAPS, SDL_KMOD_LSHIFT, SDL_KMOD_LCTRL, SDL_KMOD_LALT, SDL_KMOD_LGUI, SDL_KMOD_RGUI, SDL_KMOD_RALT, SDL_KMOD_RSHIFT};
static char *const modifier_names[MODIFIER_COUNT] = {"⇪", "左 ⇧", "左 ⌃", "左 ⌥", "左 ⌘", "右 ⌘", "右 ⌥", "右 ⇧"};
#else
static const SDL_Keymod shown_modifiers[MODIFIER_COUNT] = {SDL_KMOD_CAPS, SDL_KMOD_LSHIFT, SDL_KMOD_LCTRL, SDL_KMOD_LGUI, SDL_KMOD_LALT, SDL_KMOD_RALT, SDL_KMOD_RCTRL, SDL_KMOD_RSHIFT};
static char *const modifier_names[MODIFIER_COUNT] = {"Caps", "左 Shift", "左 Ctrl", "左 Win", "左 Alt", "右 Alt", "右 Ctrl", "右 Shift"};
#endif

// 左、右、上、下按住的时间，0 为没有按住。boxes 依次为底板、场地、小球和键帽。
static struct { Uint64 held[4], time; bool fast; } arrows;

static int find_arrow(SDL_Keycode key) {
	static const SDL_Keycode keys[] = {SDLK_LEFT, SDLK_RIGHT, SDLK_UP, SDLK_DOWN};
	for (int i = 0; i < 4; i++) {
		if (keys[i] == key) return i;
	}
	return -1;
}

static bool SDLCALL hold_arrow(View *view, const KeyPress *press) {
	int index = find_arrow(press->key);
	if (index < 0) return false;
	if (!arrows.held[index]) arrows.held[index] = press->timestamp;
	view_set_needs_display(view);
	return true;
}

static bool SDLCALL release_arrow(View *view, const KeyPress *press) {
	static const char *const names[] = {"←", "→", "↑", "↓"};
	(void)view;
	int index = find_arrow(press->key);
	if (index < 0 || !arrows.held[index]) return false;
	SDL_snprintf(current->info_text, sizeof current->info_text, "松开了 %s，按住了 %.2f 秒", names[index], (double)(press->timestamp - arrows.held[index]) / SDL_NS_PER_SECOND);
	update_info(current);
	arrows.held[index] = 0;
	return true;
}

// 松开时会发送给别的视图，所以现在就停下。
static void SDLCALL field_focus_changed(View *view) {
	if (!view->is_first_responder) SDL_zeroa(arrows.held);
}

static bool SDLCALL focus_field(View *view, Touch *touch) {
	(void)touch;
	return view_become_first_responder(view);
}

static bool SDLCALL roll_ball(View *view, Uint64 now, Uint64 *next) {
	float x = (float)(!!arrows.held[1] - !!arrows.held[0]), y = (float)(!!arrows.held[3] - !!arrows.held[2]);
	float passed = arrows.time ? SDL_min((float)(now - arrows.time) / SDL_NS_PER_SECOND, 0.05f) : 0;
	arrows.time = x != 0 || y != 0 ? now : 0;
	if (!arrows.time) return false;
	view_request_update(next, now);
	SDL_FPoint *moved = &current->boxes[2].transform.translation;
	float distance = passed * (arrows.fast ? 600 : 220), right = (view->width - ROLLER_SIZE) / 2, bottom = (view->height - ROLLER_SIZE) / 2;
	moved->x = SDL_clamp(moved->x + x * distance, -right, right);
	moved->y = SDL_clamp(moved->y + y * distance, -bottom, bottom);
	return true;
}

static void update_keycaps(SDL_Keymod modifiers) {
	arrows.fast = modifiers & SDL_KMOD_SHIFT;
	for (int i = 0; i < MODIFIER_COUNT; i++) {
		bool held = modifiers & shown_modifiers[i];
		current->boxes[3 + i].background = background_color(held ? drag_colors[0] : COLOR_WINDOW_BACKGROUND);
		current->labels[i].text_color = held ? (SDL_Color){255, 255, 255, 255} : COLOR_SECONDARY_LABEL;
	}
}

// 场地和输入框都不响应修饰键，所以交给外面的底板。
static bool SDLCALL show_modifiers(View *view, const KeyPress *press) {
	view_set_needs_display(view);
	update_keycaps(press->modifiers);
	return true;
}

static void create_key_release(ReviewDemo *review) {
	static const ViewClass field_class = {.layout_subviews = layout_placed, .update = roll_ball};
	static const ViewResponder board_responder = {.modifiers_changed = show_modifiers};
	static const ViewResponder field_responder = {
		.touch_began = focus_field, .press_began = hold_arrow, .press_ended = release_arrow, .first_responder_changed = field_focus_changed
	};
	SDL_zero(arrows);
	View *board = add_box(review, (SDL_FRect){0, 0, STAGE_WIDTH, STAGE_HEIGHT}, 0, (SDL_Color){0});
	board->view_class = &placed_class;
	board->responder = &board_responder;
	View *field = &review->boxes[review->box_count++], *ball = &review->boxes[review->box_count++];
	view_init(field);
	set_size(field, STAGE_WIDTH, FIELD_HEIGHT);
	field->corner_radius = (CornerRadii){14, 14, 14, 14};
	field->background = background_color(COLOR_WINDOW_BACKGROUND);
	field->view_class = &field_class;
	field->responder = &field_responder;
	field->focus_rule = FOCUS_ALWAYS;
	place(review, board, field, 0, 4);
	view_init(ball);
	set_size(ball, ROLLER_SIZE, ROLLER_SIZE);
	ball->corner_radius = (CornerRadii){ROLLER_SIZE / 2.0f, ROLLER_SIZE / 2.0f, ROLLER_SIZE / 2.0f, ROLLER_SIZE / 2.0f};
	ball->background = background_color(drag_colors[2]);
	place(review, field, ball, (STAGE_WIDTH - ROLLER_SIZE) / 2.0f, (FIELD_HEIGHT - ROLLER_SIZE) / 2.0f);
	for (int i = 0; i < MODIFIER_COUNT; i++) {
		View *key = &review->boxes[review->box_count++];
		view_init(key);
		set_size(key, 50, 44);
		key->corner_radius = (CornerRadii){8, 8, 8, 8};
		key->alignment_x = key->alignment_y = 0.5f;
		view_add_subview(key, &create_text(review, modifier_names[i], 12, COLOR_SECONDARY_LABEL)->base);
		place(review, board, key, (float)i * 55.7f, 222);
	}
	update_keycaps(SDL_GetModState());
	place_field(review, board, 0, 0, 284, "点这里打字");
	SDL_strlcpy(review->info_text, "还没有按方向键", sizeof review->info_text);
	add_info(review, 0, 392);
	view_become_first_responder(field);
}

// MARK: ---鼠标的其他键---
// boxes 依次为画布、画布的内容和里面的方块。
enum { CANVAS_HEIGHT = 170, CANVAS_COLOR_COUNT = 4, CURSOR_COUNT = 7 };
static struct { SDL_FPoint origin; int color, clicks[2]; char titles[2][48]; } canvas;

static void SDLCALL pan_canvas(GestureRecognizer *pan) {
	SDL_FPoint *moved = &current->boxes[1].transform.translation;
	if (pan->state == GESTURE_BEGAN) canvas.origin = *moved;
	*moved = (SDL_FPoint){canvas.origin.x + pan->translation.x, canvas.origin.y + pan->translation.y};
	SDL_snprintf(current->info_text, sizeof current->info_text, "画布移动到 (%.0f, %.0f)", (double)moved->x, (double)moved->y);
	update_info(current);
}

// 侧键与浏览器的后退和前进相同。中键返回 false，由上面的拖动手势响应。
static bool SDLCALL switch_canvas(View *view, Touch *touch) {
	static const SDL_Color colors[CANVAS_COLOR_COUNT] = {{255, 255, 255, 255}, {214, 234, 255, 255}, {216, 245, 222, 255}, {255, 236, 209, 255}};
	bool back = touch->button == SDL_BUTTON_X1;
	if (!back && touch->button != SDL_BUTTON_X2) return false;
	canvas.color = SDL_clamp(canvas.color + (back ? -1 : 1), 0, CANVAS_COLOR_COUNT - 1);
	view->background = background_color(colors[canvas.color]);
	SDL_snprintf(current->info_text, sizeof current->info_text, "%s到第 %d 种底色", back ? "后退" : "前进", canvas.color + 1);
	update_info(current);
	return true;
}

static void SDLCALL choose_tile(MenuItem *item) {
	(void)item;
	SDL_strlcpy(current->info_text, "选择了方块自己的菜单", sizeof current->info_text);
	update_info(current);
}

static void show_first_mouse_title(int index) {
	SDL_snprintf(canvas.titles[index], sizeof canvas.titles[index], index ? "第一次就响应：%d 次" : "默认：%d 次", canvas.clicks[index]);
	label_set_text(&current->labels[index], canvas.titles[index]);
	request_layout(current);
}

static void SDLCALL count_first_mouse(GestureRecognizer *tap) {
	int index = tap->view == current->labels[1].base.parent;
	canvas.clicks[index]++;
	show_first_mouse_title(index);
}

static void create_mouse(ReviewDemo *review) {
	static const ViewResponder canvas_responder = {.other_touch_began = switch_canvas};
	static const ViewResponder first_mouse_responder = {.accepts_first_mouse = view_always_accepts_first_mouse};
	static const struct { char *title; SDL_SystemCursor shape; } cursors[CURSOR_COUNT] = {
		{"手形", SDL_SYSTEM_CURSOR_POINTER}, {"文字", SDL_SYSTEM_CURSOR_TEXT}, {"十字", SDL_SYSTEM_CURSOR_CROSSHAIR}, {"禁止", SDL_SYSTEM_CURSOR_NOT_ALLOWED},
		{"左右调整", SDL_SYSTEM_CURSOR_EW_RESIZE}, {"上下调整", SDL_SYSTEM_CURSOR_NS_RESIZE}, {"箭头", SDL_SYSTEM_CURSOR_DEFAULT}
	};
	SDL_zero(canvas);
	View *board = add_box(review, (SDL_FRect){0, 0, STAGE_WIDTH, CANVAS_HEIGHT}, 14, (SDL_Color){255, 255, 255, 255});
	board->view_class = &placed_class;
	board->responder = &canvas_responder;
	board->clip_to_bounds = true;
	GestureRecognizer *pan = view_add_pan_gesture(board, pan_canvas);
	if (pan) pan->button_mask = SDL_BUTTON_MMASK | SDL_BUTTON_RMASK;
	View *content = &review->boxes[review->box_count++];
	view_init(content);
	content->view_class = &placed_class;
	set_size(content, STAGE_WIDTH, CANVAS_HEIGHT);
	place(review, board, content, 0, 0);
	Menu *menu = review->menus[review->menu_count++] = menu_create();
	menu_add_item(menu, "方块自己的菜单", choose_tile, 0);

	// 先创建两张卡片的文字，按位置区分。
	Label *titles[] = {create_text(review, canvas.titles[0], 14, COLOR_LABEL), create_text(review, canvas.titles[1], 14, COLOR_LABEL)};
	for (int i = 0; i < 2; i++) {
		View *card = add_box(review, (SDL_FRect){(float)i * 225, 184, 215, 56}, 12, (SDL_Color){255, 255, 255, 255});
		view_add_tap_gesture(card, count_first_mouse);
		if (i) card->responder = &first_mouse_responder;
		view_add_subview(card, &titles[i]->base);
	}
	for (int i = 0; i < 6; i++) {
		View *tile = &review->boxes[review->box_count++];
		view_init(tile);
		set_size(tile, 64, 64);
		tile->corner_radius = (CornerRadii){12, 12, 12, 12};
		tile->alignment_x = tile->alignment_y = 0.5f;
		tile->background = background_color(drag_colors[i % DRAG_CARD_COUNT]);
		if (i == 4) {
			tile->menu = menu;
			view_add_subview(tile, &create_text(review, "右键", 14, (SDL_Color){255, 255, 255, 255})->base);
		}
		place(review, content, tile, 30 + (float)(i % 3) * 158, 14 + (float)(i / 3) * 78);
	}

	ScrollView *scroll = &review->scroll;
	scroll_view_init(scroll);
	set_size(&scroll->base, STAGE_WIDTH, 120);
	scroll->base.corner_radius = (CornerRadii){12, 12, 12, 12};
	scroll->base.background = background_color((SDL_Color){255, 255, 255, 255});
	for (int i = 0; i < CURSOR_COUNT * 2; i++) {
		View *row = &review->boxes[review->box_count++];
		view_init(row);
		set_size(row, STAGE_WIDTH, 40);
		row->alignment_y = 0.5f;
		row->padding.left = 14;
		row->background = background_color(i % 2 ? (SDL_Color){240, 244, 250, 255} : (SDL_Color){255, 255, 255, 255});
		row->cursor = cursors[i % CURSOR_COUNT].shape;
		view_add_subview(row, &create_text(review, cursors[i % CURSOR_COUNT].title, 13, COLOR_LABEL)->base);
		view_add_subview(&scroll->base, row);
	}
	place(review, &review->stage, &scroll->base, 0, 254);
	SDL_strlcpy(review->info_text, "还没有按中键、右键或侧键", sizeof review->info_text);
	add_info(review, 0, 392);
	for (int i = 0; i < 2; i++) show_first_mouse_title(i);
}

// MARK: ---甩动和双击---
enum { RINK_HEIGHT = 250, PUCK_SIZE = 60 };
static struct { SDL_FPoint origin, velocity; Uint64 time; GestureRecognizer *single; int color; } puck;

// 每秒减慢到原来的几分之一，碰到边缘时弹回。
static bool SDLCALL slide_puck(View *view, Uint64 now, Uint64 *next) {
	(void)view;
	SDL_FPoint *moved = &current->boxes[1].transform.translation;
	float passed = puck.time ? SDL_min((float)(now - puck.time) / SDL_NS_PER_SECOND, 0.05f) : 0;
	bool moving = SDL_fabsf(puck.velocity.x) + SDL_fabsf(puck.velocity.y) > 4;
	puck.time = moving ? now : 0;
	if (!moving) return false;
	view_request_update(next, now);
	float right = (STAGE_WIDTH - PUCK_SIZE) / 2.0f, bottom = (RINK_HEIGHT - PUCK_SIZE) / 2.0f, slowdown = SDL_expf(-2 * passed);
	float *positions[] = {&moved->x, &moved->y}, *velocities[] = {&puck.velocity.x, &puck.velocity.y}, limits[] = {right, bottom};
	for (int i = 0; i < 2; i++) {
		*positions[i] += *velocities[i] * passed;
		*velocities[i] *= slowdown;
		if (SDL_fabsf(*positions[i]) <= limits[i]) continue;
		*positions[i] = SDL_clamp(*positions[i], -limits[i], limits[i]);
		*velocities[i] *= -0.7f;
	}
	return true;
}

static void SDLCALL throw_puck(GestureRecognizer *pan) {
	SDL_FPoint *moved = &pan->view->transform.translation;
	if (pan->state == GESTURE_BEGAN) puck.origin = *moved;
	puck.velocity = pan->state == GESTURE_ENDED ? pan->velocity : (SDL_FPoint){0};
	*moved = (SDL_FPoint){
		SDL_clamp(puck.origin.x + pan->translation.x, -(STAGE_WIDTH - PUCK_SIZE) / 2.0f, (STAGE_WIDTH - PUCK_SIZE) / 2.0f),
		SDL_clamp(puck.origin.y + pan->translation.y, -(RINK_HEIGHT - PUCK_SIZE) / 2.0f, (RINK_HEIGHT - PUCK_SIZE) / 2.0f)
	};
	SDL_snprintf(current->info_text, sizeof current->info_text, "%s的速度：每秒 (%.0f, %.0f)", pan->state == GESTURE_ENDED ? "松开时" : "现在", (double)pan->velocity.x, (double)pan->velocity.y);
	update_info(current);
}

static bool SDLCALL wait_for_double(GestureRecognizer *gesture, GestureRecognizer *other) {
	(void)gesture;
	return other->taps_required == 2;
}

static void SDLCALL tap_twice_card(GestureRecognizer *tap) {
	View *card = tap->view;
	bool twice = tap->taps_required == 2;
	animation_begin(card, ANIMATION_SPRING(0.3f, 0.2f));
	if (twice) card->transform.scale_x = card->transform.scale_y = card->transform.scale_x == 1 ? 0.85f : 1;
	else card->background = background_color(drag_colors[++puck.color % DRAG_CARD_COUNT]);
	animation_end();
	SDL_strlcpy(current->info_text, twice ? "双击：改变大小" : "单击：改变颜色", sizeof current->info_text);
	update_info(current);
}

static void SDLCALL toggle_waiting(Button *button, void *context) {
	(void)context;
	bool waits = !puck.single->should_require_failure_of;
	puck.single->should_require_failure_of = waits ? wait_for_double : NULL;
	button_set_title(button, waits ? "单击等待双击：开" : "单击等待双击：关");
	request_layout(current);
}

static void create_fling(ReviewDemo *review) {
	static const ViewClass rink_class = {.layout_subviews = layout_placed, .update = slide_puck};
	SDL_zero(puck);
	View *rink = add_box(review, (SDL_FRect){0, 0, STAGE_WIDTH, RINK_HEIGHT}, 14, (SDL_Color){255, 255, 255, 255});
	rink->view_class = &rink_class;
	View *ball = &review->boxes[review->box_count++];
	view_init(ball);
	set_size(ball, PUCK_SIZE, PUCK_SIZE);
	ball->corner_radius = (CornerRadii){PUCK_SIZE / 2.0f, PUCK_SIZE / 2.0f, PUCK_SIZE / 2.0f, PUCK_SIZE / 2.0f};
	ball->background = background_color(drag_colors[2]);
	view_add_pan_gesture(ball, throw_puck);
	place(review, rink, ball, (STAGE_WIDTH - PUCK_SIZE) / 2.0f, (RINK_HEIGHT - PUCK_SIZE) / 2.0f);
	View *card = add_box(review, (SDL_FRect){0, 266, STAGE_WIDTH, 110}, 14, drag_colors[0]);
	view_add_subview(card, &create_text(review, "单击改变颜色，双击改变大小", 16, (SDL_Color){255, 255, 255, 255})->base);
	puck.single = view_add_tap_gesture(card, tap_twice_card);
	view_add_tap_gesture(card, tap_twice_card)->taps_required = 2;
	puck.single->should_require_failure_of = wait_for_double;
	add_control(review, "单击等待双击：开", toggle_waiting);
	SDL_strlcpy(review->info_text, "还没有拖动", sizeof review->info_text);
	add_info(review, 0, 392);
}

// MARK: ---视图的状态---
// boxes 依次为外层和卡片。
enum { STATE_LINE_COUNT = 12 };
static struct { char lines[STATE_LINE_COUNT][40], text[STATE_LINE_COUNT * 40]; int count; Label *label; } state_history;

static void add_state(const char *text) {
	SDL_snprintf(state_history.lines[state_history.count % STATE_LINE_COUNT], sizeof state_history.lines[0], "%d. %s", state_history.count + 1, text);
	int count = ++state_history.count;
	*state_history.text = '\0';
	for (int i = SDL_max(count - STATE_LINE_COUNT, 0); i < count; i++) {
		if (*state_history.text) SDL_strlcat(state_history.text, "\n", sizeof state_history.text);
		SDL_strlcat(state_history.text, state_history.lines[i % STATE_LINE_COUNT], sizeof state_history.text);
	}
	if (!state_history.label->base.parent) return; // 换页时，说明可能已经先销毁
	label_set_text(state_history.label, state_history.text);
	request_layout(current);
}

static void SDLCALL card_moved(View *view) { add_state(view_get_window(view) ? "进入窗口" : "离开窗口"); }
static void SDLCALL card_hidden(View *view) { (void)view; add_state("隐藏"); }
static void SDLCALL card_shown(View *view) { (void)view; add_state("重新显示"); }
static void SDLCALL card_appearance_changed(View *view) { add_state(view_is_dark(view) ? "变为深色" : "变为浅色"); }

static void SDLCALL card_became_key(View *view) {
	view->background = background_color(drag_colors[0]);
	add_state("窗口激活");
}

static void SDLCALL card_resigned_key(View *view) {
	view->background = background_color((SDL_Color){142, 142, 147, 255});
	add_state("窗口不再激活");
}

static void SDLCALL toggle_card(Button *button, void *context) {
	(void)context;
	View *outer = &current->boxes[0], *card = &current->boxes[1];
	bool shown = card->parent != NULL;
	if (shown) view_remove_from_superview(card);
	else view_add_subview(outer, card);
	current->detached = shown ? card : NULL;
	button_set_title(button, shown ? "放回卡片" : "移除卡片");
	request_layout(current);
}

static void SDLCALL toggle_outer(Button *button, void *context) {
	(void)context;
	View *outer = &current->boxes[0];
	outer->hidden = !outer->hidden;
	button_set_title(button, outer->hidden ? "显示外层" : "隐藏外层");
	request_layout(current);
}

static void SDLCALL toggle_outer_appearance(Button *button, void *context) {
	(void)context;
	View *outer = &current->boxes[0];
	outer->appearance = view_is_dark(outer) ? APPEARANCE_LIGHT : APPEARANCE_DARK;
	view_set_needs_display(&button->base);
}

static void create_states(ReviewDemo *review) {
	static const ViewClass card_class = {
		.did_move_to_window = card_moved, .did_hide = card_hidden, .did_unhide = card_shown, .did_change_effective_appearance = card_appearance_changed,
		.window_did_become_key = card_became_key, .window_did_resign_key = card_resigned_key
	};
	SDL_zero(state_history);
	state_history.label = create_text(review, state_history.text, 14, current->info_color);
	View *outer = add_box(review, (SDL_FRect){0, 0, 200, 300}, 14, COLOR_WINDOW_BACKGROUND);
	View *card = &review->boxes[review->box_count++];
	view_init(card);
	set_size(card, 130, 130);
	card->corner_radius = (CornerRadii){16, 16, 16, 16};
	card->alignment_x = card->alignment_y = 0.5f;
	card->background = background_color((SDL_Color){142, 142, 147, 255});
	card->view_class = &card_class;
	view_add_subview(card, &create_text(review, "卡片", 18, (SDL_Color){255, 255, 255, 255})->base);
	view_add_subview(outer, card);
	place(review, &review->stage, &state_history.label->base, 222, 4);
	add_control(review, "移除卡片", toggle_card);
	add_control(review, "隐藏外层", toggle_outer);
	add_control(review, "外层的外观", toggle_outer_appearance);
}

// MARK: ---悬停提示---
static int tip_count;

static const char *SDLCALL describe_location(View *view, SDL_FPoint location) {
	static char text[64];
	SDL_snprintf(text, sizeof text, "第 %d 次显示，指针在 (%.0f, %.0f)", ++tip_count, (double)(location.x - view->x), (double)(location.y - view->y));
	return text;
}

static View *add_tip_card(ReviewDemo *review, SDL_FRect frame, char *title, const char *tip, SDL_Color color) {
	View *card = add_box(review, frame, 12, color);
	card->tool_tip = tip;
	view_add_subview(card, &create_text(review, title, 14, (SDL_Color){255, 255, 255, 255})->base);
	return card;
}

static void create_tool_tips(ReviewDemo *review) {
	static const ViewResponder responder = {.string_for_tool_tip = describe_location};
	static char *const names[] = {"剪切", "拷贝", "粘贴", "删除"};
	static const char *const tips[] = {"剪切选中的内容", "拷贝选中的内容", "粘贴到光标的位置", "删除选中的内容"};
	tip_count = 0;
	add_tip_card(review, (SDL_FRect){0, 0, 210, 80}, "一行", "保存文稿", drag_colors[0]);
	add_tip_card(review, (SDL_FRect){230, 0, 210, 80}, "很长的文字",
		"把选中的内容拷贝到剪贴板，之后可以粘贴到其他应用中使用，不会改变原来的内容。再次拷贝时，会代替剪贴板中已有的内容。", drag_colors[0]);
	View *outer = add_tip_card(review, (SDL_FRect){0, 96, 210, 120}, "外层", "外层的提示", drag_colors[1]);
	View *inner = &review->boxes[review->box_count++];
	view_init(inner);
	set_size(inner, 110, 50);
	inner->corner_radius = (CornerRadii){10, 10, 10, 10};
	inner->alignment_x = inner->alignment_y = 0.5f;
	inner->background = background_color((SDL_Color){20, 120, 60, 255});
	inner->tool_tip = "里面的提示";
	view_add_subview(inner, &create_text(review, "里面", 14, (SDL_Color){255, 255, 255, 255})->base);
	outer->spacing = 8;
	view_add_subview(outer, inner);
	add_tip_card(review, (SDL_FRect){230, 96, 210, 120}, "内容会变化", NULL, drag_colors[1])->responder = &responder;
	for (int i = 0; i < 4; i++) add_tip_card(review, (SDL_FRect){(float)i * 112, 232, 104, 60}, names[i], tips[i], drag_colors[2]);
	add_tip_card(review, (SDL_FRect){300, 356, 140, 64}, "靠近边缘", "指针停在这张卡片的下半部分时，\n下面放不下三行文字，\n提示显示在指针的上面。", drag_colors[0]);
}

// MARK: ---自己的指针---
// boxes 依次为画布和画上的点，用完后重复使用最早的。
enum { DOT_COUNT = 60, BRUSH_IMAGE_SCALE = 2 };
static struct { SDL_SystemCursor cursors[2]; int size, next; SDL_FPoint last; } brush;
static const float brush_sizes[2] = {14, 32};

// 黑白两圈，在任何颜色上都看得清。尖端在正中。
static SDL_SystemCursor create_brush_cursor(float size) {
	int width = (int)(size + 4) * BRUSH_IMAGE_SCALE;
	SDL_Surface *image = SDL_CreateSurface(width, width, SDL_PIXELFORMAT_RGBA32);
	for (int y = 0; image && y < width; y++) {
		for (int x = 0; x < width; x++) {
			float dx = ((float)x + 0.5f - (float)width / 2) / BRUSH_IMAGE_SCALE, dy = ((float)y + 0.5f - (float)width / 2) / BRUSH_IMAGE_SCALE;
			float distance = SDL_sqrtf(dx * dx + dy * dy) - size / 2, alpha = SDL_clamp((1.5f - SDL_fabsf(distance)) * 2, 0, 1);
			Uint8 shade = distance > 0 ? 255 : 0;
			SDL_WriteSurfacePixel(image, x, y, shade, shade, shade, (Uint8)(alpha * 255));
		}
	}
	SDL_SystemCursor cursor = cursor_create(image, BRUSH_IMAGE_SCALE, (SDL_FPoint){size / 2 + 2, size / 2 + 2});
	SDL_DestroySurface(image);
	return cursor;
}

static void add_dot(View *board, SDL_FPoint point) {
	float size = brush_sizes[brush.size];
	View *dot = &current->boxes[1 + brush.next++ % DOT_COUNT];
	dot->hidden = false;
	dot->width = dot->height = size;
	dot->corner_radius = (CornerRadii){size / 2, size / 2, size / 2, size / 2};
	*find_position(current, dot) = (SDL_FPoint){point.x - board->x - size / 2, point.y - board->y - size / 2};
	brush.last = point;
	request_layout(current);
}

static void SDLCALL paint_dots(GestureRecognizer *pan) {
	float dx = pan->location.x - brush.last.x, dy = pan->location.y - brush.last.y;
	if (pan->state == GESTURE_BEGAN || SDL_sqrtf(dx * dx + dy * dy) > brush_sizes[brush.size] / 3) add_dot(pan->view, pan->location);
}

static void SDLCALL switch_brush(Button *button, void *context) {
	(void)context;
	brush.size = !brush.size;
	current->boxes[0].cursor = brush.cursors[brush.size];
	button_set_title(button, brush.size ? "画笔：大" : "画笔：小");
	request_layout(current);
}

static void destroy_brush(void) {
	for (int i = 0; i < 2; i++) cursor_destroy(brush.cursors[i]);
	SDL_zero(brush);
}

static void create_brush(ReviewDemo *review) {
	for (int i = 0; i < 2; i++) brush.cursors[i] = create_brush_cursor(brush_sizes[i]);
	View *board = add_box(review, (SDL_FRect){0, 0, STAGE_WIDTH, 260}, 14, (SDL_Color){255, 255, 255, 255});
	board->view_class = &placed_class;
	board->clip_to_bounds = true;
	board->cursor = brush.cursors[0];
	view_add_pan_gesture(board, paint_dots);
	for (int i = 0; i < DOT_COUNT; i++) {
		View *dot = &review->boxes[review->box_count++];
		view_init(dot);
		set_size(dot, 10, 10);
		dot->hidden = true;
		dot->user_interaction_enabled = false;
		dot->background = background_color(drag_colors[i / 20]);
		place(review, board, dot, 0, 0);
	}
	add_caption(review, "指针停在输入框上打字，再移动鼠标：", 0, 278);
	add_field(review, 0, 0, 302, "");
	add_control(review, "画笔：小", switch_brush);
}

// MARK: ---事件拦截---
// boxes 只有面板。
static struct { EventMonitor *clicks, *keys; bool blocks; int outside, inside; } watching;

static void show_watching(const char *text) {
	SDL_snprintf(current->info_text, sizeof current->info_text, "%s。外面的按钮 %d 次，里面的 %d 次", text, watching.outside, watching.inside);
	update_info(current);
}

static void set_panel_shown(bool shown) {
	current->boxes[0].hidden = !shown;
	view_set_needs_layout(&current->boxes[0]);
	request_layout(current);
}

// 点在面板外面时关闭它，拦截时外面的按钮不会响应。
static bool SDLCALL close_outside(const MonitoredEvent *event, void *userdata) {
	View *panel = userdata, *hit = view_hit_test(event->root, event->location);
	while (hit && hit != panel) hit = hit->parent;
	if (hit || panel->hidden) return true;
	set_panel_shown(false);
	show_watching("在外面点击，面板关闭");
	return !watching.blocks;
}

static bool SDLCALL block_digits(const MonitoredEvent *event, void *userdata) {
	(void)userdata;
	bool digit = event->press->key >= SDLK_0 && event->press->key <= SDLK_9 && !(event->modifiers & (SDL_KMOD_SHIFT | SDL_KMOD_GUI | SDL_KMOD_CTRL));
	if (digit) show_watching("拦住了一个数字");
	return !digit;
}

static void SDLCALL open_panel(Button *button, void *context) {
	(void)button;
	(void)context;
	set_panel_shown(true);
}

static void SDLCALL count_outside(Button *button, void *context) {
	(void)button;
	(void)context;
	watching.outside++;
	show_watching("点了外面的按钮");
}

static void SDLCALL count_inside(Button *button, void *context) {
	(void)button;
	(void)context;
	watching.inside++;
	show_watching("点了里面的按钮");
}

static void SDLCALL toggle_blocking(Button *button, void *context) {
	(void)context;
	watching.blocks = !watching.blocks;
	button_set_title(button, watching.blocks ? "拦住外面的点击：开" : "拦住外面的点击：关");
	request_layout(current);
}

static void stop_watching(void) {
	event_remove_monitor(watching.clicks);
	event_remove_monitor(watching.keys);
	SDL_zero(watching);
}

static void create_monitors(ReviewDemo *review) {
	static char *const titles[] = {"打开面板", "外面的按钮", "里面的按钮"};
	static void (SDLCALL *const actions[])(Button *, void *) = {open_panel, count_outside, count_inside};
	for (int i = 0; i < 3; i++) {
		Button *button = &review->buttons[review->button_count++];
		button_init(button, titles[i]);
		button_set_action(button, actions[i], NULL, NULL);
		if (i < 2) place(review, &review->stage, &button->base, (float)i * 110, 0);
	}
	add_caption(review, "这个输入框不能输入数字：", 0, 256);
	add_field(review, 0, 0, 280, "");
	View *panel = add_box(review, (SDL_FRect){0, 44, 260, 150}, 14, COLOR_WINDOW_BACKGROUND);
	panel->shadow = (Shadow){.color = {0, 0, 0, 255}, .radius = 16, .offset_y = 6, .opacity = 0.25f};
	panel->spacing = 14;
	view_add_subview(panel, &create_text(review, "点外面会关闭", 15, COLOR_LABEL)->base);
	view_add_subview(panel, &review->buttons[2].base);
	watching.clicks = event_add_local_monitor(EVENT_MASK_MOUSE_DOWN, close_outside, panel, NULL);
	watching.keys = event_add_local_monitor(EVENT_MASK_KEY_DOWN, block_digits, NULL, NULL);
	add_control(review, "拦住外面的点击：关", toggle_blocking);
	add_info(review, 0, 392);
	show_watching("面板已经打开");
}

// MARK: ---用键盘打开右键菜单---
static void SDLCALL report_menu_item(MenuItem *item) {
	int row = current->table.clicked_row;
	if (item->menu->view == &current->table.base && row >= 0) SDL_snprintf(current->info_text, sizeof current->info_text, "%s：%s", menu_item_get_title(item), current->rows[row]);
	else SDL_snprintf(current->info_text, sizeof current->info_text, "%s", menu_item_get_title(item));
	update_info(current);
}

static int SDLCALL count_menu_rows(TableView *table) {
	(void)table;
	return 8;
}

static View *SDLCALL create_menu_row(TableView *table, int row) {
	(void)table;
	Label *label = label_create(current->rows[row]);
	View *cell = view_create();
	label_set_font(label, 14, FONT_WEIGHT_REGULAR);
	label->text_color = COLOR_LABEL;
	cell->padding.left = 12;
	cell->alignment_y = 0.5f;
	view_add_subview(cell, &label->base);
	view_release(&label->base);
	return cell;
}

static void create_menu_keys(ReviewDemo *review) {
	static char *const names[] = {"苹果", "香蕉", "橙子", "葡萄", "西瓜", "草莓", "桃子", "梨"};
	for (int i = 0; i < 8; i++) review->rows[i] = names[i];
	Menu *row_menu = review->menus[review->menu_count++] = menu_create(), *button_menu = review->menus[review->menu_count++] = menu_create();
	menu_add_item(row_menu, "打开这一行", report_menu_item, 0);
	menu_add_item(row_menu, "删除这一行", report_menu_item, 0);
	menu_add_item(button_menu, "按钮自己的菜单", report_menu_item, 0);
	TableView *table = &review->table;
	table_view_init(table);
	table->row_count = count_menu_rows;
	table->cell_for_row = create_menu_row;
	table->row_height = 30;
	table->base.menu = row_menu;
	table->base.background = background_color((SDL_Color){255, 255, 255, 255});
	table->base.corner_radius = (CornerRadii){12, 12, 12, 12};
	set_size(&table->base, STAGE_WIDTH, 210);
	place(review, &review->stage, &table->base, 0, 0);
	add_field(review, 0, 0, 230, "选中几个字再按");
	Button *button = &review->buttons[review->button_count++];
	button_init(button, "有菜单的按钮");
	button->base.focus_rule = FOCUS_ALWAYS;
	button->base.menu = button_menu;
	place(review, &review->stage, &button->base, 225, 230);
	add_caption(review, "按 Tab 在三个控件之间切换", 0, 272);
	SDL_strlcpy(review->info_text, "还没有选择", sizeof review->info_text);
	add_info(review, 0, 392);
	table_view_select(table, 1);
	view_become_first_responder(&table->base);
}

// MARK: ---触屏---
// 没有触屏时用鼠标当手指，与 iOS 模拟器相同：按住 Option 为两指，以 center 为中心对称，再按住 Shift 时一起平移。
// boxes 的前两个为手指的位置，之后是地图。
enum { TOUCH_ROW_COUNT = 12 };
static struct { EventMonitor *monitor; bool enabled; int count; SDL_FPoint center, last; } touching;

static void push_finger(View *root, Uint32 type, int index, SDL_FPoint location) {
	SDL_Window *window = view_get_window(root);
	SDL_Event event = {.tfinger = {
		.type = type, .touchID = 1, .fingerID = (SDL_FingerID)(index + 1), .x = location.x / root->width, .y = location.y / root->height,
		.windowID = window ? SDL_GetWindowID(window) : 0, .pressure = 1
	}};
	SDL_PushEvent(&event);
}

// 显示 count 根手指，第一根在 location 处。
static void show_fingers(SDL_FPoint location, int count, bool pressed) {
	for (int i = 0; i < 2; i++) {
		View *dot = &current->boxes[i];
		SDL_FPoint point = i ? (SDL_FPoint){touching.center.x * 2 - location.x, touching.center.y * 2 - location.y} : location;
		dot->hidden = i >= count;
		dot->opacity = pressed ? 1 : 0.5f;
		*find_position(current, dot) = (SDL_FPoint){point.x - current->stage.x - dot->width / 2, point.y - current->stage.y - dot->height / 2};
	}
	request_layout(current);
}

static void push_fingers(Uint32 type, SDL_FPoint location) {
	touching.last = location;
	push_finger(current->root, type, 0, location);
	if (touching.count == 2) push_finger(current->root, type, 1, (SDL_FPoint){touching.center.x * 2 - location.x, touching.center.y * 2 - location.y});
	if (type == SDL_EVENT_FINGER_UP) touching.count = 0;
	show_fingers(location, touching.count, true);
}

// 按下时改为手指。没有按下时显示手指将在哪里。
static bool SDLCALL press_finger(const MonitoredEvent *event, void *userdata) {
	(void)userdata;
	const View *stage = &current->stage, *map = &current->scroll.base;
	SDL_FPoint point = event->location;
	if (event->touch_type == TOUCH_DIRECT) return true;
	if (touching.count) push_fingers(SDL_EVENT_FINGER_UP, touching.last); // 松开被菜单取走了
	bool inside = point.x >= stage->x && point.y >= stage->y && point.x < stage->x + stage->width && point.y < stage->y + stage->height;
	bool pair = event->modifiers & SDL_KMOD_ALT, active = touching.enabled && inside;
	touching.center = (SDL_FPoint){map->x + map->width / 2, map->y + map->height / 2};
	if (active && event->type == EVENT_MASK_LEFT_MOUSE_DOWN) {
		touching.count = pair ? 2 : 1;
		push_fingers(SDL_EVENT_FINGER_DOWN, point);
		return false;
	}
	if ((active && pair) || !current->boxes[0].hidden) show_fingers(point, active && pair ? 2 : 0, false);
	return true;
}

// 手指按着时，视图不响应鼠标，也不影响拖放，在这里转换。
static void replace_mouse(const SDL_Event *event) {
	bool lifts = event->type == SDL_EVENT_MOUSE_BUTTON_UP && event->button.button == SDL_BUTTON_LEFT;
	int width, height;
	if (!touching.count || (!lifts && event->type != SDL_EVENT_MOUSE_MOTION) || !SDL_GetWindowSize(SDL_GetWindowFromEvent(event), &width, &height)) return;
	float x = lifts ? event->button.x : event->motion.x, y = lifts ? event->button.y : event->motion.y;
	SDL_FPoint point = {x / (float)width * current->root->width, y / (float)height * current->root->height};
	if (SDL_GetModState() & SDL_KMOD_SHIFT) { // 两指一起平移
		touching.center.x += point.x - touching.last.x;
		touching.center.y += point.y - touching.last.y;
	}
	push_fingers(lifts ? SDL_EVENT_FINGER_UP : SDL_EVENT_FINGER_MOTION, point);
}

static void SDLCALL toggle_replacing(Button *button, void *context) {
	(void)context;
	touching.enabled = !touching.enabled;
	button_set_title(button, touching.enabled ? "用鼠标当手指：开" : "用鼠标当手指：关");
	request_layout(current);
}

static void stop_touching(void) {
	event_remove_monitor(touching.monitor);
	SDL_zero(touching);
}

static int SDLCALL count_touch_rows(TableView *table) {
	(void)table;
	return TOUCH_ROW_COUNT;
}

static void SDLCALL move_touch_row(TableView *table, int from, int to) {
	(void)table;
	char *row = current->rows[from];
	SDL_memmove(current->rows + from, current->rows + from + 1, (size_t)(TOUCH_ROW_COUNT - from - 1) * sizeof row);
	SDL_memmove(current->rows + to + 1, current->rows + to, (size_t)(TOUCH_ROW_COUNT - to - 1) * sizeof row);
	current->rows[to] = row;
	SDL_snprintf(current->info_text, sizeof current->info_text, "%s 移到了第 %d 行", row, to + 1);
	update_info(current);
}

static void SDLCALL report_touch_row(TableView *table, int row) {
	(void)table;
	SDL_snprintf(current->info_text, sizeof current->info_text, "选中了 %s", current->rows[row]);
	update_info(current);
}

static void SDLCALL report_touch_zoom(ScrollView *scroll) {
	SDL_snprintf(current->info_text, sizeof current->info_text, "放大到 %.2f 倍", (double)scroll_view_get_magnification(scroll));
	update_info(current);
}

static void SDLCALL report_touch_button(Button *button, void *context) {
	(void)button;
	(void)context;
	SDL_snprintf(current->info_text, sizeof current->info_text, "点了按钮 %d 次", ++current->clicks);
	update_info(current);
}

static void create_touch_screen(ReviewDemo *review) {
	static char *const names[TOUCH_ROW_COUNT] = {"苹果", "香蕉", "橙子", "葡萄", "西瓜", "草莓", "桃子", "梨", "樱桃", "芒果", "荔枝", "石榴"};
	static const TableDragging dragging = {.move_row = move_touch_row};
	static const Gradient ground = {.end = {1, 1}, .stop_count = 2, .stops = {{.color = {204, 229, 214, 255}}, {.color = {190, 205, 245, 255}}}};
	SDL_memcpy(review->rows, names, sizeof names);
	for (int i = 0; i < 2; i++) {
		View *dot = &review->boxes[review->box_count++];
		view_init(dot);
		set_size(dot, 40, 40);
		dot->corner_radius = (CornerRadii){20, 20, 20, 20};
		dot->background = background_color((SDL_Color){90, 90, 100, 90});
		dot->border = (Border){.width = 1, .color = {255, 255, 255, 180}};
		dot->hidden = true;
		dot->user_interaction_enabled = false;
	}
	Menu *menu = review->menus[review->menu_count++] = menu_create();
	menu_add_item(menu, "打开这一行", report_menu_item, 0);
	menu_add_item(menu, "删除这一行", report_menu_item, 0);
	TableView *table = &review->table;
	table_view_init(table);
	table->row_count = count_touch_rows;
	table->cell_for_row = create_menu_row;
	table->row_height = 40;
	table->on_select = report_touch_row;
	table->dragging = &dragging;
	table->base.menu = menu;
	table->base.background = background_color((SDL_Color){255, 255, 255, 255});
	table->base.corner_radius = (CornerRadii){12, 12, 12, 12};
	set_size(&table->base, 180, 300);
	place(review, &review->stage, &table->base, 0, 0);

	View *map = &review->boxes[review->box_count++];
	view_init(map);
	set_size(map, 480, 600);
	map->background = background_gradient(&ground);
	map->view_class = &placed_class;
	for (int i = 0; i < 20; i++) {
		View *tile = &review->boxes[review->box_count++];
		view_init(tile);
		set_size(tile, 96, 96);
		tile->corner_radius = (CornerRadii){14, 14, 14, 14};
		tile->background = background_color(drag_colors[(i + i / 4) % DRAG_CARD_COUNT]);
		place(review, map, tile, 18 + (float)(i % 4) * 116, 18 + (float)(i / 4) * 116);
	}
	ScrollView *scroll = &review->scroll;
	scroll_view_init(scroll);
	scroll->horizontal = scroll->allows_magnification = true;
	scroll->magnification_changed = report_touch_zoom;
	scroll->base.corner_radius = (CornerRadii){12, 12, 12, 12};
	set_size(&scroll->base, 244, 300);
	view_add_subview(&scroll->base, map);
	place(review, &review->stage, &scroll->base, 196, 0);

	Button *button = &review->buttons[review->button_count++];
	button_init(button, "按钮");
	button_set_action(button, report_touch_button, NULL, NULL);
	place(review, &review->stage, &button->base, 0, 322);
	add_field(review, 0, 90, 316, "轻点、双击或横着拖选文字");
	SDL_strlcpy(review->info_text, "还没有操作", sizeof review->info_text);
	add_info(review, 0, 392);
	for (int i = 0; i < 2; i++) place(review, &review->stage, &review->boxes[i], 0, 0); // 在最上面
	touching.enabled = true;
	touching.monitor = event_add_local_monitor(EVENT_MASK_LEFT_MOUSE_DOWN | EVENT_MASK_MOUSE_MOVED, press_finger, NULL, NULL);
	add_control(review, "用鼠标当手指：开", toggle_replacing);
}

// MARK: ---多窗口---
static void SDLCALL show_windows(void) {
	int count = 0;
	for (Window *window = window_get_first(); window; window = window_get_next(window)) count += !window->closing;
	SDL_snprintf(current->info_text, sizeof current->info_text, "打开了 %d 个窗口，全部窗口一共点了 %d 次", count, window_demo_get_clicks());
	update_info(current);
}

static void SDLCALL open_window(Button *button, void *context) {
	(void)button;
	(void)context;
	window_demo_open();
	show_windows();
}

static void SDLCALL toggle_asking(Button *button, void *context) {
	ReviewDemo *review = context;
	review->changed = !review->changed;
	window_demo_set_asks(review->changed);
	button_set_title(button, review->changed ? "关闭之前先询问：开" : "关闭之前先询问：关");
	request_layout(review);
}

static void SDLCALL toggle_ending(Button *button, void *context) {
	ReviewDemo *review = context;
	review->translucent = !review->translucent;
	window_demo_set_ends_editing(review->translucent);
	button_set_title(button, review->translucent ? "点空白处取消输入：开" : "点空白处取消输入：关");
	request_layout(review);
}

static void SDLCALL close_windows(Button *button, void *context) {
	(void)button;
	(void)context;
	for (Window *window = window_get_first(); window; window = window_get_next(window)) window_close(window);
	show_windows();
}

static void create_windows(ReviewDemo *review) {
	window_demo_reset(show_windows);
	add_caption(review, "方块可以拖到任何一个窗口的框里：", 0, 0);
	View *box = window_demo_create_box();
	for (int i = 0; i < 4; i++) {
		View *chip = window_demo_create_chip();
		view_add_subview(box, chip);
		view_release(chip);
	}
	set_size(box, STAGE_WIDTH, 60);
	place(review, &review->stage, box, 0, 28);
	view_release(box);
	static char *const titles[] = {"新建窗口", "全部关闭"};
	static void (SDLCALL *const actions[])(Button *, void *) = {open_window, close_windows};
	for (int i = 0; i < 2; i++) {
		Button *button = &review->buttons[review->button_count++];
		button_init(button, titles[i]);
		button_set_action(button, actions[i], NULL, NULL);
		place(review, &review->stage, &button->base, (float)i * 100, 112);
	}
	add_control(review, "关闭之前先询问：关", toggle_asking);
	add_control(review, "点空白处取消输入：关", toggle_ending);
	add_info(review, 0, 392);
	show_windows();
}

// MARK: ---换页---
static const ReviewPage pages[] = {
	{"press", "按钮按压", "操作：按住每个按钮不放，再松开。看不清时打开“慢放”。",
		"应看到：按下时略微放大并变暗，松开时缩回，稍微弹一下。文字一起放大。", create_press},
	{"merge", "玻璃融合", "操作：拖动一块靠近另一块，或者连续点“靠近”。可以慢放。",
		"应看到：先互相凸起，再连上细颈，最后合成一整块，途中不会比原来更高。拉远后断开。", create_merge},
	{"lens", "边缘折射", "操作：拖动两块玻璃，在格子上移动。",
		"应看到：Clear 中间的格子不变形，边缘的格子弯曲。Regular 像磨砂，细线化开，只透出颜色。", create_lens},
	{"color", "染色和文字颜色", "操作：切换外观和染色的不透明度。",
		"应看到：染成黄、白和浅色时用黑字，其他用白字。没有染色时，浅色用黑字，深色用白字。", create_color},
	{"tint", "跟随系统的色调", "操作：打开“系统设置 → 外观”，拖动液态玻璃的滑块。",
		"应看到：最上面一块立即跟着变，数字也改变。下面五块是固定的数值，不变。", create_tint},
	{"material", "毛玻璃材质", "操作：只需要看，左边为浅色，右边为深色。",
		"应看到：后面的颜色透过来，文字和边界看不清。七种材质的深浅不同。", create_material},
	{"inner", "内阴影", "操作：点“反转偏移的方向”。",
		"应看到：像凹下去一样，阴影只在里面。向下偏移时上边更深，反转后下边更深，有过渡。", create_inner_shadow},
	{"blend", "混合模式", "操作：只需要看。每格后面是彩虹，前面从左到右为黑、红、灰、白。",
		"应看到：正片叠底时白色消失，滤色时黑色消失，差值时白色处反色。", create_blend},
	{"image", "图片的九宫格和平铺", "操作：依次点下面三个按钮。",
		"应看到：九宫格的红点始终是圆的，气泡随文字变大、圆角不变，图案重复时没有接缝。", create_image},
	{"dark", "深色模式", "操作：点“外观”，或者在“系统设置 → 外观”中切换浅色和深色。",
		"应看到：跟随系统时立即跟着变。文字、控件、分隔线和玻璃一起变化，都看得清。", create_dark},
	{"menu", "右键菜单", "操作：在各处点右键（或者两指点按、按住 Control 点击），用鼠标或方向键选择。",
		"应看到：弹出系统的菜单，可以超出窗口，针对点击的那一行。很长的菜单可以滚动。Linux 上为自己画的菜单。", create_menus},
	{"pointer", "点击和悬停", "操作：指针移到卡片上，点卡片和里面的圆点，双击，再滚动下面的列表。",
		"应看到：卡片放大，第二张上是手形。点圆点时卡片不响应。滚动时指针下面的行始终变色。", create_pointer},
	{"grid", "网格", "操作：上下滚动，横向滑动卡片，点击或用方向键选择，再点下面的按钮。",
		"应看到：卡片每次滑动一张并居中，标签自动换行。切换布局和增删时，每一格平滑移动。", create_grid},
	{"mask", "渐变遮罩", "操作：点“遮罩”看变化，再上下滚动列表，左右滑动彩色的卡片。",
		"应看到：图形慢慢变透明，露出后面的底色。列表边缘淡出，滚到头时恢复，标题和滚动条始终清楚。", create_mask},
	{"filter", "滤镜", "操作：点“大卡片”依次切换，再点卡片里的按钮。",
		"应看到：卡片连同文字、按钮和阴影一起平滑地变化。下面八个分别只用一种滤镜。", create_filter},
	{"transform", "三维变换", "操作：点左边的卡片，在右边的卡片上移动指针，再点下面的按钮。",
		"应看到：翻面时近的一边更大，正反两面不会同时出现。小方块绕各自的位置旋转，灰色是原来的位置。", create_transform},
	{"corner", "连续圆角", "操作：点“半径”放大到圆弧和直边相接的地方，再点“曲线”单独看一种。",
		"应看到：灰色的边缘（我们的）离红线（系统）很近，蓝线（普通圆弧）偏得更远。下面三个为实际大小，很难分辨。", create_corner},
	{"wide", "广色域和 HDR", "操作：把窗口放在支持 P3 的屏幕上看（MacBook 自带的都支持），再点“底色”。",
		"应看到：每块颜色里有一个颜色稍淡的字，底色换成 sRGB 后消失。图片右边比窗口里的白色更亮。", create_wide},
	{"snapshot", "存成图片", "操作：点“移动小球”，趁小球还在动时点“拍照”，可以连着点。",
		"应看到：右边立即出现小球当时的样子，左边的动画不停顿。圆角外面能看到格子。8 倍的文字边缘清晰。", create_snapshot},
	{"desktop", "透出桌面的毛玻璃", "操作：把窗口拖到不同的壁纸和其他窗口上面，再点下面的按钮。点一下别的应用，看窗口没有激活时的样子。",
		"应看到：面板里是窗口后面的内容，已经模糊。移动时边缘不露出缝隙。没有激活时变成不透明的颜色。", create_desktop},
	{"drag", "拖放", "操作：把方块拖到下面的框、右边的列表、别的应用，再从访达拖文件进来。途中可以按 Option 或 Esc。",
		"应看到：接受的框变大并高亮，指针带加号表示复制。放开后显示内容，取消时滑回原位。", create_dragging},
	{"reorder", "拖动排序", "操作：拖动行和方块，也可以移到另一组。按住 Command 选几个一起拖，停在边缘会滚动，Esc 取消。",
		"应看到：其他的平滑地让开，放开后滑到空位里。行可以拖到别的应用，如备忘录。", create_reorder},
	{"gesture", "长按和双指", "操作：指针放在卡片上，用触控板双指缩放、旋转，也可以一起做。再按住下面的方块不放。",
		"应看到：卡片以指针的位置为中心变化，快转正时松开会自动转正。方块按住一会儿才变大，松开恢复。", create_gestures},
	{"zoom", "双指放大内容", "操作：指针放在方块上，触控板双指放大和缩小，再两指轻点两下。放大后滚动，点方块。",
		"应看到：指针下面的内容不动，松手后文字变清晰。经过 1 倍时稍微停一下，超过最大或最小时变慢，松手弹回。", create_zoom},
	{"shortcut", "菜单快捷键", "操作：不打开菜单，直接按下面的快捷键。再点输入框打字，途中按 ⌘N 和退格。最后关闭“新建”再按 ⌘N。",
		"应看到：打字时 ⌘N 仍然有效，退格只删除文字，不删除方块。关闭后 ⌘N 没有反应。", create_shortcuts},
	{"menubar", "菜单栏", "操作：看菜单栏，macOS 在屏幕顶部，Windows 在窗口顶部。打开并选择几项，再直接按 ⌘B 和 ⌘2。",
		"应看到：macOS 上第一个是应用的名称，后面是示例、窗口、帮助。菜单打开时方块继续转，按快捷键时标题闪一下。", create_menu_bar},
	{"command", "通用命令", "操作：选中表格的几行（按住 Command），用按钮、“编辑”菜单或 ⌘C 拷贝，再到输入框粘贴。打字后撤销。",
		"应看到：命令发给正在使用的控件。没有选中时，菜单里的拷贝和删除变灰。“加星标”⌘D 只在表格中可用。", create_commands},
	{"keyup", "松开按键和修饰键", "操作：按住方向键，再松开。按住 Shift 会更快。途中点输入框，或者切换到别的应用。再单独按 Shift、Option 等键。",
		"应看到：按住时小球才移动，松开就停，中途离开也会停。键帽在按下时变蓝，松开时恢复，左右分开。", create_key_release},
	{"mouse", "鼠标的其他键", "操作：用中键或右键拖动画布，按侧键，再用右键点写着“右键”的方块。把指针停在列表上滚动。再切换到别的应用，直接点两张卡片。",
		"应看到：画布跟着移动，侧键换底色，方块弹出自己的菜单。滚动时指针形状跟着变。macOS 上左边的卡片第一次点击只激活窗口，右边的立即计数。", create_mouse},
	{"fling", "甩动和双击", "操作：拖动小球，移动中松开；再停住不动，然后松开。单击、双击下面的卡片，切换按钮后再试。",
		"应看到：移动中松开时小球按当时的速度滑出，停住再松开就不动。等待打开时，单击稍慢，双击只改变大小；关闭后双击还会先改变颜色。", create_fling},
	{"state", "视图的状态", "操作：依次点下面三个按钮，再切换到别的应用，然后回来。隐藏外层时，移除并放回卡片。",
		"应看到：右边按顺序记录卡片收到的通知，隐藏外层时卡片也收到。窗口激活时卡片为蓝色，否则为灰色。", create_states},
	{"tooltip", "悬停提示", "操作：指针停在卡片上不动，约一秒半。移到旁边的卡片，再移到空白处。显示时点一下，或者按一个键。",
		"应看到：提示在指针下面，很长时自动换行。移到旁边的卡片时很快换成新的，离开后淡出，点击和按键后立即消失。右下角的显示在指针上面。", create_tool_tips},
	{"cursor", "自己的指针", "操作：在白色的画布上拖动，点“画笔”换大小。再点输入框打字，然后移动鼠标。",
		"应看到：画布上的指针是一个圆圈，和画出的点一样大。打字时指针消失，一移动鼠标就回来。", create_brush},
	{"monitor", "事件拦截", "操作：点面板里外的按钮，关闭后再打开。打开“拦住外面的点击”再试。最后在输入框里输入字母和数字。",
		"应看到：点外面时面板关闭。拦截关闭时外面的按钮也响应，打开时只关闭面板。数字输入不进去。", create_monitors},
	{"menukey", "用键盘打开右键菜单", "操作：选中一行，按 Control-Return（Windows 和 Linux 为菜单键或 Shift+F10）。再对输入框和按钮试一次。",
		"应看到：菜单出现在选中的那一行、文字或按钮旁边，选择后下面显示对应的一行。需要 macOS 15 或更新。", create_menu_keys},
	{"touch", "触屏", "操作：下面用鼠标当手指，按住 Option 为两指，再按 Shift 一起平移。左边甩动、轻点、按住片刻再拖、按住不放，右边两指缩放。",
		"应看到：内容跟着手指，甩出后继续滑，到头弹回，滚动时不选中。按住片刻再拖是排序，不放则弹出菜单。", create_touch_screen},
	{"window", "多窗口", "操作：新建几个窗口，在其中点按钮、打字、拖动边缘改变大小。把方块拖到另一个窗口，再打开询问后关闭。",
		"应看到：新窗口依次错开。在一个窗口点按钮，所有窗口的次数一起变。拖动边缘时内容跟着排列，不会变形。", create_windows}
};

static void destroy_paths(ReviewDemo *review) {
	for (int i = 0; i < MAX_SHAPES; i++) {
		path_destroy(review->paths[i]);
		review->paths[i] = NULL;
	}
}

static void show_page(ReviewDemo *review, int page) {
	int count = (int)SDL_arraysize(pages);
	while (review->stage.first_child) view_destroy(review->stage.first_child);
	view_destroy(review->detached);
	review->detached = NULL;
	stop_watching();
	stop_touching();
	if (review->page < (int)SDL_arraysize(pages) && pages[review->page].create == create_windows) window_demo_reset(NULL);
	destroy_brush();
	review->image_count = review->box_count = review->label_count = review->button_count = review->glass_count = review->control_count = review->placed_count = 0;
	review->container = (GlassEffectContainerView){0};
	while (review->menu_count) menu_destroy(review->menus[--review->menu_count]);
	destroy_paths(review);
	review->root->appearance = APPEARANCE_LIGHT; // 其他页的颜色是按浅色准备的
	review->info = NULL;
	review->dark = review->changed = review->translucent = review->slow = false;
	review->clicks = review->step = 0;
	for (int i = 0; i < MAX_CONTROLS; i++) view_set_hidden(button_as_view(&review->controls[i]), true);
	review->page = (page + count) % count;
	const ReviewPage *shown = &pages[review->page];
	SDL_snprintf(review->title_text, sizeof review->title_text, "%d/%d  %s", review->page + 1, count, shown->title);
	label_set_text(&review->title, review->title_text);
	label_set_text(&review->action, shown->action);
	label_set_text(&review->expected, shown->expected);
	shown->create(review);
	view_set_needs_layout(&review->column);
	*review->layout_dirty = true;
}

static void SDLCALL show_previous(Button *button, void *context) {
	(void)button;
	ReviewDemo *review = context;
	show_page(review, review->page - 1);
}

static void SDLCALL show_next(Button *button, void *context) {
	(void)button;
	ReviewDemo *review = context;
	show_page(review, review->page + 1);
}

ReviewDemo *review_create(View *root, Renderer *renderer, const char *name, bool *layout_dirty) {
	ReviewDemo *review = SDL_calloc(1, sizeof *review);
	if (!review) return NULL;
	current = review;
	review->layout_dirty = layout_dirty;
	review->root = root;
	review->renderer = renderer;
	review->info_color = color_create_dynamic((SDL_Color){60, 66, 80, 255}, (SDL_Color){175, 182, 196, 255});
	root->background = background_color(color_create_dynamic((SDL_Color){217, 228, 244, 255}, COLOR_WINDOW_BACKGROUND));
	root->alignment_y = 0;
	root->padding = (EdgeInset){.top = 14, .bottom = 14, .left = 20, .right = 20};
	View *column = &review->column, *header = &review->header, *box = &review->title_box, *footer = &review->footer;
	view_init(column);
	column->spacing = 10;
	view_add_subview(root, column);
	view_init(header);
	header->axis = AXIS_HORIZONTAL;
	header->alignment_y = 0.5f;
	header->sizing_rule_horizontal = SIZING_RULE_FIXED;
	header->width = STAGE_WIDTH;
	view_add_subview(column, header);
	button_init(&review->previous, "‹ 上一项");
	button_init(&review->next, "下一项 ›");
	button_set_action(&review->previous, show_previous, review, NULL);
	review->previous.shortcut = SDLK_LEFT;
	button_set_action(&review->next, show_next, review, NULL);
	review->next.shortcut = SDLK_RIGHT;
	view_init(box);
	box->sizing_rule_horizontal = SIZING_RULE_GROW;
	box->alignment_x = 0.5f;
	label_init(&review->title, "");
	label_set_font(&review->title, 20, FONT_WEIGHT_BOLD);
	view_add_subview(box, &review->title.base);
	view_add_subview(header, &review->previous.base);
	view_add_subview(header, box);
	view_add_subview(header, &review->next.base);
	Label *texts[] = {&review->action, &review->expected};
	for (int i = 0; i < 2; i++) {
		label_init(texts[i], "");
		label_set_font(texts[i], 14, FONT_WEIGHT_REGULAR);
		texts[i]->text_color = i ? color_create_dynamic((SDL_Color){0, 110, 60, 255}, (SDL_Color){100, 215, 150, 255}) : COLOR_LABEL;
		set_size(&texts[i]->base, STAGE_WIDTH, 0);
		texts[i]->base.sizing_rule_vertical = SIZING_RULE_FIT;
		view_add_subview(column, &texts[i]->base);
	}
	view_init(&review->stage);
	set_size(&review->stage, STAGE_WIDTH, STAGE_HEIGHT);
	review->stage.view_class = &placed_class;
	view_add_subview(column, &review->stage);
	view_init(footer);
	footer->axis = AXIS_HORIZONTAL;
	footer->spacing = 10;
	view_add_subview(column, footer);
	for (int i = 0; i < MAX_CONTROLS; i++) {
		button_init(&review->controls[i], "");
		view_add_subview(footer, &review->controls[i].base);
	}
	int page = 0;
	for (int i = 0; name && i < (int)SDL_arraysize(pages); i++) {
		if (SDL_strcmp(name, pages[i].name) == 0) page = i;
	}
	show_page(review, page);
	return review;
}

void review_destroy(ReviewDemo *review) {
	if (!review) return;
	while (review->menu_count) menu_destroy(review->menus[--review->menu_count]);
	destroy_paths(review);
	view_destroy(review->detached);
	stop_watching();
	stop_touching();
	window_demo_reset(NULL);
	destroy_brush();
	if (current == review) current = NULL;
	SDL_free(review); // 其中的视图已经随 root 释放
}

void review_handle_event(ReviewDemo *review, const SDL_Event *event) {
	replace_mouse(event);
	bool moved = event->type == SDL_EVENT_WINDOW_HDR_STATE_CHANGED || event->type == SDL_EVENT_WINDOW_DISPLAY_CHANGED;
	if (moved && pages[review->page].create == create_wide) show_headroom(review);
	// 窗口显示之后，或者改变了“减少透明度”。
	if (pages[review->page].create == create_desktop && renderer_shows_desktop(review->renderer) != review->step) show_desktop_state(review);
	if (event->type != SDL_EVENT_SYSTEM_THEME_CHANGED) return;
	if (pages[review->page].create == create_tint) update_system_tint(review);
	if (pages[review->page].create == create_dark) update_theme(review);
}

Uint64 review_get_time(ReviewDemo *review, Uint64 now) {
	Uint64 passed = review->real_time && now > review->real_time ? now - review->real_time : 0;
	// 关闭慢放后直接回到现在的时间，正在播放的动画会立即结束。
	review->shown_time = review->slow ? review->shown_time + passed / SLOWDOWN : now;
	review->real_time = now;
	return review->shown_time;
}

Uint64 review_get_wake_time(const ReviewDemo *review, Uint64 next) {
	return next == VIEW_UPDATE_NEVER ? next : next + (review->real_time - review->shown_time);
}
