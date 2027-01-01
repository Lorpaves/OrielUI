#pragma once
#include "Controls/ColorFavoritesView.h"
#include "Controls/ColorImageView.h"
#include "Controls/ColorPaletteView.h"
#include "Controls/ColorPanel.h"
#include "Controls/ColorPencilView.h"
#include "Controls/ColorPicker.h"
#include "Controls/ColorWell.h"
#include "test_find_bar.h"

static struct { SDL_Color color; int count; } picked_color;

static void note_color(SDL_Color color) {
	picked_color.color = color;
	picked_color.count++;
}

static void SDLCALL pick_pencil(ColorPencilView *view, SDL_Color color) { (void)view, note_color(color); }
static void SDLCALL pick_palette(ColorPaletteView *view, SDL_Color color) { (void)view, note_color(color); }
static void SDLCALL pick_image(ColorImageView *view, SDL_Color color) { (void)view, note_color(color); }
static void SDLCALL pick_favorite(ColorFavoritesView *view, SDL_Color color) { (void)view, note_color(color); }
static void SDLCALL pick_any(ColorPicker *picker) { note_color(picker->color); }
static void SDLCALL pick_well(ColorWell *well) { note_color(well->color); }
static int favorite_changes;
static void SDLCALL note_favorites(ColorFavoritesView *view) { (void)view, favorite_changes++; }

static bool picked_is(Uint32 rgb, int count) {
	const SDL_Color *color = &picked_color.color;
	const bool same = ((Uint32)color->r << 16 | (Uint32)color->g << 8 | color->b) == rgb && picked_color.count == count;
	if (!same) fprintf(stderr, "  %02X%02X%02X，%d 次\n", color->r, color->g, color->b, picked_color.count);
	return same;
}

static void click_color(View *root, float x, float y) {
	press_times(root, x, y, 1);
	release_held(root, x, y);
}

static void hover_at(View *root, float x, float y) {
	view_handle_event(root, &(SDL_Event){.motion = {.type = SDL_EVENT_MOUSE_MOTION, .x = x, .y = y}});
	advance(root, 10);
}

static void test_color_pencils(void) {
	View root;
	init_box(&root, 300, 300);
	ColorPencilView *pencils = color_pencil_view_create();
	view_add_subview(&root, &pencils->base);
	view_release(&pencils->base);
	pencils->on_select = pick_pencil;
	SDL_zero(picked_color);
	view_layout(&root);
	const float x = pencils->base.x, y = pencils->base.y;
	assert(pencils->base.width == 226 && pencils->base.height == 243);
	// 指针移到上面时升高，并显示名称，离开之后放下。
	hover_at(&root, x + 28, y + 40);
	assert(pencils->hovered == 1 && *label_get_text(&pencils->name));
	for (int i = 0; i < 20; i++) advance(&root, 20);
	assert(is_close(pencils->raised[1], 1, 0.01f) && pencils->raised[0] == 0);
	hover_at(&root, x + 10, y + 230);
	for (int i = 0; i < 20; i++) advance(&root, 20);
	assert(pencils->hovered == 36 && pencils->raised[1] == 0 && picked_color.count == 0);
	// 前面的盖住后面的，按住滑动时连续选择。
	press_times(&root, x + 10, y + 230, 1);
	assert(picked_is(0xFF7E79, 1) && pencils->selected == 36);
	drag_held(&root, x + 220, y + 230);
	assert(picked_is(0xFF8AD8, 2));
	release_held(&root, x + 220, y + 230);
	send_key(&root, SDLK_UP, 0, false);
	assert(pencils->selected == 35 && picked_is(0xFF2F92, 3));
	send_key(&root, SDLK_RIGHT, 0, false);
	assert(pencils->selected == 35);
	send_key(&root, SDLK_LEFT, 0, false);
	assert(picked_is(0xFF40FF, 4));
	color_pencil_view_set_color(pencils, (SDL_Color){0, 0, 0, 255});
	assert(pencils->selected == 0 && picked_color.count == 4);
	color_pencil_view_set_color(pencils, (SDL_Color){1, 2, 3, 255});
	assert(pencils->selected == -1);
	view_destroy(&root);
	printf("PASS: %s\n", __func__);
}

