#include "ColorPaletteView.h"
#include "ColorNames.h"
#include "Foundation/utils.h"
#include <stdlib.h>

// 以下从 macOS 27 的 NSColorPickerPageableNameList 的视图中读取。
#define WIDTH 226.0f
#define HEIGHT 243.0f
#define ROW_GAP 10.0f
#define LIST_RADIUS 6.0f
#define LIST_PADDING 10.0f
#define ROW_HEIGHT 20.0f
#define SWATCH_X 18.0f
#define SWATCH_SIZE 18.0f
#define TEXT_X 44.0f
#define FONT_SIZE 13.0f

enum { WEB_COUNT = 216 };

typedef struct ColorPalette {
	char *name;
	char **names;
	SDL_Color *colors;
	int count;
} ColorPalette;

typedef struct ColorRow {
	View base;
	Label label;
	SDL_Color color;
} ColorRow;

static ColorPaletteView *find_owner(const View *view);

static const ColorPalette *get_shown(const ColorPaletteView *view) {
	return &view->palettes[view->shown_palette];
}

// MARK: ---列表---
static bool SDLCALL draw_row(const View *view, ViewDrawContext *ctx) {
	const View swatch = {
		.x = view->x + SWATCH_X, .y = view->y + (view->height - SWATCH_SIZE) / 2, .width = SWATCH_SIZE, .height = SWATCH_SIZE, .opacity = 1, .corner_radius = {3, 3, 3, 3},
		.background = background_color(((const ColorRow *)(const void *)view)->color), .border = {.width = 1, .color = color_create_dynamic((SDL_Color){0, 0, 0, 48}, (SDL_Color){255, 255, 255, 48})}
	};
	return view_draw_background(&swatch, ctx);
}

static bool SDLCALL layout_row(View *view, LayoutStep step) {
	View *label = &((ColorRow *)(void *)view)->label.base;
	if (step == LAYOUT_POSITION) view_layout_in(label, (SDL_FRect){view->x + TEXT_X, view->y + (view->height - label->height) / 2, SDL_max(view->width - TEXT_X, 0), label->height});
	return true;
}

static void SDLCALL deinit_row(View *view) {
	label_deinit(&((ColorRow *)(void *)view)->label);
}

static View *create_row(void) {
	static const ViewClass row_class = {.layout_subviews = layout_row, .draw_content = draw_row, .deinit = deinit_row};
	ColorRow *row = calloc(1, sizeof *row);
	if (!row) return NULL;
	view_init(&row->base);
	row->base.view_class = &row_class;
	label_init(&row->label, "");
	label_set_font(&row->label, FONT_SIZE, FONT_WEIGHT_REGULAR);
	row->label.text_color = COLOR_LABEL;
	row->label.max_lines = 1;
	view_add_subview(&row->base, &row->label.base);
	view_manage_allocation(&row->base);
	return &row->base;
}

static int SDLCALL get_row_count(TableView *table) {
	return find_owner(&table->base)->row_count;
}

static View *SDLCALL get_row(TableView *table, int index) {
	const ColorPaletteView *view = find_owner(&table->base);
	const ColorPalette *palette = get_shown(view);
	View *cell = table_view_dequeue(table, "color");
	if (!cell) cell = create_row();
	if (!cell) return NULL;
	ColorRow *row = (ColorRow *)(void *)cell;
	row->color = palette->colors[view->rows[index]];
	label_set_text(&row->label, palette->names[view->rows[index]]);
	return cell;
}

static void SDLCALL select_row(TableView *table, int index) {
	ColorPaletteView *view = find_owner(&table->base);
	if (index >= 0 && index < view->row_count && view->on_select) view->on_select(view, get_shown(view)->colors[view->rows[index]]);
}

