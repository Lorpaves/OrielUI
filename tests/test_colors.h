#pragma once
#include "Controls/ColorGrid.h"
#include "Controls/ColorPicker.h"
#include "Controls/ColorWell.h"
#include "Controls/Popover.h"
#include "test_dates.h"

static bool shows_color(SDL_Color color, Uint32 rgb, int alpha) {
	if ((color.r << 16 | color.g << 8 | color.b) == (int)rgb && color.a == alpha) return true;
	fprintf(stderr, "颜色为 %02X%02X%02X %d，应为 %06X %d\n", color.r, color.g, color.b, color.a, rgb, alpha);
	return false;
}

static struct { int changes, selects; SDL_Color color; } color_calls;

static void SDLCALL note_grid_change(ColorGrid *grid, SDL_Color color) {
	(void)grid;
	color_calls.changes++;
	color_calls.color = color;
}

static void SDLCALL note_grid_select(ColorGrid *grid, SDL_Color color) {
	(void)grid;
	color_calls.selects++;
	color_calls.color = color;
}

static void test_color_grid(void) {
	View root;
	init_box(&root, 300, 300);
	root.padding = (EdgeInset){.top = 10, .left = 10};
	ColorGrid *grid = color_grid_create(NULL, 0, 12);
	grid->on_change = note_grid_change;
	grid->on_select = note_grid_select;
	view_add_subview(&root, &grid->base);
	view_release(&grid->base);
	view_layout(&root);
	SDL_zero(color_calls);
	assert(grid->color_count == 120 && grid->base.width == 216 && grid->base.height == 180 && shows_color(color_grid_get_color(grid, 0), 0, 0));
	assert(shows_color(color_grid_get_color(grid, 40), 0x791A3E, 255) && shows_color(color_grid_get_color(grid, 119), 0xE0EDD4, 255) && shows_color(color_grid_get_color(grid, 120), 0, 0));
	send_mouse(&root, SDL_EVENT_MOUSE_MOTION, 10 + 18 * 4 + 5, 10 + 18 * 3 + 5);
	assert(grid->highlighted == 40);
	send_mouse(&root, SDL_EVENT_MOUSE_BUTTON_DOWN, 15, 10 + 18 + 5);
	assert(shows_color(color_calls.color, 0x00364A, 255) && color_calls.changes == 1);
	send_mouse(&root, SDL_EVENT_MOUSE_MOTION, 10 + 18 + 5, 10 + 18 + 5);
	assert(shows_color(color_calls.color, 0x001E57, 255) && color_calls.changes == 2 && color_calls.selects == 0);
	send_mouse(&root, SDL_EVENT_MOUSE_BUTTON_UP, 10 + 18 + 5, 10 + 18 + 5);
	assert(color_calls.selects == 1);
	send_mouse(&root, SDL_EVENT_MOUSE_BUTTON_DOWN, 15, 15);
	send_mouse(&root, SDL_EVENT_MOUSE_MOTION, 290, 290); // 移到外面松开时不选择
	send_mouse(&root, SDL_EVENT_MOUSE_BUTTON_UP, 290, 290);
	assert(color_calls.selects == 1 && grid->highlighted == -1);
	view_destroy(&root);
	printf("PASS: %s\n", __func__);
}

static void SDLCALL note_picker(ColorPicker *picker) {
	color_calls.changes++;
	color_calls.color = picker->color;
}

static void type_in_field(View *root, TextField *field, const char *text) {
	view_become_first_responder(&field->base);
	text_field_select(field, 0, field->length);
	view_handle_event(root, &(SDL_Event){.text = {.type = SDL_EVENT_TEXT_INPUT, .text = text}});
}

