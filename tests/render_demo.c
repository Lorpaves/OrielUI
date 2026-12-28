#include "../Renderer.h"
#include "../View.h"
#include "../Button.h"
#include "../Focus.h"
#include "../Label.h"
#include "../Image.h"
#include "../Font.h"
#include "../ScrollView.h"
#include "../TextField.h"
#include "render_demo.h"
#include <SDL3/SDL.h>

// 生成一张渐变图，避免 demo 依赖外部素材。
static SDL_Surface *create_gradient(int size) {
	SDL_Surface *surface = SDL_CreateSurface(size, size, SDL_PIXELFORMAT_RGBA32);
	if (!surface) return NULL;
	for (int y = 0; y < size; y++) {
		for (int x = 0; x < size; x++)
			SDL_WriteSurfacePixel(surface, x, y, 255, (Uint8)(200 - 140 * y / size), (Uint8)(60 + 180 * x / size), 255);
	}
	return surface;
}

enum { LIST_COUNT = 1000 };

typedef struct ListRow {
	View base, texts;
	Image icon;
	Label title, detail;
	char title_text[32], detail_text[64];
} ListRow;

typedef struct ListDemo {
	Label heading;
	ScrollView list;
	ListRow rows[LIST_COUNT];
} ListDemo;

// 固定的大标题下面是可滚动的列表，每行包含图标、粗体标题和小字说明。
static ListDemo *create_list(View *root) {
	ListDemo *demo = SDL_calloc(1, sizeof *demo);
	if (!demo) return NULL;
	root->axis = AXIS_VERTICAL;
	root->padding = (EdgeInset){.top = 16};
	root->spacing = 12;
	root->alignment_x = root->alignment_y = 0;
	label_init(&demo->heading, "列表 List 😀");
	label_set_font(&demo->heading, 28, FONT_WEIGHT_BOLD);
	demo->heading.base.padding.left = 16;
	view_add_subview(root, &demo->heading.base);

	scroll_view_init(&demo->list);
	View *list = &demo->list.base;
	list->spacing = 8;
	list->padding = (EdgeInset){.top = 4, .bottom = 16, .left = 16, .right = 16};
	view_add_subview(root, list);

	for (int i = 0; i < LIST_COUNT; i++) {
		ListRow *row = &demo->rows[i];
		view_init(&row->base);
		row->base.axis = AXIS_HORIZONTAL;
		row->base.spacing = 12;
		row->base.padding = (EdgeInset){10, 10, 12, 12};
		row->base.alignment_y = 0.5f;
		row->base.sizing_rule_horizontal = SIZING_RULE_GROW;
		row->base.background_color = (SDL_Color){255, 255, 255, 255};
		row->base.corner_radius = (CornerRadii){12, 12, 12, 12};
		view_add_subview(list, &row->base);

		image_init(&row->icon, NULL);
		row->icon.base.sizing_rule_horizontal = row->icon.base.sizing_rule_vertical = SIZING_RULE_FIXED;
		row->icon.base.width = row->icon.base.height = 36;
		row->icon.base.corner_radius = (CornerRadii){10, 10, 10, 10};
		row->icon.base.background_color = (SDL_Color){(Uint8)(i * 37), (Uint8)(120 + i * 13 % 100), 220, 255};
		view_add_subview(&row->base, &row->icon.base);

		view_init(&row->texts);
		row->texts.axis = AXIS_VERTICAL;
		row->texts.spacing = 2;
		view_add_subview(&row->base, &row->texts);
		SDL_snprintf(row->title_text, sizeof row->title_text, "第 %d 行 Row", i + 1);
		label_init(&row->title, row->title_text);
		label_set_font(&row->title, 16, FONT_WEIGHT_BOLD);
		view_add_subview(&row->texts, &row->title.base);
		static const char *const details[] = {
			"12pt 说明文字 detail %d 👍🏽", "한국어 텍스트 %d", "نص عربي مع Metal (%d)", "ข้อความภาษาไทย %d", "हिन्दी पाठ %d"
		};
		SDL_snprintf(row->detail_text, sizeof row->detail_text, details[i % (int)SDL_arraysize(details)], i + 1);
		label_init(&row->detail, row->detail_text);
		label_set_font(&row->detail, 12, FONT_WEIGHT_REGULAR);
		row->detail.text_color = (SDL_Color){110, 115, 130, 255};
		view_add_subview(&row->texts, &row->detail.base);
	}
	return demo;
}

