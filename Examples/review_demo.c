#include "review_demo.h"
#include "Platform/SystemGlass.h"

enum {
	STAGE_WIDTH = 440, STAGE_HEIGHT = 420, SLOWDOWN = 10,
	MAX_BOXES = 80, MAX_LABELS = 48, MAX_BUTTONS = 16, MAX_GLASSES = 8, MAX_CONTROLS = 3, MAX_IMAGES = 8, MAX_PLACED = 160
};

typedef struct ReviewPage {
	const char *name;
	char *title, *action, *expected;
	void (*create)(ReviewDemo *review);
} ReviewPage;

struct ReviewDemo {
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
	TextField fields[2];
	TableView table;
	Menu *menus[4];
	int menu_count;
	char *rows[12];
	int row_count;
	GlassEffectContainerView container;
	int image_count, box_count, label_count, button_count, glass_count, control_count, placed_count;
	struct { View *view; SDL_FPoint position; } placed[MAX_PLACED]; // 位置相对于父视图
	Label *info;
	char info_text[96], title_text[48];
	bool dark, changed, translucent;
	int clicks, spacing, step; // step 为融合进行到哪一步

	View *dragged;
	SDL_FPoint grabbed;
	bool slow;
	Uint64 real_time, shown_time;
};

static ReviewDemo *current; // 拖动和布局时使用
static void SDLCALL (*press_glass)(View *view, PointerEvent *event); // GlassEffectView 自己的处理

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
	box->background_color = color;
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
	press_glass = view->handle_pointer;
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
	view_set_needs_layout(&review->info->base);
	request_layout(review);
}

static void add_control(ReviewDemo *review, char *title, void SDLCALL (*on_click)(Button *button)) {
	SDL_assert(review->control_count < MAX_CONTROLS);
	Button *button = &review->controls[review->control_count++];
	button->label.text = title;
	button->on_click = on_click;
	button->base.hidden = false;
}

static void SDLCALL toggle_slow(Button *button) {
	ReviewDemo *review = button->userdata;
	review->slow = !review->slow;
	button->label.text = review->slow ? "慢放：10 倍" : "慢放：关";
	view_set_needs_layout(&button->base);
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
		bar->background_gradient = &gradients[i];
		if (named) view_add_subview(bar, &create_text(review, names[i], 28, (SDL_Color){255, 255, 255, 255})->base);
	}
}

// MARK: ---拖动---
static void update_gap(ReviewDemo *review);
static void set_drop_icons(ReviewDemo *review, float opacity);

static void SDLCALL drag_glass(View *view, PointerEvent *event) {
	ReviewDemo *review = current;
	press_glass(view, event); // 按住时的弹性
	if (event->phase == POINTER_DOWN && event->over && !event->handled) {
		review->dragged = view;
		review->grabbed = (SDL_FPoint){event->x - view->x, event->y - view->y};
		event->handled = true;
	}
	if (review->dragged != view) return;
	if (!event->held) review->dragged = NULL;
	SDL_FPoint *position = find_position(review, view);
	if (event->phase != POINTER_MOVED || !event->held || !position) return;
	position->x = SDL_clamp(event->x - review->grabbed.x - review->stage.x, 0, STAGE_WIDTH - view->width);
	position->y = SDL_clamp(event->y - review->grabbed.y - review->stage.y, 0, STAGE_HEIGHT - view->height);
	event->changed = event->handled = true;
	if (review->container.base.parent) {
		set_drop_icons(review, 1);
		update_gap(review);
	}
	request_layout(review);
}

// MARK: ---1 按压---
static void SDLCALL count_click(Button *button) {
	ReviewDemo *review = button->userdata;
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
		button->on_click = count_click;
		button->userdata = review;
	}
	add_glass(review, &review->stage, (SDL_FRect){120, 182, 200, 136}, 36, "玻璃面板，也能按")->effect_is_interactive = true;
	Button *push = &review->buttons[review->button_count++];
	button_init(push, "普通按钮，用来对比：不会放大");
	push->on_click = count_click;
	push->userdata = review;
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
static void SDLCALL advance_merge(Button *button) {
	ReviewDemo *review = button->userdata;
	static char *const titles[] = {"靠近", "合成一块", "分开"};
	const float distances[] = {144, 77, 0};
	review->step = (review->step + 1) % 3;
	button->label.text = titles[review->step];
	view_set_needs_layout(&button->base);
	animation_begin(&review->stage, ANIMATION_BOUNCY);
	for (int i = 0; i < 3; i++) {
		*find_position(review, &review->glasses[i].base) = (SDL_FPoint){184 + (float)(i - 1) * distances[review->step], 170};
	}
	set_drop_icons(review, review->step == 2 ? 0 : 1);
	update_gap(review);
	animation_end();
}

static void SDLCALL cycle_spacing(Button *button) {
	ReviewDemo *review = button->userdata;
	static char *const titles[] = {"融合距离：0", "融合距离：24", "融合距离：48"};
	review->spacing = review->spacing >= 48 ? 0 : review->spacing + 24;
	button->label.text = titles[review->spacing / 24];
	view_set_needs_layout(&button->base);
	glass_effect_container_view_set_spacing(&review->container, (float)review->spacing);
	update_gap(review);
}