// 名称中有搜索的文字，不区分大小写。
static void update_rows(ColorPaletteView *view) {
	const ColorPalette *palette = get_shown(view);
	const char *text = view->search->field.text;
	int *rows = SDL_realloc(view->rows, (size_t)SDL_max(palette->count, 1) * sizeof *rows);
	if (rows) view->rows = rows;
	view->row_count = 0;
	for (int i = 0; rows && i < palette->count; i++) if (!*text || SDL_strcasestr(palette->names[i], text)) rows[view->row_count++] = i;
	table_view_select(view->table, -1);
	table_view_reload(view->table);
	view_set_needs_display(&view->base);
}

static void SDLCALL search_colors(SearchField *search) {
	update_rows(find_owner(&search->base));
}

static void SDLCALL change_palette(PopUpButton *button) {
	color_palette_view_select_palette(find_owner(&button->base), pop_up_button_get_selected_index(button));
}

void color_palette_view_select_palette(ColorPaletteView *view, int index) {
	if (index < 0 || index >= view->palette_count) return;
	view->shown_palette = index;
	pop_up_button_select_index(view->groups, index);
	update_rows(view);
	scroll_view_scroll_to(&view->table->scroll, 0, 0);
}

void color_palette_view_set_color(ColorPaletteView *view, SDL_Color color) {
	const ColorPalette *palette = get_shown(view);
	int found = -1;
	for (int i = 0; i < view->row_count && found < 0; i++) {
		const SDL_Color *other = &palette->colors[view->rows[i]];
		if (other->r == color.r && other->g == color.g && other->b == color.b) found = i;
	}
	if (found == view->table->selected_row) return;
	table_view_select(view->table, found);
	view_set_needs_display(&view->base);
}

// MARK: ---颜色---
bool color_palette_view_add_palette(ColorPaletteView *view, const char *name, const char *const *names, const SDL_Color *colors, int count) {
	ColorPalette *grown = SDL_realloc(view->palettes, (size_t)(view->palette_count + 1) * sizeof *grown);
	if (!grown) return false;
	view->palettes = grown;
	ColorPalette *palette = &grown[view->palette_count++];
	*palette = (ColorPalette){.name = SDL_strdup(name), .names = SDL_calloc((size_t)SDL_max(count, 1), sizeof *palette->names), .colors = SDL_malloc((size_t)SDL_max(count, 1) * sizeof *palette->colors), .count = count};
	bool ok = palette->name && palette->names && palette->colors;
	for (int i = 0; ok && i < count; i++) {
		palette->colors[i] = colors[i];
		palette->names[i] = SDL_strdup(names[i]);
		ok = palette->names[i];
	}
	if (!ok) {
		palette->count = 0;
		return false;
	}
	pop_up_button_add_item(view->groups, name);
	return true;
}

static bool add_named(ColorPaletteView *view, const char *name, const NamedColor *named, int count) {
	const char *names[PENCIL_COUNT];
	SDL_Color colors[PENCIL_COUNT];
	for (int i = 0; i < count; i++) {
		names[i] = named_color_get_name(&named[i]);
		colors[i] = named_color_get_color(&named[i]);
	}
	return color_palette_view_add_palette(view, name, names, colors, count);
}

// 红、绿、蓝各有 6 种，从白到黑。
static bool add_web_colors(ColorPaletteView *view, const char *name) {
	static char texts[WEB_COUNT][8];
	const char *names[WEB_COUNT];
	SDL_Color colors[WEB_COUNT];
	for (int i = 0; i < WEB_COUNT; i++) {
		colors[i] = (SDL_Color){(Uint8)(255 - i / 36 * 51), (Uint8)(255 - i / 6 % 6 * 51), (Uint8)(255 - i % 6 * 51), 255};
		SDL_snprintf(texts[i], sizeof texts[i], "%02X%02X%02X", colors[i].r, colors[i].g, colors[i].b);
		names[i] = texts[i];
	}
	return color_palette_view_add_palette(view, name, names, colors, WEB_COUNT);
}

