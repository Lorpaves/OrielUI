#include "CView.h"
#include "render_demo.h"
#include <SDL3/SDL.h>
#include <stdlib.h>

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

// 10 万行的列表，只创建看得见的十几行。行高由文字决定，每组的标题停在顶部。
// 点击或用方向键选择，按住 Command 或 Shift 选择多行，可以插入、删除和收藏。
enum { TABLE_COUNT = 100000 };

typedef struct TableRow {
	View base, texts;
	Label title, detail;
	Button star;
	char title_text[32];
} TableRow;

typedef struct TableHeader {
	Label label;
	char text[32];
} TableHeader;

typedef struct TableDemo {
	Label heading;
	char heading_text[96];
	View top;
	Button insert, remove;
	TableView table;
	int *ids; // 每一行显示的编号
	int count, capacity;
	bool *starred; // 以编号为下标
	int created, inserted;
	bool *layout_dirty;
} TableDemo;

static int SDLCALL get_table_count(TableView *table) {
	return ((TableDemo *)table->userdata)->count;
}

static bool SDLCALL is_table_header(TableView *table, int row) {
	int id = ((TableDemo *)table->userdata)->ids[row];
	return id < TABLE_COUNT && id % 10 == 0;
}

static void update_heading(TableDemo *demo) {
	int row = demo->table.selected_row, selected = table_view_get_selected_count(&demo->table);
	if (row < 0) SDL_snprintf(demo->heading_text, sizeof demo->heading_text, "共 %d 行", demo->count);
	else if (selected > 1) SDL_snprintf(demo->heading_text, sizeof demo->heading_text, "选中 %d 行", selected);
	else SDL_snprintf(demo->heading_text, sizeof demo->heading_text, "第 %d 行，只创建了 %d 个", row + 1, demo->created);
	*demo->layout_dirty = true;
}

static void SDLCALL toggle_star(Button *button) {
	TableDemo *demo = button->userdata;
	int row = table_view_get_row(&demo->table, &button->base);
	if (row < 0) return;
	demo->starred[demo->ids[row]] = !demo->starred[demo->ids[row]];
	animation_begin(&demo->table.base, ANIMATION_SNAPPY);
	table_view_reload_row(&demo->table, row);
	animation_end();
}

// 在选中的行后面插入，没有选中时插入到最前面。
static void SDLCALL insert_row(Button *button) {
	TableDemo *demo = button->userdata;
	if (demo->count == demo->capacity) return;
	int row = demo->table.selected_row + 1;
	SDL_memmove(demo->ids + row + 1, demo->ids + row, (size_t)(demo->count - row) * sizeof *demo->ids);
	demo->ids[row] = TABLE_COUNT + demo->inserted++ % (demo->capacity - TABLE_COUNT);
	demo->count++;
	animation_begin(&demo->table.base, ANIMATION_SNAPPY);
	table_view_insert_rows(&demo->table, row, 1);
	animation_end();
	update_heading(demo);
}

static void SDLCALL remove_row(Button *button) {
	TableDemo *demo = button->userdata;
	TableView *table = &demo->table;
	int first = table_view_next_selected(table, -1);
	if (first < 0) return;
	// 从后往前，每次删除连续的一段。
	animation_begin(&table->base, ANIMATION_SNAPPY);
	for (int end = demo->count; end > first; end--) {
		int row = end;
		while (row > 0 && table_view_is_selected(table, row - 1)) row--;
		if (row == end) continue;
		SDL_memmove(demo->ids + row, demo->ids + end, (size_t)(demo->count - end) * sizeof *demo->ids);
		demo->count -= end - row;
		table_view_remove_rows(table, row, end - row);
		end = row + 1;
	}
	animation_end();
	first = SDL_min(first, demo->count - 1); // 选中下一行，可以连续删除
	if (!table_view_select(table, first)) table_view_select(table, first + 1);
	update_heading(demo);
}

