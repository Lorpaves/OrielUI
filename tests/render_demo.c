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
	View root = {0}, card = {0}, header = {0}, footer = {0};
	if (!window || !r || !font_manager_init() || !renderer_init(r, window)) goto done;

	// Root → Card → Button。两个不透明的父节点都应能看到子节点的阴影。
	// Windows 和 X11 的窗口大小以物理像素为单位，按系统的缩放比例放大。
	float unit = view_get_window_unit(window);
	if (unit != 1) SDL_SetWindowSize(window, (int)(480 * unit), (int)(300 * unit));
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
	font_manager_deinit();
	if (window) SDL_DestroyWindow(window);
	SDL_Quit();
	return result;
}