static void test_color_palettes(void) {
	View root;
	init_box(&root, 300, 300);
	ColorPaletteView *palettes = color_palette_view_create();
	view_add_subview(&root, &palettes->base);
	view_release(&palettes->base);
	palettes->on_select = pick_palette;
	SDL_zero(picked_color);
	view_layout(&root);
	assert(palettes->palette_count == 3 && palettes->row_count == STANDARD_COLOR_COUNT && palettes->table->base.height > 150);
	const View *table = &palettes->table->base;
	click_color(&root, table->x + 60, table->y + 10 + 30); // 第二行
	assert(picked_is(0x0433FF, 1) && palettes->table->selected_row == 1);
	color_palette_view_set_color(palettes, (SDL_Color){255, 255, 255, 255});
	assert(palettes->table->selected_row == 10 && picked_color.count == 1);
	color_palette_view_select_palette(palettes, 2);
	assert(palettes->row_count == 216);
	view_become_first_responder(&palettes->search->base);
	type_text(&root, "ff00");
	assert(palettes->row_count > 0 && palettes->row_count < 30);
	static const char *const names[] = {"Brand", "Paper"};
	assert(color_palette_view_add_palette(palettes, "Mine", names, (const SDL_Color[]){{1, 2, 3, 255}, {4, 5, 6, 255}}, 2));
	color_palette_view_select_palette(palettes, 3);
	assert(palettes->row_count == 0); // 仍然在搜索
	text_field_set_text(&palettes->search->field, "pap");
	color_palette_view_select_palette(palettes, 3);
	view_layout(&root);
	click_color(&root, table->x + 60, table->y + 20);
	assert(picked_is(0x040506, 2));
	view_destroy(&root);
	printf("PASS: %s\n", __func__);
}

static void test_color_image(void) {
	View root;
	init_box(&root, 300, 300);
	ColorImageView *view = color_image_view_create();
	view_add_subview(&root, &view->base);
	view_release(&view->base);
	view->on_select = pick_image;
	SDL_zero(picked_color);
	view_layout(&root);
	const View *canvas = &view->canvas;
	assert(canvas->height == 209 && view->image_count == 1);
	const float x = canvas->x, y = canvas->y;
	click_color(&root, x + 113, y + 0.01f);
	assert(picked_is(0xFF0000, 1));
	click_color(&root, x + 113, y + 209 / 2.0f);
	assert(picked_is(0x00FFFF, 2));
	click_color(&root, x + 0.01f, y + 50);
	assert(picked_is(0xFFFFFF, 3));
	press_times(&root, x + 113, y + 20, 1);
	drag_held(&root, x + 400, y + 50); // 拖到外面时停在边缘
	assert(picked_is(0x000000, 5));
	release_held(&root, x + 400, y + 50);
	// 自己的图片，等比例居中。
	SDL_Surface *image = SDL_CreateSurface(4, 2, SDL_PIXELFORMAT_RGBA32);
	SDL_FillSurfaceRect(image, NULL, SDL_MapSurfaceRGBA(image, 10, 20, 30, 255));
	SDL_FillSurfaceRect(image, &(SDL_Rect){2, 0, 2, 2}, SDL_MapSurfaceRGBA(image, 40, 50, 60, 255));
	assert(color_image_view_add_image(view, "two", image) && view->shown_image == 1 && view->point.x < 0);
	SDL_DestroySurface(image);
	click_color(&root, x + 10, y + 104);
	assert(picked_is(0x0A141E, 6));
	click_color(&root, x + 200, y + 5); // 图片上面的空白，取最近的
	assert(picked_is(0x28323C, 7));
	assert(!color_image_view_add_image(view, "none", NULL));
	view_destroy(&root);
	printf("PASS: %s\n", __func__);
}