static void test_color_picker(void) {
	View root;
	init_box(&root, 300, 400);
	ColorPicker *picker = color_picker_create();
	picker->on_change = note_picker;
	view_add_subview(&root, &picker->base);
	view_release(&picker->base);
	color_picker_set_color(picker, (SDL_Color){255, 0, 0, 100});
	view_layout(&root);
	SDL_zero(color_calls);
	assert(picker->base.width == 226 && shows_color(picker->color, 0xFF0000, 255)); // 没有打开不透明度
	const float height = picker->base.height;
	// 色轮：右边为红色，逆时针依次为黄、绿、青、蓝、紫，中心为白色，外面不响应。
	const View *wheel = &picker->wheel;
	const float radius = wheel->width / 2, x = wheel->x + radius, y = wheel->y + radius;
	const struct { float degrees, distance; Uint32 rgb; } points[] = {{120, 1, 0x00FF00}, {240, 1, 0x0000FF}, {0, 0.5f, 0xFF8080}, {180, 1, 0x00FFFF}, {0, 0, 0xFFFFFF}};
	for (size_t i = 0; i < SDL_arraysize(points); i++) {
		const float angle = points[i].degrees * SDL_PI_F / 180, distance = points[i].distance * (radius - 0.1f);
		click_toggle(&root, x + SDL_cosf(angle) * distance, y - SDL_sinf(angle) * distance);
		const SDL_Color color = picker->color;
		assert(SDL_abs(color.r - (int)(points[i].rgb >> 16)) <= 2 && SDL_abs(color.g - (int)(points[i].rgb >> 8 & 255)) <= 2 && SDL_abs(color.b - (int)(points[i].rgb & 255)) <= 2);
	}
	const int changes = color_calls.changes;
	assert(changes == SDL_arraysize(points));
	click_toggle(&root, wheel->x + 3, wheel->y + 3);
	assert(color_calls.changes == changes);
	// 亮度：左边最亮，变成黑色再变回来时，色相还在。
	color_picker_set_color(picker, (SDL_Color){0, 128, 0, 255});
	const View *track = &picker->tracks[0].base;
	send_mouse(&root, SDL_EVENT_MOUSE_BUTTON_DOWN, track->x + 220, track->y + 11);
	assert(shows_color(picker->color, 0x000000, 255));
	send_mouse(&root, SDL_EVENT_MOUSE_MOTION, track->x + 2, track->y + 11);
	send_mouse(&root, SDL_EVENT_MOUSE_BUTTON_UP, track->x + 2, track->y + 11);
	assert(shows_color(picker->color, 0x00FF00, 255));

	// 换成滑块时大小不变。
	color_picker_set_shows_alpha(picker, true);
	color_picker_set_color(picker, (SDL_Color){51, 128, 230, 179});
	view_layout(&root);
	const float taller = picker->base.height;
	click_toggle(&root, picker->modes.base.x + picker->modes.base.width * 0.3f, picker->modes.base.y + 10); // 五段中的第二段
	view_layout(&root);
	assert(taller > height && picker->base.height == taller && picker->wheel_page.hidden && !picker->slider_page.hidden);
	const View *red = &picker->tracks[1].base;
	click_toggle(&root, red->x + 11 + (red->width - 22) * 0.6f, red->y + 11);
	assert(shows_color(picker->color, 0x9980E6, 179) && SDL_strcmp(picker->fields[0].text, "153") == 0 && SDL_strcmp(picker->fields[3].text, "9980E6") == 0 && SDL_strcmp(picker->fields[4].text, "70%") == 0);
	// 输入时立即改变，不完整的不算。正在输入的不会被改写。
	type_in_field(&root, &picker->fields[2], "0");
	assert(shows_color(picker->color, 0x998000, 179));
	type_in_field(&root, &picker->fields[3], "ff88");
	assert(shows_color(picker->color, 0x998000, 179));
	type_in_field(&root, &picker->fields[3], "#ff8800");
	assert(shows_color(picker->color, 0xFF8800, 179) && SDL_strcmp(picker->fields[3].text, "#ff8800") == 0);
	type_in_field(&root, &picker->fields[1], "300");
	assert(shows_color(picker->color, 0xFFFF00, 179));
	send_key(&root, SDLK_RETURN, 0, false);
	assert(SDL_strcmp(picker->fields[1].text, "255") == 0 && SDL_strcmp(picker->fields[3].text, "FFFF00") == 0);
	type_in_field(&root, &picker->fields[4], "50%");
	assert(shows_color(picker->color, 0xFFFF00, 128));
	view_destroy(&root);
	printf("PASS: %s\n", __func__);
}

static void SDLCALL note_well(ColorWell *well) {
	color_calls.changes++;
	color_calls.color = well->color;
}