// 两个输入框和一个默认按钮，按回车或点击按钮后显示问候。
typedef struct FormDemo {
	View fields;
	Label heading, greeting;
	TextField name, note;
	Button submit;
	char message[256];
	bool *layout_dirty;
} FormDemo;

static void SDLCALL greet(Button *button) {
	FormDemo *form = button->userdata;
	SDL_snprintf(form->message, sizeof form->message, "你好，%s！%s", form->name.text, form->note.text);
	*form->layout_dirty = true;
}

// 没有填写名字时不能提交。
static void SDLCALL check_name(TextField *field) {
	FormDemo *form = field->userdata;
	form->submit.enabled = field->length > 0;
}

static FormDemo *create_form(View *root, bool *layout_dirty) {
	FormDemo *form = SDL_calloc(1, sizeof *form);
	if (!form) return NULL;
	form->layout_dirty = layout_dirty;
	root->axis = AXIS_VERTICAL;
	view_init(&form->fields);
	form->fields.axis = AXIS_VERTICAL;
	form->fields.spacing = 14;
	form->fields.sizing_rule_horizontal = SIZING_RULE_FIXED;
	form->fields.width = 260;
	view_add_subview(root, &form->fields);

	label_init(&form->heading, "输入框 Text Field");
	label_set_font(&form->heading, 22, FONT_WEIGHT_BOLD);
	text_field_init(&form->name, NULL);
	form->name.placeholder = "名字";
	form->name.on_change = check_name;
	form->name.userdata = form;
	text_field_init(&form->note, "The quick brown fox 跳过了懒狗 😀");
	form->note.placeholder = "想说的话";
	button_init(&form->submit, "打招呼");
	form->submit.shortcut = SDLK_RETURN;
	form->submit.on_click = greet;
	form->submit.userdata = form;
	form->submit.enabled = false;
	label_init(&form->greeting, form->message);
	label_set_font(&form->greeting, 13, FONT_WEIGHT_REGULAR);
	View *views[] = {&form->heading.base, &form->name.base, &form->note.base, &form->submit.base, &form->greeting.base};
	for (size_t i = 0; i < SDL_arraysize(views); i++) view_add_subview(&form->fields, views[i]);
	focus_set(root, &form->name.base);
	return form;
}

// 富文本：各种样式、段落、图片和链接。
typedef struct TextDemo {
	View column;
	Label styled, markdown;
	AttributedText *styled_text, *markdown_text;
	bool *layout_dirty;
} TextDemo;

// 点击链接后在末尾显示地址，不打开浏览器。
static void SDLCALL show_link(Label *label, const char *link) {
	TextDemo *demo = label->userdata;
	attributed_text_append(demo->markdown_text, "\n点击了 ", (TextStyle){0});
	attributed_text_append(demo->markdown_text, link, (TextStyle){TEXT_MONOSPACED, .monospaced = true});
	*demo->layout_dirty = true;
}