static TableRow *create_table_row(TableDemo *demo) {
	TableRow *row = calloc(1, sizeof *row); // 由 view_destroy 释放，包括里面的标题和按钮
	if (!row) return NULL;
	demo->created++;
	view_init(&row->base);
	row->base.allocated = true;
	row->base.axis = AXIS_HORIZONTAL;
	row->base.spacing = 12;
	row->base.padding = (EdgeInset){8, 8, 12, 12};
	row->base.alignment_y = 0.5f;
	view_init(&row->texts);
	row->texts.sizing_rule_horizontal = SIZING_RULE_GROW;
	row->texts.spacing = 2;
	view_add_subview(&row->base, &row->texts);
	label_init(&row->title, row->title_text);
	label_set_font(&row->title, 14, FONT_WEIGHT_BOLD);
	view_add_subview(&row->texts, &row->title.base);
	label_init(&row->detail, NULL);
	label_set_font(&row->detail, 12, FONT_WEIGHT_REGULAR);
	row->detail.text_color = (SDL_Color){110, 115, 130, 255};
	view_add_subview(&row->texts, &row->detail.base);
	button_init(&row->star, "收藏");
	row->star.on_click = toggle_star;
	row->star.userdata = demo;
	view_add_subview(&row->base, &row->star.base);
	return row;
}

static View *SDLCALL get_table_cell(TableView *table, int index) {
	TableDemo *demo = table->userdata;
	int id = demo->ids[index];
	if (is_table_header(table, index)) {
		TableHeader *header = (TableHeader *)table_view_dequeue(table, "header");
		if (!header) {
			header = calloc(1, sizeof *header);
			if (!header) return NULL;
			demo->created++;
			label_init(&header->label, header->text);
			header->label.base.allocated = true;
			label_set_font(&header->label, 12, FONT_WEIGHT_BOLD);
			header->label.text_color = (SDL_Color){110, 115, 130, 255};
			header->label.base.padding = (EdgeInset){8, 6, 12, 12};
			header->label.base.background_color = (SDL_Color){217, 228, 244, 255}; // 与窗口的背景相同，盖住下面的行
		}
		SDL_snprintf(header->text, sizeof header->text, "第 %d 组", id / 10 + 1);
		return &header->label.base;
	}
	View *view = table_view_dequeue(table, "row");
	TableRow *row = view ? TO_VIEW(view, TableRow) : create_table_row(demo);
	if (!row) return NULL;
	static char *const details[] = {
		"一行说明", "行高由内容决定 automatic height",
		"这一段文字比较长，会自动换行，所以这一行也更高。窗口变窄之后，行高会跟着重新计算。",
		"滚动时重复使用滚出去的行，往上滚动时看到的内容不会跳动。"
	};
	if (id < TABLE_COUNT) SDL_snprintf(row->title_text, sizeof row->title_text, "编号 %d", id);
	else SDL_snprintf(row->title_text, sizeof row->title_text, "新插入 %d", id - TABLE_COUNT + 1);
	row->detail.text = details[id * 7 % 11 % (int)SDL_arraysize(details)];
	row->star.label.text = demo->starred[id] ? "已收藏 ★" : "收藏";
	return &row->base;
}

static void SDLCALL select_table_row(TableView *table, int row) {
	(void)row;
	update_heading(table->userdata);
}

static void destroy_table(TableDemo *demo) {
	if (!demo) return;
	SDL_free(demo->ids);
	SDL_free(demo->starred);
	SDL_free(demo);
}