static void drag_color(View *root, SDL_FPoint from, SDL_FPoint to) {
	press_times(root, from.x, from.y, 1);
	drag_held(root, from.x + 5, from.y);
	drag_held(root, to.x, to.y);
	release_held(root, to.x, to.y);
	advance(root, 1000);
}

static void test_color_favorites(void) {
	View root;
	init_box(&root, 300, 200);
	root.axis = AXIS_VERTICAL;
	root.spacing = 10;
	ColorWell *well = color_well_create(COLOR_WELL_STYLE_MINIMAL), *other = color_well_create(COLOR_WELL_STYLE_MINIMAL);
	ColorFavoritesView *favorites = color_favorites_view_create();
	View *const views[] = {&well->base, &other->base, &favorites->base};
	for (int i = 0; i < 3; i++) view_add_subview(&root, views[i]), view_release(views[i]);
	favorites->on_select = pick_favorite;
	favorites->on_change = note_favorites;
	other->on_change = pick_well;
	favorite_changes = 0;
	SDL_zero(picked_color);
	color_well_set_color(well, (SDL_Color){10, 20, 30, 255});
	view_layout(&root);
	#define CELL(index) ((SDL_FPoint){favorites->base.x + (float)((index) % 10) * 19 + 8, favorites->base.y + (float)((index) / 10) * 19 + 8})
	const SDL_FPoint source = {well->base.x + 20, well->base.y + 10}, target = {other->base.x + 20, other->base.y + 10};
	assert(favorites->base.width == 188 && favorites->base.height == 74);
	// 从颜色井拖进格子，没有弹出色板。
	drag_color(&root, source, CELL(3));
	assert(favorites->colors[3].g == 20 && favorite_changes == 1 && !well->popover && favorites->target == -1);
	click_color(&root, CELL(3).x, CELL(3).y);
	assert(picked_is(0x0A141E, 1) && favorites->selected == 3);
	click_color(&root, CELL(4).x, CELL(4).y); // 空的没有反应
	assert(picked_color.count == 1);
	// 拖到另一格为移动，按住 Option 为复制，放在原来的一格不变。
	drag_color(&root, CELL(3), CELL(25));
	assert(!favorites->colors[3].a && favorites->colors[25].g == 20 && favorite_changes == 2);
#ifdef SDL_PLATFORM_APPLE
	SDL_SetModState(SDL_KMOD_LALT);
#else
	SDL_SetModState(SDL_KMOD_LCTRL);
#endif
	drag_color(&root, CELL(25), CELL(0));
	SDL_SetModState(SDL_KMOD_NONE);
	assert(favorites->colors[25].a && favorites->colors[0].a);
	drag_color(&root, CELL(0), CELL(0));
	assert(favorites->colors[0].g == 20);
	// 拖到颜色井，自己不能放到自己上。
	drag_color(&root, CELL(0), target);
	assert(other->color.g == 20 && favorites->colors[0].a && picked_color.count == 2);
	drag_color(&root, source, source);
	assert(well->color.g == 20);
	color_well_set_enabled(other, false);
	color_well_set_color(well, (SDL_Color){1, 2, 3, 255});
	drag_color(&root, source, target);
	assert(other->color.g == 20);
	// 删除键去掉选中的一格。
	click_color(&root, CELL(25).x, CELL(25).y);
	send_key(&root, SDLK_BACKSPACE, 0, false);
	assert(!favorites->colors[25].a);
	#undef CELL
	view_destroy(&root);
	printf("PASS: %s\n", __func__);
}