static TextDemo *create_text(View *root, bool *layout_dirty) {
	TextDemo *demo = SDL_calloc(1, sizeof *demo);
	if (!demo) return NULL;
	demo->layout_dirty = layout_dirty;
	root->alignment_x = root->alignment_y = 0;
	root->padding = (EdgeInset){20, 20, 24, 24};
	view_init(&demo->column);
	demo->column.axis = AXIS_VERTICAL;
	demo->column.spacing = 12;
	demo->column.sizing_rule_horizontal = SIZING_RULE_GROW;
	view_add_subview(root, &demo->column);

	const SDL_Color red = {255, 59, 48, 255}, yellow = {255, 214, 10, 255}, gray = {110, 115, 130, 255};
	AttributedText *text = demo->styled_text = attributed_text_create("富文本 Rich Text\n");
	attributed_text_add(text, TEXT_RANGE_ALL, (TextStyle){TEXT_SIZE | TEXT_WEIGHT, .size = 24, .weight = FONT_WEIGHT_BOLD});
	attributed_text_append(text, "合计 ", (TextStyle){0});
	attributed_text_append(text, "¥128", (TextStyle){TEXT_SIZE | TEXT_WEIGHT | TEXT_COLOR, .size = 28, .weight = FONT_WEIGHT_BOLD, .color = red});
	attributed_text_append(text, ".00  ", (TextStyle){TEXT_COLOR, .color = red});
	attributed_text_append(text, "¥168", (TextStyle){TEXT_STRIKETHROUGH | TEXT_COLOR, .strikethrough = TEXT_LINE_SINGLE, .color = gray});
	attributed_text_append(text, "  x", (TextStyle){0});
	attributed_text_append(text, "2", (TextStyle){TEXT_SIZE | TEXT_BASELINE_OFFSET, .size = 10, .baseline_offset = 6});
	attributed_text_append(text, " + H", (TextStyle){0});
	attributed_text_append(text, "2", (TextStyle){TEXT_SIZE | TEXT_BASELINE_OFFSET, .size = 10, .baseline_offset = -3});
	attributed_text_append(text, "O  ", (TextStyle){0});
	attributed_text_append(text, "标记", (TextStyle){TEXT_BACKGROUND, .background = yellow});
	SDL_Surface *surface = create_gradient(64);
	attributed_text_append(text, "  图片 ", (TextStyle){0});
	attributed_text_append_image(text, surface, 20, 20, (TextStyle){TEXT_BASELINE_OFFSET, .baseline_offset = -4});
	SDL_DestroySurface(surface);
	attributed_text_append(text, "\n这一段靠右 😀", (TextStyle){0});
	attributed_text_set_paragraph(text, attributed_text_find(text, "靠右"), (ParagraphStyle){.alignment = TEXT_ALIGN_RIGHT});
	label_init(&demo->styled, NULL);
	demo->styled.attributed = text;
	demo->styled.base.sizing_rule_horizontal = SIZING_RULE_GROW;
	view_add_subview(&demo->column, &demo->styled.base);

	demo->markdown_text = attributed_text_create_markdown(
		"Markdown：**粗体**、*italic*、~~删除线~~、`code` 和 [可以点击的链接](https://www.libsdl.org)。"
		"这一段首行缩进两个字，超出宽度后自动换行 **bold wraps too**。"
	);
	attributed_text_set_paragraph(demo->markdown_text, TEXT_RANGE_ALL, (ParagraphStyle){.first_line_indent = 28, .line_spacing = 4});
	label_init(&demo->markdown, NULL);
	label_set_font(&demo->markdown, 14, FONT_WEIGHT_REGULAR);
	demo->markdown.attributed = demo->markdown_text;
	demo->markdown.on_link = show_link;
	demo->markdown.userdata = demo;
	view_add_subview(&demo->column, &demo->markdown.base);
	return demo;
}

static void destroy_text(TextDemo *demo) {
	if (!demo) return;
	attributed_text_destroy(demo->styled_text);
	attributed_text_destroy(demo->markdown_text);
	SDL_free(demo);
}

// 动画：每个按钮演示一种变化，可以在途中连续点击。
enum { ANIMATION_BUTTONS = 7, ANIMATION_CHIPS = 6 };