static TableDemo *create_table(View *root, bool *layout_dirty) {
	TableDemo *demo = SDL_calloc(1, sizeof *demo);
	if (!demo) return NULL;
	demo->count = TABLE_COUNT;
	demo->capacity = TABLE_COUNT + 10000;
	demo->ids = SDL_malloc((size_t)demo->capacity * sizeof *demo->ids);
	demo->starred = SDL_calloc((size_t)demo->capacity, sizeof *demo->starred);
	if (!demo->ids || !demo->starred) {
		destroy_table(demo);
		return NULL;
	}
	for (int i = 0; i < TABLE_COUNT; i++) demo->ids[i] = i;
	demo->layout_dirty = layout_dirty;
	root->axis = AXIS_VERTICAL;
	root->padding = (EdgeInset){.top = 16};
	root->spacing = 12;
	root->alignment_x = root->alignment_y = 0;
	view_init(&demo->top);
	demo->top.axis = AXIS_HORIZONTAL;
	demo->top.spacing = 8;
	demo->top.alignment_y = 0.5f;
	demo->top.padding = (EdgeInset){0, 0, 20, 20};
	demo->top.sizing_rule_horizontal = SIZING_RULE_GROW;
	view_add_subview(root, &demo->top);
	label_init(&demo->heading, demo->heading_text);
	label_set_font(&demo->heading, 20, FONT_WEIGHT_BOLD);
	demo->heading.base.sizing_rule_horizontal = SIZING_RULE_GROW;
	view_add_subview(&demo->top, &demo->heading.base);
	button_init(&demo->insert, "插入");
	button_init(&demo->remove, "删除");
	demo->insert.on_click = insert_row;
	demo->remove.on_click = remove_row;
	demo->insert.userdata = demo->remove.userdata = demo;
	view_add_subview(&demo->top, &demo->insert.base);
	view_add_subview(&demo->top, &demo->remove.base);
	table_view_init(&demo->table);
	demo->table.row_count = get_table_count;
	demo->table.row_height = TABLE_AUTOMATIC_HEIGHT;
	demo->table.estimated_row_height = 58;
	demo->table.cell_for_row = get_table_cell;
	demo->table.is_header = is_table_header;
	demo->table.allows_multiple_selection = true;
	demo->table.on_select = select_table_row;
	demo->table.userdata = demo;
	demo->table.base.padding = (EdgeInset){.bottom = 12, .left = 8, .right = 8};
	view_add_subview(root, &demo->table.base);
	update_heading(demo);
	return demo;
}

// 矢量图标、进度环、折线图、流动的虚线，以及换颜色的图片。“播放”重新画一遍，“颜色”改变全部颜色。
enum { SHAPE_ICONS = 6, SHAPE_IMAGES = 2 };
static SDL_Surface *create_picture(int index);

typedef struct ShapeDemo {
	View column, buttons, icons, charts, ring_box;
	Button play, recolor;
	Shape icon_shapes[SHAPE_ICONS], track, ring, area, line, dashes;
	Path *icon_paths[SHAPE_ICONS], *circle, *area_path, *line_path, *border;
	Image images[SHAPE_IMAGES];
	Label hint;
	int color;
	bool *layout_dirty;
} ShapeDemo;

static const SDL_Color shape_colors[] = {{0, 122, 255, 255}, {255, 45, 85, 255}, {52, 199, 89, 255}};

// 每种颜色对应的渐变，依次为爱心、进度环，以及折线图下面从上到下逐渐透明的区域。
static const Gradient shape_gradients[][3] = {
	{
		{.end = {1, 1}, .stop_count = 2, .stops = {{.color = {90, 200, 250, 255}}, {.color = {0, 80, 255, 255}}}},
		{.start = {0, 1}, .end = {1, 0}, .stop_count = 2, .stops = {{.color = {175, 82, 222, 255}}, {.color = {0, 122, 255, 255}}}},
		{.end = {0, 1}, .stop_count = 2, .stops = {{.color = {0, 122, 255, 150}}, {.color = {0, 122, 255, 0}}}}
	}, {
		{.type = GRADIENT_RADIAL, .start = {0.35f, 0.3f}, .end = {1, 1}, .stop_count = 2, .stops = {{.color = {255, 170, 190, 255}}, {.color = {255, 20, 70, 255}}}},
		{.start = {0, 1}, .end = {1, 0}, .stop_count = 3, .stops = {{.color = {255, 204, 0, 255}}, {.color = {255, 120, 50, 255}}, {.color = {255, 45, 85, 255}}}},
		{.end = {0, 1}, .stop_count = 2, .stops = {{.color = {255, 45, 85, 150}}, {.color = {255, 45, 85, 0}}}}
	}, {
		{.end = {0, 1}, .stop_count = 2, .stops = {{.color = {170, 235, 90, 255}}, {.color = {20, 160, 90, 255}}}},
		{.start = {0, 1}, .end = {1, 0}, .stop_count = 2, .stops = {{.color = {0, 199, 190, 255}}, {.color = {52, 199, 89, 255}}}},
		{.end = {0, 1}, .stop_count = 2, .stops = {{.color = {52, 199, 89, 150}}, {.color = {52, 199, 89, 0}}}}
	}
};