static void test_color_well(void) {
	const struct { ControlSize size; float height; } sizes[] = {{CONTROL_SIZE_REGULAR, 24}, {CONTROL_SIZE_SMALL, 20}, {CONTROL_SIZE_MINI, 16}, {CONTROL_SIZE_LARGE, 28}};
	View root;
	init_box(&root, 400, 400);
	root.padding = (EdgeInset){.top = 20, .left = 150};
	ColorWell *well = color_well_create(COLOR_WELL_STYLE_EXPANDED);
	well->on_change = note_well;
	view_add_subview(&root, &well->base);
	view_release(&well->base);
	for (size_t i = 0; i < SDL_arraysize(sizes); i++) {
		color_well_set_control_size(well, sizes[i].size);
		view_layout(&root);
		assert(well->base.height == sizes[i].height && well->base.width == sizes[i].height * 3);
	}
	color_well_set_style(well, COLOR_WELL_STYLE_MINIMAL);
	color_well_set_control_size(well, CONTROL_SIZE_REGULAR);
	view_layout(&root);
	assert(well->base.width == 48);
	SDL_zero(color_calls);
	click_toggle(&root, well->base.x + 10, well->base.y + 10);
	view_layout(&root);
	assert(popover_is_shown(well->popover));
	Uint64 next = 0;
	for (int i = 1; i < 3; i++) view_update(&root, SDL_NS_PER_SECOND * i, &next); // 放大之后才能点到
	const View *content = well->popover->content, *basic = content->first_child, *all = basic->next_sibling, *button = all->next_sibling;
	assert(content->width == 244 && content->height == 254 + button->height && basic->x == content->x + 14 && basic->y == content->y + 14 && all->y == content->y + 46 && button->y == content->y + 240); // 与 NSColorPopoverController 相同
	click_toggle(&root, basic->x + 18 * 5 + 9, basic->y + 9);
	assert(!popover_is_shown(well->popover) && shows_color(well->color, 0x0433FF, 255) && color_calls.changes == 1);
	color_well_set_enabled(well, false);
	click_toggle(&root, well->base.x + 10, well->base.y + 10);
	assert(!popover_is_shown(well->popover));
	color_well_set_enabled(well, true);
	well->base.focus_rule = FOCUS_ALWAYS;
	view_become_first_responder(&well->base);
	send_key(&root, SDLK_SPACE, 0, false);
	assert(popover_is_shown(well->popover));
	view_destroy(&root); // 打开时销毁
	printf("PASS: %s\n", __func__);
}

// 整个应用共用的窗口，关闭后只是隐藏，可以再次显示，退出时销毁。
static void test_color_panel(void) {
	SDL_SetHint(SDL_HINT_MAC_BACKGROUND_APP, "1");
	bool ready = SDL_InitSubSystem(SDL_INIT_VIDEO);
	Window *window = ready ? window_create("colors", 200, 80, WINDOW_STYLE_BORDERLESS) : NULL;
	if (!window) {
		printf("SKIP: %s，没有可用的窗口或显卡\n", __func__);
		if (ready) SDL_QuitSubSystem(SDL_INIT_VIDEO);
		return;
	}
	ColorWell *first = color_well_create(COLOR_WELL_STYLE_DEFAULT), *second = color_well_create(COLOR_WELL_STYLE_DEFAULT);
	first->on_change = second->on_change = note_well;
	view_add_subview(window->content_view, &first->base);
	view_add_subview(window->content_view, &second->base);
	view_release(&first->base);
	view_release(&second->base);
	SDL_zero(color_calls);
	assert(color_panel_get_picker());
	SDL_SetWindowOpacity(window_get_first()->handle, 0); // 不在屏幕上闪一下
	color_well_set_active(first, true);
	assert(first->active && color_panel_is_shown());
	color_well_set_active(second, true);
	assert(!first->active && second->active && color_calls.changes == 0);
	color_panel_close();
	assert(!second->active && !color_panel_is_shown());
	color_well_set_active(second, true);
	assert(color_panel_is_shown());
	view_destroy(&second->base);
	assert(!color_panel_get_context());
	color_panel_close();
	window_close_all(); // 关闭后只是隐藏的也要销毁，否则退出时永远关不完
	window_take_closed();
	assert(!window_get_first() && !color_panel_is_shown());
	SDL_QuitSubSystem(SDL_INIT_VIDEO);
	SDL_ResetHint(SDL_HINT_MAC_BACKGROUND_APP);
	printf("PASS: %s\n", __func__);
}