static void test_color_picker_modes(void) {
	View root;
	init_box(&root, 300, 400);
	ColorPicker *picker = color_picker_create();
	view_add_subview(&root, &picker->base);
	view_release(&picker->base);
	picker->on_change = pick_any;
	SDL_zero(picked_color);
	view_layout(&root);
	const float height = picker->base.height;
	assert(!picker->pencils && !picker->palettes && !picker->images);
	for (int mode = COLOR_PICKER_MODE_COUNT - 1; mode >= 0; mode--) { // 几页一样高
		color_picker_set_mode(picker, (ColorPickerMode)mode);
		view_layout(&root);
		assert(picker->base.height == height && picker->modes.selected_segment == mode);
	}
	color_picker_set_color(picker, (SDL_Color){0, 0x96, 0xFF, 255});
	assert(picker->pencils->selected == 31 && picked_color.count == 0);
	// 在铅笔中选择，其他页跟着改变，保留不透明度。
	color_picker_set_shows_alpha(picker, true);
	color_picker_set_color(picker, (SDL_Color){0, 0x96, 0xFF, 100});
	color_picker_set_mode(picker, COLOR_PICKER_PENCILS);
	view_layout(&root);
	click_color(&root, picker->pencils->base.x + 10, picker->pencils->base.y + 40);
	assert(picked_is(0x000000, 1) && picker->color.a == 100);
	color_picker_set_mode(picker, COLOR_PICKER_PALETTES);
	assert(picker->palettes->table->selected_row == 0);
	assert(color_picker_get_palette_view(picker) == picker->palettes && color_picker_get_image_view(picker) == picker->images);
	// 变大时几页一起变大，不能比默认的小。
	root.width = 400;
	root.height = 600;
	color_picker_set_page_size(picker, 360, 433);
	view_layout(&root);
	assert(picker->base.width == 360 && picker->pages.height == 433 && picker->wheel.width == 360 && picker->tracks[0].base.width == 360);
	for (int mode = COLOR_PICKER_PALETTES; mode < COLOR_PICKER_MODE_COUNT; mode++) {
		color_picker_set_mode(picker, (ColorPickerMode)mode);
		view_layout(&root);
		const View *const pages[] = {color_palette_view_as_view(picker->palettes), color_image_view_as_view(picker->images), color_pencil_view_as_view(picker->pencils)};
		assert(pages[mode - COLOR_PICKER_PALETTES]->width == 360 && pages[mode - COLOR_PICKER_PALETTES]->height == 433 && picker->pages.height == 433);
	}
	picked_color.count = 0;
	click_color(&root, picker->pencils->base.x + 355, picker->pencils->base.y + 425); // 最后一支
	assert(picker->pencils->selected == PENCIL_COUNT - 1 && picked_color.count == 1);
	color_picker_set_page_size(picker, 10, 10);
	assert(picker->base.width == 226 && picker->pages.min_height == 243 && picker->wheel.width == 191);
	view_destroy(&root);
	// 收藏按宽度增加列数，变窄之后放不下的往下排。
	init_box(&root, 322, 300);
	ColorFavoritesView *favorites = color_favorites_view_create();
	favorites->base.sizing_rule_horizontal = SIZING_RULE_GROW;
	view_add_subview(&root, &favorites->base);
	view_release(&favorites->base);
	color_favorites_view_set_color(favorites, 60, (SDL_Color){1, 2, 3, 255});
	favorites->on_select = pick_favorite;
	picked_color.count = 0;
	view_layout(&root);
	assert(favorites->base.height == 74);
	click_color(&root, favorites->base.x + 9 * 19 + 8, favorites->base.y + 3 * 19 + 8); // 每行 17 个
	assert(picked_is(0x010203, 1));
	root.width = 188;
	view_layout(&root);
	assert(favorites->base.height == 7 * 19 - 2);
	click_color(&root, favorites->base.x + 8, favorites->base.y + 6 * 19 + 8);
	assert(picked_is(0x010203, 2));
	view_destroy(&root);
	// 收藏可以在打开面板之前设置。
	color_panel_set_favorites((const SDL_Color[]){{1, 2, 3, 255}}, 1);
	int count;
	assert(color_panel_get_favorites(&count)[0].b == 3 && count == COLOR_FAVORITE_COUNT && !color_panel_get_favorites(&count)[1].a);
	color_panel_set_favorites(NULL, 0);
	printf("PASS: %s\n", __func__);
}