static void set_shape_colors(ShapeDemo *demo) {
	SDL_Color color = shape_colors[demo->color], light = {color.r, color.g, color.b, 40};
	for (int i = 0; i < SHAPE_ICONS; i++) demo->icon_shapes[i].stroke_color = color;
	const Gradient *gradients = shape_gradients[demo->color];
	demo->icon_shapes[0].stroke_color.a = 0;
	demo->icon_shapes[0].fill_gradient = &gradients[0]; // 爱心为实心
	demo->ring.stroke_gradient = &gradients[1];
	demo->area.fill_gradient = &gradients[2];
	for (int i = 0; i < SHAPE_IMAGES; i++) demo->images[i].tint_color = color;
	demo->line.stroke_color = demo->dashes.stroke_color = color;
	demo->track.stroke_color = light;
}

static void SDLCALL recolor_shapes(Button *button) {
	ShapeDemo *demo = button->userdata;
	animation_begin(&button->base, ANIMATION_EASE_IN_OUT(0.5f));
	demo->color = (demo->color + 1) % (int)SDL_arraysize(shape_colors);
	set_shape_colors(demo);
	animation_end();
}

// 先直接回到起点，再带动画画到终点。
static void SDLCALL play_shapes(Button *button) {
	ShapeDemo *demo = button->userdata;
	Shape *drawn[] = {&demo->line, &demo->icon_shapes[1], &demo->icon_shapes[2], &demo->icon_shapes[3], &demo->icon_shapes[4], &demo->icon_shapes[5]};
	animation_begin(&button->base, ANIMATION_NONE);
	for (size_t i = 0; i < SDL_arraysize(drawn); i++) drawn[i]->stroke.trim_end = 0;
	demo->ring.stroke.trim_end = 0;
	demo->area.base.opacity = 0;
	animation_end();
	animation_begin(&button->base, ANIMATION_EASE_IN_OUT(1.2f));
	for (size_t i = 0; i < SDL_arraysize(drawn); i++) drawn[i]->stroke.trim_end = 1;
	demo->ring.stroke.trim_end = 0.72f;
	demo->area.base.opacity = 1;
	animation_end();
}

static void init_fixed_shape(Shape *shape, Path *path, float width, float height) {
	shape_init(shape, path);
	shape->base.sizing_rule_horizontal = shape->base.sizing_rule_vertical = SIZING_RULE_FIXED;
	shape->base.width = width;
	shape->base.height = height;
	shape->fill_color.a = 0;
}

static void destroy_shapes(ShapeDemo *demo) {
	if (!demo) return;
	for (int i = 0; i < SHAPE_ICONS; i++) path_destroy(demo->icon_paths[i]);
	path_destroy(demo->circle);
	path_destroy(demo->area_path);
	path_destroy(demo->line_path);
	path_destroy(demo->border);
	SDL_free(demo);
}