// MARK: ---布局---
static Size SDLCALL fitting_size(View *view, float width, float height) {
	(void)view, (void)width, (void)height;
	return (Size){WIDTH, HEIGHT};
}

static bool SDLCALL layout_subviews(View *view, LayoutStep step) {
	ColorPaletteView *palettes = TO_VIEW(view, ColorPaletteView);
	if (step != LAYOUT_POSITION) return true;
	View *const views[] = {&palettes->groups->base, &palettes->search->base};
	float y = view->y;
	for (int i = 0; i < 2; i++) {
		view_layout_in(views[i], (SDL_FRect){view->x, y, view->width, views[i]->height});
		y += views[i]->height + ROW_GAP;
	}
	view_layout_in(&palettes->table->base, (SDL_FRect){view->x, y, view->width, SDL_max(view->y + view->height - y, 0)});
	return true;
}

static void SDLCALL deinit_view(View *view) {
	ColorPaletteView *palettes = TO_VIEW(view, ColorPaletteView);
	for (int i = 0; i < palettes->palette_count; i++) {
		ColorPalette *palette = &palettes->palettes[i];
		for (int k = 0; palette->names && k < palette->count; k++) SDL_free(palette->names[k]);
		SDL_free(palette->name);
		SDL_free(palette->names);
		SDL_free(palette->colors);
	}
	SDL_free(palettes->palettes);
	SDL_free(palettes->rows);
	palettes->palettes = NULL;
	palettes->rows = NULL;
	palettes->palette_count = palettes->row_count = 0;
}

static const ViewClass palette_class = {.fitting_size = fitting_size, .layout_subviews = layout_subviews, .deinit = deinit_view};

static ColorPaletteView *find_owner(const View *view) {
	while (view->view_class != &palette_class) view = view->parent;
	return TO_VIEW(view, ColorPaletteView);
}

ColorPaletteView *color_palette_view_create(void) {
	ColorPaletteView *view = calloc(1, sizeof *view);
	if (!view) return NULL;
	View *base = &view->base;
	view_init(base);
	base->view_class = &palette_class;
	view->groups = pop_up_button_create(false);
	view->search = search_field_create();
	view->table = table_view_create();
	View *const views[] = {pop_up_button_as_view(view->groups), search_field_as_view(view->search), table_view_as_view(view->table)};
	bool ok = true;
	for (int i = 0; i < 3; i++) {
		ok &= views[i] != NULL;
		if (!views[i]) continue;
		view_add_subview(base, views[i]);
		view_release(views[i]); // 由 base 持有
	}
	view_manage_allocation(base);
	const bool chinese = prefers_chinese();
	ok = ok && add_named(view, chinese ? "标准" : "Standard", standard_colors, STANDARD_COLOR_COUNT) && add_named(view, chinese ? "铅笔" : "Pencils", pencil_colors, PENCIL_COUNT) &&
		add_web_colors(view, chinese ? "网页安全色" : "Web Safe Colors");
	if (!ok) {
		view_release(base);
		return NULL;
	}
	view->groups->base.sizing_rule_horizontal = SIZING_RULE_GROW;
	view->groups->on_change = change_palette;
	view->search->sends_search_string_immediately = true;
	view->search->on_search = search_colors;
	TableView *table = view->table;
	table->row_count = get_row_count;
	table->cell_for_row = get_row;
	table->on_select = select_row;
	table->row_height = ROW_HEIGHT;
	table->base.padding = (EdgeInset){LIST_PADDING, LIST_PADDING, LIST_PADDING, LIST_PADDING};
	table->base.corner_radius = (CornerRadii){LIST_RADIUS, LIST_RADIUS, LIST_RADIUS, LIST_RADIUS};
	table->base.border = (Border){.width = 1, .color = COLOR_SEPARATOR};
	table_view_set_selected_style(table, COLOR_UNEMPHASIZED_SELECTION, 5);
	color_palette_view_select_palette(view, 0);
	return view;
}