typedef struct AnimationDemo {
	View column, buttons, stage, ball, chips, spinner, media, panel;
	Image picture;
	Label caption;
	int picture_index, gradient_index;
	bool large, bold;
	View *added[ANIMATION_CHIPS];
	int added_count;
	Button controls[ANIMATION_BUTTONS];
	bool moved;
	bool *layout_dirty;
} AnimationDemo;

// 位置、大小、颜色、圆角和旋转一起变化。
static void SDLCALL move_ball(Button *button) {
	AnimationDemo *demo = button->userdata;
	demo->moved = !demo->moved;
	animation_begin(&button->base, ANIMATION_BOUNCY);
	demo->stage.alignment_x = demo->moved ? 1 : 0;
	demo->ball.width = demo->moved ? 120 : 56;
	demo->ball.background_color = demo->moved ? (SDL_Color){255, 149, 0, 255} : (SDL_Color){0, 122, 255, 255};
	demo->ball.rotation = demo->moved ? 180 : 0;
	float radius = demo->moved ? 28 : 14;
	demo->ball.corner_radius = (CornerRadii){radius, radius, radius, radius};
	animation_end();
	*demo->layout_dirty = true;
}

static void SDLCALL add_chip(Button *button) {
	AnimationDemo *demo = button->userdata;
	if (demo->added_count == ANIMATION_CHIPS) return;
	View *chip = view_create();
	if (!chip) return;
	static const SDL_Color colors[3] = {{52, 199, 89, 255}, {175, 82, 222, 255}, {255, 45, 85, 255}};
	chip->sizing_rule_horizontal = chip->sizing_rule_vertical = SIZING_RULE_FIXED;
	chip->width = 48;
	chip->height = 32;
	chip->corner_radius = (CornerRadii){10, 10, 10, 10};
	chip->background_color = colors[demo->added_count % 3];
	chip->transition = TRANSITION_OPACITY | TRANSITION_SCALE;
	animation_begin(&button->base, ANIMATION_SNAPPY);
	view_insert_subview_left(&demo->chips, chip, demo->added_count ? demo->added[demo->added_count - 1] : &demo->spinner);
	animation_end();
	demo->added[demo->added_count++] = chip;
	*demo->layout_dirty = true;
}

static void SDLCALL remove_chip(Button *button) {
	AnimationDemo *demo = button->userdata;
	if (!demo->added_count) return;
	animation_begin(&button->base, ANIMATION_SNAPPY);
	view_destroy_animated(demo->added[--demo->added_count]);
	animation_end();
	*demo->layout_dirty = true;
}

// 第二张是带透明部分的圆环，切换时背景不会闪一下。
static SDL_Surface *create_picture(int index) {
	const int size = 144;
	if (index == 0) return create_gradient(size);
	SDL_Surface *surface = SDL_CreateSurface(size, size, SDL_PIXELFORMAT_RGBA32);
	if (!surface) return NULL;
	for (int y = 0; y < size; y++) {
		for (int x = 0; x < size; x++) {
			float dx = (float)x - size / 2.0f + 0.5f, dy = (float)y - size / 2.0f + 0.5f;
			float distance = SDL_fabsf(SDL_sqrtf(dx * dx + dy * dy) - size * 0.32f) - size * 0.12f;
			SDL_WriteSurfacePixel(surface, x, y, 20, (Uint8)(120 + 100 * y / size), 160, (Uint8)(SDL_clamp(0.5f - distance, 0.0f, 1.0f) * 255));
		}
	}
	return surface;
}

static void SDLCALL switch_picture(Button *button) {
	AnimationDemo *demo = button->userdata;
	SDL_Surface *surface = create_picture(!demo->picture_index);
	if (!surface) return;
	demo->picture_index = !demo->picture_index;
	animation_begin(&button->base, ANIMATION_EASE_IN_OUT(0.6f));
	SDL_DestroySurface(demo->picture.surface);
	demo->picture.surface = surface;
	animation_end();
	*demo->layout_dirty = true;
}