static ShapeDemo *create_shapes(View *root, bool *layout_dirty) {
	ShapeDemo *demo = SDL_calloc(1, sizeof *demo);
	if (!demo) return NULL;
	demo->layout_dirty = layout_dirty;
	static const char *const icons[SHAPE_ICONS] = {
		"M12 21C5 15 2 12 2 8a5 5 0 0 1 10-2 5 5 0 0 1 10 2c0 4-3 7-10 13z",                     // 爱心
		"M4 12l6 6L20 6",                                                                          // 对勾
		"M11 3a8 8 0 1 0 0 16 8 8 0 0 0 0-16zM21 21l-4.3-4.3",                                     // 搜索
		"M3 11l9-8 9 8v10h-6v-7H9v7H3z",                                                           // 主页
		"M18 8a6 6 0 0 0-12 0c0 7-3 9-3 9h18s-3-2-3-9M13.7 21a2 2 0 0 1-3.4 0",                    // 铃铛
		"M12 2l3 6.5 7 .8-5.200 4.800 1.400 7L12 17.600 5.800 21.100l1.400-7L2 9.300l7-.8z"       // 星星
	};
	root->padding = (EdgeInset){24, 24, 24, 24};
	root->alignment_x = root->alignment_y = 0;
	view_init(&demo->column);
	demo->column.spacing = 22;
	demo->column.sizing_rule_horizontal = SIZING_RULE_GROW;
	view_add_subview(root, &demo->column);
	view_init(&demo->buttons);
	demo->buttons.axis = AXIS_HORIZONTAL;
	demo->buttons.spacing = 8;
	view_add_subview(&demo->column, &demo->buttons);
	button_init(&demo->play, "播放");
	button_init(&demo->recolor, "颜色");
	demo->play.on_click = play_shapes;
	demo->recolor.on_click = recolor_shapes;
	demo->play.userdata = demo->recolor.userdata = demo;
	view_add_subview(&demo->buttons, &demo->play.base);
	view_add_subview(&demo->buttons, &demo->recolor.base);

	view_init(&demo->icons);
	demo->icons.axis = AXIS_HORIZONTAL;
	demo->icons.spacing = 16;
	view_add_subview(&demo->column, &demo->icons);
	for (int i = 0; i < SHAPE_ICONS; i++) {
		demo->icon_paths[i] = path_create_svg(icons[i]);
		Shape *icon = &demo->icon_shapes[i];
		init_fixed_shape(icon, demo->icon_paths[i], 36, 36);
		icon->view_box = (SDL_FRect){0, 0, 24, 24};
		icon->stroke = (StrokeStyle){.width = 2, .cap = LINE_CAP_ROUND, .join = LINE_JOIN_ROUND, .trim_end = 1};
		view_add_subview(&demo->icons, &icon->base);
	}
	for (int i = 0; i < SHAPE_IMAGES; i++) {
		Image *image = &demo->images[i];
		image_init(image, NULL);
		image->surface = create_picture(1);
		image->tinted = i == 0; // 第二张为原来的颜色
		image->base.sizing_rule_horizontal = image->base.sizing_rule_vertical = SIZING_RULE_FIXED;
		image->base.width = image->base.height = 36;
		view_add_subview(&demo->icons, &image->base);
	}

	view_init(&demo->charts);
	demo->charts.axis = AXIS_HORIZONTAL;
	demo->charts.spacing = 28;
	demo->charts.alignment_y = 0.5f;
	view_add_subview(&demo->column, &demo->charts);
	// 进度环从最上面开始。
	demo->circle = path_create();
	path_add_arc(demo->circle, 55, 55, 47, -90, 360);
	view_init(&demo->ring_box);
	demo->ring_box.sizing_rule_horizontal = demo->ring_box.sizing_rule_vertical = SIZING_RULE_FIXED;
	demo->ring_box.width = demo->ring_box.height = 110;
	demo->ring_box.alignment_x = demo->ring_box.alignment_y = 0.5f;
	view_add_subview(&demo->charts, &demo->ring_box);
	init_fixed_shape(&demo->track, demo->circle, 110, 110);
	demo->track.stroke.width = 12;
	view_add_subview(&demo->ring_box, &demo->track.base);
	init_fixed_shape(&demo->ring, demo->circle, 110, 110);
	demo->ring.stroke = (StrokeStyle){.width = 12, .cap = LINE_CAP_ROUND, .trim_end = 0.72f};
	view_add_subview(&demo->track.base, &demo->ring.base);

	// 折线图：同一组数据画成曲线和下面的区域。
	static const float values[] = {30, 52, 41, 66, 58, 84, 73, 96};
	demo->line_path = path_create();
	demo->area_path = path_create();
	const float step = 36, height = 110;
	path_move_to(demo->area_path, 0, height);
	for (int i = 0; i < (int)SDL_arraysize(values); i++) {
		float x = (float)i * step, y = height - values[i], middle = x - step / 2, before = i ? height - values[i - 1] : 0;
		if (i) path_curve_to(demo->line_path, middle, before, middle, y, x, y);
		else path_move_to(demo->line_path, x, y);
		if (i) path_curve_to(demo->area_path, middle, before, middle, y, x, y);
		else path_line_to(demo->area_path, x, y);
	}
	path_line_to(demo->area_path, step * 7, height);
	path_close(demo->area_path);
	init_fixed_shape(&demo->area, demo->area_path, step * 7, height);
	init_fixed_shape(&demo->line, demo->line_path, step * 7, height);
	demo->line.stroke = (StrokeStyle){.width = 3, .cap = LINE_CAP_ROUND, .join = LINE_JOIN_ROUND, .trim_end = 1};
	view_add_subview(&demo->charts, &demo->area.base);
	view_add_subview(&demo->area.base, &demo->line.base);

	// 虚线一直流动。
	demo->border = path_create();
	path_add_rect(demo->border, (SDL_FRect){1, 1, 390, 46}, 14);
	init_fixed_shape(&demo->dashes, demo->border, 392, 48);
	demo->dashes.stroke = (StrokeStyle){.width = 2, .cap = LINE_CAP_ROUND, .dash = 7, .gap = 7, .trim_end = 1};
	demo->dashes.base.alignment_x = demo->dashes.base.alignment_y = 0.5f;
	view_add_subview(&demo->column, &demo->dashes.base);
	label_init(&demo->hint, "把文件拖到这里");
	label_set_font(&demo->hint, 13, FONT_WEIGHT_REGULAR);
	view_add_subview(&demo->dashes.base, &demo->hint.base);
	set_shape_colors(demo);
	Animation flow = ANIMATION_LINEAR(0.8f);
	flow.repeat_count = ANIMATION_FOREVER;
	animation_begin(&demo->dashes.base, flow);
	demo->dashes.stroke.dash_phase = -14;
	animation_end();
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

// 富文本：各种样式、段落、图片、链接，以及文字中间的视图。
typedef struct TextDemo {
	View column;
	AttributedLabel styled, markdown, form;
	AttributedText *styled_text, *markdown_text, *form_text;
	TextField name;
	Button counter;
	int clicks;
	char counter_title[32];
	bool *layout_dirty;
} TextDemo;

// 点击链接后在末尾显示地址，不打开浏览器。
static void SDLCALL show_link(AttributedLabel *label, const char *link) {
	TextDemo *demo = label->userdata;
	attributed_text_append(demo->markdown_text, "\n点击了 ", (TextStyle){0});
	attributed_text_append(demo->markdown_text, link, (TextStyle){TEXT_MONOSPACED, .monospaced = true});
	*demo->layout_dirty = true;
}

// 按钮随文字变宽，后面的内容跟着移动。
static void SDLCALL count_click(Button *button) {
	TextDemo *demo = button->userdata;
	SDL_snprintf(demo->counter_title, sizeof demo->counter_title, "点了 %d 次", ++demo->clicks);
	*demo->layout_dirty = true;
}

static void SDLCALL remove_tag(AttributedLabel *label, const TextAttachment *attachment, TextRange range) {
	TextDemo *demo = attachment->userdata;
	attributed_text_remove(label->text, range);
	view_destroy(attachment->view);
	*demo->layout_dirty = true;
}

static void add_tag(TextDemo *demo, char *title, SDL_Color color) {
	View *tag = view_create();
	Label *label = label_create(title);
	if (!tag || !label) {
		view_destroy(tag);
		view_destroy(label ? &label->base : NULL);
		return;
	}
	tag->padding = (EdgeInset){2, 2, 8, 8};
	tag->corner_radius = (CornerRadii){9, 9, 9, 9};
	tag->background_color = color;
	label_set_font(label, 12, FONT_WEIGHT_REGULAR);
	label->text_color = (SDL_Color){255, 255, 255, 255};
	view_add_subview(tag, &label->base);
	attributed_text_append_attachment(demo->form_text, (TextAttachment){
		.view = tag, .alignment = TEXT_ATTACHMENT_CENTER, .on_click = remove_tag, .userdata = demo
	}, (TextStyle){0});
	attributed_text_append(demo->form_text, " ", (TextStyle){0});
}

static bool create_attachments(TextDemo *demo) {
	AttributedText *text = demo->form_text = attributed_text_create_markdown("文字中间可以放**任意视图**：我叫 {name}，{button} 点标签可以删除：");
	if (!text || !text_field_init(&demo->name, "")) return false;
	demo->name.placeholder = "名字";
	demo->name.base.sizing_rule_horizontal = SIZING_RULE_FIXED;
	demo->name.base.width = 100;
	SDL_strlcpy(demo->counter_title, "点我", sizeof demo->counter_title);
	button_init(&demo->counter, demo->counter_title);
	demo->counter.on_click = count_click;
	demo->counter.userdata = demo;
	attributed_text_replace_with_attachment(text, attributed_text_find(text, "{name}"), (TextAttachment){
		.view = &demo->name.base, .alignment = TEXT_ATTACHMENT_CENTER
	});
	attributed_text_replace_with_attachment(text, attributed_text_find(text, "{button}"), (TextAttachment){
		.view = &demo->counter.base, .alignment = TEXT_ATTACHMENT_CENTER
	});
	add_tag(demo, "设计 ×", (SDL_Color){52, 199, 89, 255});
	add_tag(demo, "开发 ×", (SDL_Color){0, 122, 255, 255});
	add_tag(demo, "测试 ×", (SDL_Color){255, 149, 0, 255});
	attributed_text_set_paragraph(text, TEXT_RANGE_ALL, (ParagraphStyle){.line_spacing = 6});
	attributed_label_init(&demo->form, text);
	attributed_label_set_font(&demo->form, 14, FONT_WEIGHT_REGULAR);
	view_add_subview(&demo->column, &demo->form.base);
	return true;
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
	attributed_text_append_attachment(text, (TextAttachment){
		.image = surface, .width = 20, .height = 20, .alignment = TEXT_ATTACHMENT_CENTER
	}, (TextStyle){0});
	SDL_DestroySurface(surface);
	attributed_text_append(text, "\n这一段靠右 😀", (TextStyle){0});
	attributed_text_set_paragraph(text, attributed_text_find(text, "靠右"), (ParagraphStyle){.alignment = TEXT_ALIGN_RIGHT});
	attributed_label_init(&demo->styled, text);
	demo->styled.base.sizing_rule_horizontal = SIZING_RULE_GROW;
	view_add_subview(&demo->column, &demo->styled.base);

	demo->markdown_text = attributed_text_create_markdown(
		"Markdown：**粗体**、*italic*、~~删除线~~、`code` 和 [可以点击的链接](https://www.libsdl.org)。"
		"这一段首行缩进两个字，超出宽度后自动换行 **bold wraps too**。"
	);
	attributed_text_set_paragraph(demo->markdown_text, TEXT_RANGE_ALL, (ParagraphStyle){.first_line_indent = 28, .line_spacing = 4});
	attributed_label_init(&demo->markdown, demo->markdown_text);
	attributed_label_set_font(&demo->markdown, 14, FONT_WEIGHT_REGULAR);
	demo->markdown.on_link = show_link;
	demo->markdown.userdata = demo;
	view_add_subview(&demo->column, &demo->markdown.base);
	create_attachments(demo);
	return demo;
}

static void destroy_text(TextDemo *demo) {
	if (!demo) return;
	attributed_text_destroy(demo->styled_text);
	attributed_text_destroy(demo->markdown_text);
	attributed_text_destroy(demo->form_text);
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
	TableDemo *table = NULL;
	ShapeDemo *shapes = NULL;
	FormDemo *form = NULL;
	TextDemo *text = NULL;
	AnimationDemo *animation = NULL;
	View root = {0}, card = {0}, header = {0}, footer = {0};
	if (!window || !r || !font_manager_init() || !renderer_init(r, window)) goto done;

	// Root → Card → Button。两个不透明的父节点都应能看到子节点的阴影。
	// Windows 和 X11 的窗口大小以物理像素为单位，按系统的缩放比例放大。
	float unit = view_get_window_unit(window);
	int height = mode == DEMO_ANIMATION || mode == DEMO_TEXT || mode == DEMO_TABLE || mode == DEMO_SHAPE ? 400 : 300;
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
	} else if (mode == DEMO_TABLE) {
		table = create_table(&root, &layout_dirty);
		if (!table) goto done;
	} else if (mode == DEMO_SHAPE) {
		shapes = create_shapes(&root, &layout_dirty);
		if (!shapes) goto done;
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
	destroy_table(table);
	destroy_shapes(shapes);
	SDL_free(form);
	destroy_text(text);
	SDL_free(animation);
	font_manager_deinit();
	if (window) SDL_DestroyWindow(window);
	SDL_Quit();
	return result;
}