static void create_merge(ReviewDemo *review) {
	add_background(review, 380, true);
	glass_effect_container_view_init(&review->container);
	View *group = &review->container.base;
	set_size(group, STAGE_WIDTH, 380);
	group->layout_subviews = layout_placed;
	place(review, &review->stage, group, 0, 0);
	review->spacing = 24;
	glass_effect_container_view_set_spacing(&review->container, 24);
	static char *const names[] = {"♥", "★", "♪"};
	for (int i = 0; i < 3; i++) {
		GlassEffectView *drop = add_glass(review, group, (SDL_FRect){40 + (float)i * 144, 170, 72, 72}, 36, names[i]);
		drop->effect_is_interactive = true;
		drop->effect.tint_amount = 0;
		drop->base.handle_pointer = drag_glass;
	}
	add_info(review, 0, 394);
	update_gap(review);
	add_control(review, "靠近", advance_merge);
	add_control(review, "融合距离：24", cycle_spacing);
	add_control(review, "慢放：关", toggle_slow);
}

// MARK: ---3 折射---
static void SDLCALL resize_lenses(Button *button) {
	ReviewDemo *review = button->userdata;
	review->changed = !review->changed;
	button->label.text = review->changed ? "变大" : "变小";
	view_set_needs_layout(&button->base);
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
		lens->base.handle_pointer = drag_glass;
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

static void SDLCALL toggle_dark_dyes(Button *button) {
	ReviewDemo *review = button->userdata;
	review->dark = !review->dark;
	button->label.text = review->dark ? "外观：深色" : "外观：浅色";
	view_set_needs_layout(&button->base);
	set_dyes(review);
	request_layout(review);
}

static void SDLCALL toggle_translucent(Button *button) {
	ReviewDemo *review = button->userdata;
	review->translucent = !review->translucent;
	button->label.text = review->translucent ? "染色：半透明" : "染色：不透明";
	view_set_needs_layout(&button->base);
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

static void SDLCALL toggle_dark_tints(Button *button) {
	ReviewDemo *review = button->userdata;
	review->dark = !review->dark;
	button->label.text = review->dark ? "外观：深色" : "外观：浅色";
	view_set_needs_layout(&button->base);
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
		panel->background_material = material_get((MaterialKind)(i / 2), dark);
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

static void SDLCALL toggle_inner_shadows(Button *button) {
	ReviewDemo *review = button->userdata;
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
		add_box(review, (SDL_FRect){x, y, 80, 74}, 10, (SDL_Color){0})->background_gradient = &rainbow;
		View *front = add_box(review, (SDL_FRect){x + 10, y + 10, 60, 54}, 10, (SDL_Color){0});
		front->background_gradient = &ink;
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

static void SDLCALL switch_resizing(Button *button) {
	ReviewDemo *review = button->userdata;
	review->translucent = !review->translucent;
	button->label.text = review->translucent ? "花边：平铺" : "花边：拉伸";
	view_set_needs_layout(&button->base);
	review->images[2].resizing_mode = review->translucent ? IMAGE_RESIZING_TILE : IMAGE_RESIZING_STRETCH;
	request_layout(review);
}

static void SDLCALL resize_images(Button *button) {
	ReviewDemo *review = button->userdata;
	review->changed = !review->changed;
	animation_begin(&review->stage, ANIMATION_EASE_IN_OUT(0.8f));
	for (int i = 1; i < 3; i++) set_size(&review->images[i].base, review->changed ? 100 : 165, review->changed ? 64 : 100);
	for (int i = 4; i < 6; i++) set_size(&review->images[i].base, review->changed ? 120 : 210, review->changed ? 60 : 96);
	request_layout(review);
	animation_end();
}

static void SDLCALL change_message(Button *button) {
	static char *const messages[] = {"你好", "你好，周末有空吗？", "你好，周末有空吗？天气不错，我们可以去公园走走，顺便试试那家新开的面馆。"};
	ReviewDemo *review = button->userdata;
	animation_begin(&review->stage, ANIMATION_SNAPPY);
	Label *message = TO_VIEW(review->images[3].base.first_child, Label);
	review->clicks = (review->clicks + 1) % 3;
	message->text = messages[review->clicks];
	view_set_needs_layout(&message->base);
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

static void SDLCALL cycle_appearance(Button *button) {
	ReviewDemo *review = button->userdata;
	static char *const titles[] = {"外观：跟随系统", "外观：浅色", "外观：深色"};
	Appearance next = (Appearance)((review->root->appearance + 1) % 3);
	button->label.text = titles[next];
	view_set_needs_layout(&button->base);
	animation_begin(review->root, ANIMATION_EASE_IN_OUT(0.35f));
	review->root->appearance = next;
	update_theme(review);
	animation_end();
}

static void add_field(ReviewDemo *review, int index, float x, float y, const char *text) {
	TextField *field = &review->fields[index];
	text_field_init(field, text);
	field->placeholder = "提示文字";
	field->base.sizing_rule_horizontal = SIZING_RULE_FIXED;
	field->base.width = 205;
	place(review, &review->stage, &field->base, x, y);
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
	add_box(review, (SDL_FRect){0, 286, STAGE_WIDTH, 92}, 16, (SDL_Color){0})->background_gradient = &gradient;
	View *panel = add_box(review, (SDL_FRect){20, 304, 185, 56}, 14, (SDL_Color){0});
	panel->background_material = material_get_dynamic(MATERIAL_MENU);
	view_add_subview(panel, &create_text(review, "毛玻璃", 16, COLOR_LABEL)->base);
	add_glass_button(review, (SDL_FRect){235, 310, 185, 44}, "玻璃按钮", (SDL_Color){0});
	add_info(review, 0, 392);
	update_theme(review);
	add_control(review, "外观：跟随系统", cycle_appearance);
}

// MARK: ---11 右键菜单---
static void SDLCALL show_choice(MenuItem *item) {
	ReviewDemo *review = current;
	SDL_snprintf(review->info_text, sizeof review->info_text, "选择了：%s", item->title);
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

static void SDLCALL pop_up_below(Button *button) {
	ReviewDemo *review = button->userdata;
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

static void SDLCALL cycle_menu_appearance(Button *button) {
	ReviewDemo *review = button->userdata;
	bool dark = !view_is_dark(review->root);
	button->label.text = dark ? "外观：深色" : "外观：浅色";
	view_set_needs_layout(&button->base);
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
	table->base.background_color = COLOR_WINDOW_BACKGROUND;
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
		button->on_click = pop_up_below;
		button->userdata = review;
		place(review, &review->stage, &button->base, 230, 210 + (float)i * 40);
	}
	View *corner = add_box(review, (SDL_FRect){230, 300, 210, 76}, 14, COLOR_FILL);
	corner->menu = menu;
	view_add_subview(corner, &create_text(review, "靠近边缘，向左向上弹出", 14, COLOR_SECONDARY_LABEL)->base);
	SDL_strlcpy(review->info_text, "还没有选择", sizeof review->info_text);
	add_info(review, 0, 392);
	add_control(review, "外观：浅色", cycle_menu_appearance);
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
		"应看到：弹出对应的菜单。列表中针对点击的那一行，输入框中为剪切、拷贝、粘贴。", create_menus}
};

static void show_page(ReviewDemo *review, int page) {
	int count = (int)SDL_arraysize(pages);
	while (review->stage.first_child) view_destroy(review->stage.first_child);
	review->image_count = review->box_count = review->label_count = review->button_count = review->glass_count = review->control_count = review->placed_count = 0;
	review->container = (GlassEffectContainerView){0};
	while (review->menu_count) menu_destroy(review->menus[--review->menu_count]);
	review->root->appearance = APPEARANCE_LIGHT; // 其他页的颜色是按浅色准备的
	review->info = NULL;
	review->dragged = NULL;
	review->dark = review->changed = review->translucent = review->slow = false;
	review->clicks = review->step = 0;
	for (int i = 0; i < MAX_CONTROLS; i++) review->controls[i].base.hidden = true;
	review->page = (page + count) % count;
	const ReviewPage *shown = &pages[review->page];
	SDL_snprintf(review->title_text, sizeof review->title_text, "%d/%d  %s", review->page + 1, count, shown->title);
	review->title.text = review->title_text;
	review->action.text = shown->action;
	review->expected.text = shown->expected;
	shown->create(review);
	view_set_needs_layout(&review->column);
	*review->layout_dirty = true;
}

static void SDLCALL show_previous(Button *button) {
	ReviewDemo *review = button->userdata;
	show_page(review, review->page - 1);
}

static void SDLCALL show_next(Button *button) {
	ReviewDemo *review = button->userdata;
	show_page(review, review->page + 1);
}

ReviewDemo *review_create(View *root, const char *name, bool *layout_dirty) {
	ReviewDemo *review = SDL_calloc(1, sizeof *review);
	if (!review) return NULL;
	current = review;
	review->layout_dirty = layout_dirty;
	review->root = root;
	review->info_color = color_create_dynamic((SDL_Color){60, 66, 80, 255}, (SDL_Color){175, 182, 196, 255});
	root->background_color = color_create_dynamic((SDL_Color){217, 228, 244, 255}, COLOR_WINDOW_BACKGROUND);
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
	review->previous.on_click = show_previous;
	review->previous.shortcut = SDLK_LEFT;
	review->next.on_click = show_next;
	review->next.shortcut = SDLK_RIGHT;
	review->previous.userdata = review->next.userdata = review;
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
	review->stage.layout_subviews = layout_placed;
	view_add_subview(column, &review->stage);
	view_init(footer);
	footer->axis = AXIS_HORIZONTAL;
	footer->spacing = 10;
	view_add_subview(column, footer);
	for (int i = 0; i < MAX_CONTROLS; i++) {
		button_init(&review->controls[i], "");
		review->controls[i].userdata = review;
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
	if (current == review) current = NULL;
	SDL_free(review); // 其中的视图已经随 root 释放
}

void review_handle_event(ReviewDemo *review, const SDL_Event *event) {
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