static void set_caption_font(AnimationDemo *demo, Animation animation) {
	animation_begin(&demo->caption.base, animation);
	label_set_font(&demo->caption, demo->large ? 34 : 16, demo->bold ? FONT_WEIGHT_BOLD : FONT_WEIGHT_REGULAR);
	animation_end();
	*demo->layout_dirty = true;
}

static void SDLCALL switch_size(Button *button) {
	AnimationDemo *demo = button->userdata;
	demo->large = !demo->large;
	set_caption_font(demo, ANIMATION_BOUNCY);
}

static void SDLCALL switch_weight(Button *button) {
	AnimationDemo *demo = button->userdata;
	demo->bold = !demo->bold;
	set_caption_font(demo, ANIMATION_SMOOTH);
}

// 依次为两个颜色、三个颜色、径向，最后是没有渐变的纯色。
static const Gradient demo_gradients[] = {
	{.end = {1, 1}, .stop_count = 2, .stops = {{.color = {64, 148, 255, 255}}, {.color = {34, 68, 210, 255}}}},
	{.start = {0, 1}, .end = {1, 0}, .stop_count = 3,
		.stops = {{.color = {120, 70, 230, 255}}, {.color = {230, 70, 160, 255}}, {.color = {255, 140, 90, 255}}}},
	{.type = GRADIENT_RADIAL, .start = {0.3f, 0.3f}, .end = {1, 1.4f}, .stop_count = 2,
		.stops = {{.color = {90, 220, 200, 255}}, {.color = {30, 70, 160, 255}}}}
};

static void SDLCALL switch_gradient(Button *button) {
	AnimationDemo *demo = button->userdata;
	demo->gradient_index = (demo->gradient_index + 1) % 4;
	animation_begin(&button->base, ANIMATION_EASE_IN_OUT(0.8f));
	demo->panel.background_gradient = demo->gradient_index < 3 ? &demo_gradients[demo->gradient_index] : NULL;
	animation_end();
}

static AnimationDemo *create_animation(View *root, bool *layout_dirty) {
	AnimationDemo *demo = SDL_calloc(1, sizeof *demo);
	if (!demo) return NULL;
	demo->layout_dirty = layout_dirty;
	root->padding = (EdgeInset){24, 24, 24, 24};
	root->alignment_x = root->alignment_y = 0;
	view_init(&demo->column);
	view_init(&demo->buttons);
	view_init(&demo->stage);
	view_init(&demo->ball);
	view_init(&demo->chips);
	view_init(&demo->spinner);
	demo->column.axis = AXIS_VERTICAL;
	demo->column.spacing = 24;
	demo->column.sizing_rule_horizontal = SIZING_RULE_GROW;
	view_add_subview(root, &demo->column);

	demo->buttons.axis = AXIS_HORIZONTAL;
	demo->buttons.spacing = 8;
	view_add_subview(&demo->column, &demo->buttons);
	static const struct { char *title; void SDLCALL (*on_click)(Button *button); } controls[ANIMATION_BUTTONS] = {
		{"移动", move_ball}, {"添加", add_chip}, {"移除", remove_chip},
		{"图片", switch_picture}, {"字号", switch_size}, {"粗细", switch_weight}, {"渐变", switch_gradient}
	};
	for (int i = 0; i < ANIMATION_BUTTONS; i++) {
		button_init(&demo->controls[i], controls[i].title);
		demo->controls[i].on_click = controls[i].on_click;
		demo->controls[i].userdata = demo;
		view_add_subview(&demo->buttons, &demo->controls[i].base);
	}

	demo->stage.axis = AXIS_HORIZONTAL;
	demo->stage.sizing_rule_horizontal = SIZING_RULE_GROW;
	demo->stage.padding = (EdgeInset){12, 12, 12, 12};
	demo->stage.background_color = (SDL_Color){255, 255, 255, 160};
	demo->stage.corner_radius = (CornerRadii){16, 16, 16, 16};
	view_add_subview(&demo->column, &demo->stage);
	View *ball = &demo->ball, *spinner = &demo->spinner;
	ball->sizing_rule_horizontal = ball->sizing_rule_vertical = SIZING_RULE_FIXED;
	ball->width = ball->height = 56;
	ball->corner_radius = (CornerRadii){14, 14, 14, 14};
	ball->background_color = (SDL_Color){0, 122, 255, 255};
	ball->shadow = (Shadow){.color = {0, 0, 0, 90}, .radius = 8, .offset_y = 4, .opacity = 1};
	view_add_subview(&demo->stage, ball);

	demo->chips.axis = AXIS_HORIZONTAL;
	demo->chips.spacing = 8;
	demo->chips.alignment_y = 0.5f;
	view_add_subview(&demo->column, &demo->chips);
	spinner->sizing_rule_horizontal = spinner->sizing_rule_vertical = SIZING_RULE_FIXED;
	spinner->width = spinner->height = 24;
	spinner->corner_radius = (CornerRadii){12, 2, 12, 12};
	spinner->background_color = (SDL_Color){90, 100, 130, 255};
	view_add_subview(&demo->chips, spinner);
	// 一直旋转。
	Animation forever = ANIMATION_LINEAR(1.2f);
	forever.repeat_count = ANIMATION_FOREVER;
	animation_begin(spinner, forever);
	spinner->rotation = 360;
	animation_end();

	view_init(&demo->media);
	view_init(&demo->panel);
	demo->media.axis = AXIS_HORIZONTAL;
	demo->media.spacing = 12;
	demo->media.sizing_rule_horizontal = SIZING_RULE_GROW;
	view_add_subview(&demo->column, &demo->media);
	image_init(&demo->picture, NULL);
	demo->picture.surface = create_picture(0);
	View *picture = &demo->picture.base, *panel = &demo->panel;
	picture->sizing_rule_horizontal = picture->sizing_rule_vertical = SIZING_RULE_FIXED;
	picture->width = picture->height = 72;
	picture->corner_radius = (CornerRadii){16, 16, 16, 16};
	view_add_subview(&demo->media, picture);
	panel->sizing_rule_horizontal = SIZING_RULE_GROW;
	panel->sizing_rule_vertical = SIZING_RULE_FIXED;
	panel->height = 72;
	panel->alignment_x = panel->alignment_y = 0.5f;
	panel->corner_radius = (CornerRadii){16, 16, 16, 16};
	panel->background_color = (SDL_Color){88, 86, 214, 255};
	panel->background_gradient = &demo_gradients[0];
	view_add_subview(&demo->media, panel);
	label_init(&demo->caption, "字号 Font 😀");
	label_set_font(&demo->caption, 16, FONT_WEIGHT_REGULAR);
	demo->caption.text_color = (SDL_Color){255, 255, 255, 255};
	view_add_subview(panel, &demo->caption.base);
	return demo;
}

// 开关卡片和按钮的阴影。userdata 指向主循环的 layout_dirty，文字变了需要重新布局。
static void SDLCALL toggle_shadows(Button *button) {
	View *footer = button->base.parent, *card = footer->parent;
	bool shown = card->shadow.opacity <= 0;
	card->shadow.opacity = shown;
	for (View *view = footer->first_child; view; view = view->next_sibling) view->shadow.opacity = shown;
	button->label.text = shown ? "Shadows on" : "Shadows off";
	*(bool *)button->userdata = true;
}

// 恢复方向键造成的旋转和缩放。
static void SDLCALL reset_card(Button *button) {
	View *card = button->base.parent->parent;
	card->rotation = 0;
	card->scale_x = card->scale_y = 1;
}

int render_demo(DemoMode mode, const char *image_path) {
	if (!SDL_Init(SDL_INIT_VIDEO)) {
		SDL_Log("%s", SDL_GetError());
		return 1;
	}
	int result = 1;
	SDL_Window *window = SDL_CreateWindow("c_view  |  Arrows: transform, Tab: switch, Space: press, Return: reset", 480, 300,
		SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY);
	Renderer *r = renderer_create();
	Label title = {0};
	Button toggle = {0}, reset = {0};
	bool layout_dirty = true, content_dirty = false, window_dirty = false;
	Image avatar = {0}, picture = {0};
	ListDemo *list = NULL;
	FormDemo *form = NULL;
	TextDemo *text = NULL;
	AnimationDemo *animation = NULL;
	View root = {0}, card = {0}, header = {0}, footer = {0};
	if (!window || !r || !font_manager_init() || !renderer_init(r, window)) goto done;

	// Root → Card → Button。两个不透明的父节点都应能看到子节点的阴影。
	// Windows 和 X11 的窗口大小以物理像素为单位，按系统的缩放比例放大。
	float unit = view_get_window_unit(window);
	int height = mode == DEMO_ANIMATION ? 400 : 300;
	if (unit != 1 || height != 300) SDL_SetWindowSize(window, (int)(480 * unit), (int)((float)height * unit));
	view_init(&root);
	view_init(&header);
	view_init(&footer);
	view_init(&card);
	view_add_subview(&card, &header);
	view_add_subview(&card, &footer);
	root.sizing_rule_horizontal = root.sizing_rule_vertical = SIZING_RULE_FIXED;
	root.alignment_x = root.alignment_y = 0.5f;
	root.background_color = (SDL_Color){217, 228, 244, 255};

	card.sizing_rule_horizontal = card.sizing_rule_vertical = SIZING_RULE_FIXED;
	card.width = 240;
	card.height = 140;
	card.alignment_x = card.alignment_y = 0.5f;
	card.spacing = 16;
	static const Gradient blue = {
		.end = {1, 1}, .stop_count = 2, .stops = {{.color = {64, 148, 255, 255}}, {.color = {34, 68, 210, 255}}}
	};
	card.background_gradient = &blue;
	card.border = (Border){.width = 3, .color = {255, 255, 255, 255}};
	card.shadow = (Shadow){.color = {10, 23, 51, 128}, .radius = 24, .offset_y = 12, .opacity = 1};

	card.corner_radius = (CornerRadii){24, 24, 24, 24};

	button_init(&toggle, "Shadows on");
	toggle.on_click = toggle_shadows;
	toggle.userdata = &layout_dirty;
	button_init(&reset, "Reset");
	reset.on_click = reset_card;
	reset.shortcut = SDLK_RETURN;
	Button *buttons[] = {&toggle, &reset};
	const float widths[] = {120, 72};
	for (int i = 0; i < 2; i++) {
		label_set_font(&buttons[i]->label, 16, FONT_WEIGHT_REGULAR);
		buttons[i]->label.text_color = (SDL_Color){22, 74, 165, 255};
		View *base = &buttons[i]->base;
		base->focus_rule = FOCUS_ALWAYS; // 不管系统有没有打开“键盘导航”，都可以试用
		base->sizing_rule_horizontal = base->sizing_rule_vertical = SIZING_RULE_FIXED;
		base->width = widths[i];
		base->height = 44;
		base->background_color = (SDL_Color){255, 255, 255, 255};
		base->shadow = (Shadow){.color = {5, 19, 75, 180}, .radius = 12, .offset_y = 6, .opacity = 1};
		base->corner_radius = (CornerRadii){14, 14, 14, 14};
		view_add_subview(&footer, base);
	}
	footer.axis = AXIS_HORIZONTAL;
	footer.spacing = 12;
	header.alignment_y = 0.5f;
	header.spacing = 10;
	header.axis = AXIS_HORIZONTAL;
	image_init(&avatar, NULL);
	view_add_subview(&header, &avatar.base);
	avatar.surface = create_gradient(128);
	if (!avatar.surface) goto done;
	avatar.base.sizing_rule_horizontal = avatar.base.sizing_rule_vertical = SIZING_RULE_FIXED;
	avatar.base.width = avatar.base.height = 32;
	avatar.base.corner_radius = (CornerRadii){10, 10, 10, 10};
	avatar.base.border = (Border){.width = 2, .color = {255, 255, 255, 255}};
	label_init(&title, "你好，Metal 😀");
	view_add_subview(&header, &title.base);
	title.text_color = (SDL_Color){255, 255, 255, 255};
	if (mode == DEMO_IMAGE) {
		if (!image_init(&picture, image_path)) goto done;
		picture.base.sizing_rule_horizontal = picture.base.sizing_rule_vertical = SIZING_RULE_GROW;
		view_add_subview(&root, &picture.base);
	} else if (mode == DEMO_LIST) {
		list = create_list(&root);
		if (!list) goto done;
	} else if (mode == DEMO_FORM) {
		form = create_form(&root, &layout_dirty);
		if (!form) goto done;
	} else if (mode == DEMO_TEXT) {
		text = create_text(&root, &layout_dirty);
		if (!text) goto done;
	} else if (mode == DEMO_ANIMATION) {
		animation = create_animation(&root, &layout_dirty);
		if (!animation) goto done;
	} else {
		view_add_subview(&root, &card);
		focus_set(&root, &toggle.base);
	}

	Uint64 next_update = 0;
	for (;;) {
		Uint64 now = renderer_wait_frame(r, next_update);
		SDL_Event e;
		while (SDL_PollEvent(&e)) {
			if (e.type == SDL_EVENT_QUIT || e.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED ||
			    (e.type == SDL_EVENT_KEY_DOWN && e.key.key == SDLK_ESCAPE)) {
				result = 0;
				goto done;
			}
			if (e.type == SDL_EVENT_WINDOW_RESIZED || e.type == SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED ||
			    e.type == SDL_EVENT_WINDOW_DISPLAY_SCALE_CHANGED) layout_dirty = true;
			window_dirty |= renderer_handle_event(r, &e);
			content_dirty |= view_handle_event(&root, &e);
			// 左右键旋转，上下键缩放。只影响显示，不需要重新布局。
			if (e.type == SDL_EVENT_KEY_DOWN) {
				SDL_Keycode key = e.key.key;
				if (key == SDLK_LEFT || key == SDLK_RIGHT) card.rotation += key == SDLK_RIGHT ? 5 : -5;
				if (key == SDLK_UP || key == SDLK_DOWN)
					card.scale_x = card.scale_y = SDL_clamp(card.scale_x * (key == SDLK_UP ? 1.05f : 1 / 1.05f), 0.2f, 4.0f);
				content_dirty |= key == SDLK_LEFT || key == SDLK_RIGHT || key == SDLK_UP || key == SDLK_DOWN;
			}
		}
		content_dirty |= view_update(&root, now, &next_update);
		if (layout_dirty) {
			// 布局使用逻辑尺寸，高分屏只增加渲染的像素密度。
			if (!view_fit_window(&root, window)) goto done;
			view_layout(&root);
			if (!view_draw(&root, r)) goto done;
		} else if (content_dirty) {
			if (!view_draw(&root, r)) goto done;
		} else if (window_dirty) {
			if (!view_redraw(r)) goto done;
		}
		layout_dirty = content_dirty = window_dirty = false;
	}
done:
	if (result) SDL_Log("Render demo failed: %s", SDL_GetError());
	renderer_destory(r);
	view_destroy(&root);
	view_destroy(&card); // 没有显示卡片时不在 root 中
	SDL_free(list);
	SDL_free(form);
	destroy_text(text);
	SDL_free(animation);
	font_manager_deinit();
	if (window) SDL_DestroyWindow(window);
	SDL_Quit();
	return result;
}
