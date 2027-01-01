#include "ColorPicker.h"
#include "ColorImageView.h"
#include "ColorPaletteView.h"
#include "ColorPencilView.h"
#include "ControlDraw.h"
#include "Shape.h"
#include "Foundation/utils.h"
#include <stdlib.h>

// 以下从 macOS 27 的 NSColorPanel 的视图中读取。
#define WIDTH 226.0f
#define WHEEL_SIZE 191.0f
#define TRACK_HEIGHT 22.0f
#define KNOB_SIZE 20.0f
#define KNOB_BORDER 3.0f
#define FIELD_WIDTH 50.0f
#define HEX_WIDTH 58.0f // 系统的为 50，我们的输入框左右留得更宽
#define FIELD_GAP 8.0f
#define LABEL_SIZE 11.0f
#define CHECK_COUNT 3 // 透明的格子有几行
#define PAGE_HEIGHT 243.0f // 几种方式一样高，切换时窗口的大小不变
#define WHEEL_MARGIN (PAGE_HEIGHT - WHEEL_SIZE) // 亮度滑块和空白占的高度

enum { TRACK_BRIGHTNESS, TRACK_RED, TRACK_GREEN, TRACK_BLUE, TRACK_ALPHA, TRACK_COUNT };
enum { FIELD_RED, FIELD_GREEN, FIELD_BLUE, FIELD_HEX, FIELD_ALPHA, FIELD_COUNT };

typedef struct ColorTrack {
	View base;
	int channel;
	Gradient gradient; // 绘制时按地址区分，不能使用局部变量
} ColorTrack;

static ColorPicker *find_picker(const View *view);

static float clamp_unit(float value) {
	return SDL_clamp(value, 0.0f, 1.0f);
}

static Uint8 to_byte(float value) {
	return (Uint8)SDL_lroundf(clamp_unit(value) * 255);
}

// MARK: ---颜色---
static SDL_Color hsv_to_color(float hue, float saturation, float brightness, Uint8 alpha) {
	const float sector = (hue - SDL_floorf(hue)) * 6, part = sector - SDL_floorf(sector);
	const float low = brightness * (1 - saturation), falling = brightness * (1 - saturation * part), rising = brightness * (1 - saturation * (1 - part));
	const float table[6][3] = {
		{brightness, rising, low}, {falling, brightness, low}, {low, brightness, rising}, {low, falling, brightness}, {rising, low, brightness}, {brightness, low, falling}
	};
	const float *rgb = table[(int)sector % 6];
	return (SDL_Color){to_byte(rgb[0]), to_byte(rgb[1]), to_byte(rgb[2]), alpha};
}

// 灰色没有色相，黑色也没有饱和度，这时保留原来的，拖动时圆点不会跳动。
static void update_hsv(ColorPicker *picker) {
	const float r = picker->color.r / 255.0f, g = picker->color.g / 255.0f, b = picker->color.b / 255.0f;
	const float top = SDL_max(r, SDL_max(g, b)), range = top - SDL_min(r, SDL_min(g, b));
	picker->brightness = top;
	if (top > 0) picker->saturation = range / top;
	if (range <= 0) return;
	const float hue = top == r ? (g - b) / range : top == g ? (b - r) / range + 2 : (r - g) / range + 4;
	picker->hue = (hue < 0 ? hue + 6 : hue) / 6;
}

static float get_channel(const ColorPicker *picker, int channel) {
	switch (channel) {
		case TRACK_BRIGHTNESS: return 1 - picker->brightness; // 左边最亮
		case TRACK_RED: return picker->color.r / 255.0f;
		case TRACK_GREEN: return picker->color.g / 255.0f;
		case TRACK_BLUE: return picker->color.b / 255.0f;
		default: return picker->color.a / 255.0f;
	}
}

// 这个通道为 value 时的颜色，其他通道不变。
static SDL_Color get_color_at(const ColorPicker *picker, int channel, float value) {
	SDL_Color color = picker->color;
	switch (channel) {
		case TRACK_BRIGHTNESS: return hsv_to_color(picker->hue, picker->saturation, 1 - value, color.a);
		case TRACK_RED: color.r = to_byte(value); break;
		case TRACK_GREEN: color.g = to_byte(value); break;
		case TRACK_BLUE: color.b = to_byte(value); break;
		default: color.a = to_byte(value); break;
	}
	return color;
}

// 正在输入的不改变，否则光标会移动。
static void update_fields(ColorPicker *picker) {
	const SDL_Color color = picker->color;
	const int values[] = {color.r, color.g, color.b};
	for (int i = 0; i < FIELD_COUNT; i++) {
		char text[16];
		if (i <= FIELD_BLUE) SDL_snprintf(text, sizeof text, "%d", values[i]);
		else if (i == FIELD_HEX) SDL_snprintf(text, sizeof text, "%02X%02X%02X", color.r, color.g, color.b);
		else SDL_snprintf(text, sizeof text, "%d%%", (int)SDL_lroundf(color.a / 2.55f));
		if (!picker->fields[i].base.is_first_responder) text_field_set_text(&picker->fields[i], text);
	}
	view_set_needs_display(&picker->base);
}

// 在其他页中改变颜色之后，选中同样的一种。正在使用的一页自己已经选中。
static void update_pages(ColorPicker *picker) {
	if (picker->palettes && !picker->palettes->base.hidden) color_palette_view_set_color(picker->palettes, picker->color);
	if (picker->pencils) color_pencil_view_set_color(picker->pencils, picker->color);
}

// 之后不能再使用 picker，on_change 中可能已经释放。
static void change_color(ColorPicker *picker, SDL_Color color, bool keeps_hsv) {
	if (!picker->shows_alpha) color.a = 255;
	const bool changed = SDL_memcmp(&color, &picker->color, sizeof color) != 0;
	picker->color = color;
	if (!keeps_hsv) update_hsv(picker);
	update_fields(picker);
	update_pages(picker);
	if (changed && picker->on_change) picker->on_change(picker);
}

void color_picker_set_color(ColorPicker *picker, SDL_Color color) {
	if (!picker->shows_alpha) color.a = 255;
	const bool changed = SDL_memcmp(&color, &picker->color, sizeof color) != 0;
	picker->color = color;
	update_hsv(picker);
	update_fields(picker);
	update_pages(picker);
	if (changed && picker->images) color_image_view_clear_point(picker->images);
}

// MARK: ---色轮---
static bool draw_disc(const View *view, Background background, ViewDrawContext *ctx) {
	const float radius = view->width / 2;
	const View disc = {
		.x = view->x, .y = view->y, .width = view->width, .height = view->height, .opacity = 1, .corner_radius = {radius, radius, radius, radius}, .background = background
	};
	return view_draw_background(&disc, ctx);
}

static bool SDLCALL draw_wheel(const View *view, ViewDrawContext *ctx) {
	// 红色在右边，逆时针依次为黄、绿、青、蓝、紫，角向渐变为顺时针。
	static const Gradient hues = {.type = GRADIENT_CONIC, .start = {0.5f, 0.5f}, .end = {1, 0.5f}, .stop_count = 7, .stops = {
		{{255, 0, 0, 255}, 0}, {{255, 0, 255, 255}, 0}, {{0, 0, 255, 255}, 0}, {{0, 255, 255, 255}, 0}, {{0, 255, 0, 255}, 0}, {{255, 255, 0, 255}, 0}, {{255, 0, 0, 255}, 0}
	}};
	static const Gradient center = {.type = GRADIENT_RADIAL, .start = {0.5f, 0.5f}, .end = {1, 1}, .stop_count = 2, .stops = {{{255, 255, 255, 255}, 0}, {{255, 255, 255, 0}, 0}}};
	const ColorPicker *picker = find_picker(view);
	const SDL_Color dark = {0, 0, 0, to_byte(1 - picker->brightness)}; // 盖上黑色，与改变亮度的结果相同
	if (!draw_disc(view, background_gradient(&hues), ctx) || !draw_disc(view, background_gradient(&center), ctx) || !draw_disc(view, background_color(dark), ctx)) return false;
	const float angle = picker->hue * 2 * SDL_PI_F, distance = picker->saturation * view->width / 2;
	const SDL_FPoint at = {view->x + view->width / 2 + SDL_cosf(angle) * distance, view->y + view->height / 2 - SDL_sinf(angle) * distance};
	const SDL_Color ink = picker->brightness > 0.5f ? (SDL_Color){0, 0, 0, 220} : (SDL_Color){255, 255, 255, 230};
	const View ring = {.x = at.x - 5.5f, .y = at.y - 5.5f, .width = 11, .height = 11, .opacity = 1, .corner_radius = {5.5f, 5.5f, 5.5f, 5.5f}, .border = {.width = 1, .color = ink}};
	return view_draw_background(&ring, ctx) && control_draw_shape((SDL_FRect){at.x - 7.5f, at.y - 0.5f, 15, 1}, 0, ink, ctx) &&
		control_draw_shape((SDL_FRect){at.x - 0.5f, at.y - 7.5f, 1, 15}, 0, ink, ctx);
}

static void pick_from_wheel(View *view, const Touch *touch) {
	ColorPicker *picker = find_picker(view);
	const SDL_FPoint at = touch_get_location(touch, view);
	const float x = at.x - view->x - view->width / 2, y = view->y + view->height / 2 - at.y;
	const float angle = SDL_atan2f(y, x) / (2 * SDL_PI_F);
	picker->hue = angle < 0 ? angle + 1 : angle;
	picker->saturation = clamp_unit(SDL_sqrtf(x * x + y * y) / (view->width / 2)); // 拖到外面时停在边缘
	if (picker->brightness <= 0) picker->brightness = 1; // 黑色时看不出变化
	change_color(picker, hsv_to_color(picker->hue, picker->saturation, picker->brightness, picker->color.a), true);
}

static bool SDLCALL wheel_touch_began(View *view, Touch *touch) {
	const SDL_FPoint at = touch_get_location(touch, view);
	const float x = at.x - view->x - view->width / 2, y = at.y - view->y - view->height / 2, radius = view->width / 2;
	if (x * x + y * y > radius * radius) return false;
	pick_from_wheel(view, touch);
	return true;
}

static void SDLCALL wheel_touch_moved(View *view, Touch *touch) {
	pick_from_wheel(view, touch);
}

static bool SDLCALL never_cancel(View *view, const Touch *touch, bool vertical) {
	(void)view, (void)touch, (void)vertical;
	return false;
}

static const ViewClass wheel_class = {.draw_content = draw_wheel, .get_drawn_bounds = view_draws_nearby};
static const ViewResponder wheel_responder = {
	.touch_began = wheel_touch_began, .touch_moved = wheel_touch_moved, .can_cancel_tracking = never_cancel, .accepts_first_mouse = view_always_accepts_first_mouse
};

// MARK: ---滑块---
static bool draw_checks(const View *view, ViewDrawContext ctx) {
	const float size = view->height / CHECK_COUNT;
	const SDL_Color colors[2] = {{255, 255, 255, 255}, ctx.dark ? (SDL_Color){40, 40, 40, 255} : (SDL_Color){204, 204, 204, 255}};
	if (!view_clip_to_bounds(view, &ctx)) return false;
	if (!control_draw_shape((SDL_FRect){view->x, view->y, view->width, view->height}, 0, colors[0], &ctx)) return false;
	for (int row = 0; row < CHECK_COUNT; row++) {
		for (float x = row % 2 ? 0 : size; x < view->width; x += size * 2) {
			if (!control_draw_shape((SDL_FRect){view->x + x, view->y + (float)row * size, size, size}, 0, colors[1], &ctx)) return false;
		}
	}
	return true;
}

static bool SDLCALL draw_track(const View *view, ViewDrawContext *ctx) {
	const ColorPicker *picker = find_picker(view);
	ColorTrack *owner = TO_VIEW(view, ColorTrack);
	const int channel = owner->channel;
	const float radius = view->height / 2, inset = radius / view->width, value = get_channel(picker, channel);
	SDL_Color first = get_color_at(picker, channel, 0), last = get_color_at(picker, channel, 1);
	if (channel != TRACK_ALPHA) first.a = last.a = 255;
	owner->gradient = (Gradient){.type = GRADIENT_LINEAR, .start = {inset, 0}, .end = {1 - inset, 0}, .stop_count = 2, .stops = {{first, 0}, {last, 0}}};
	const View track = {
		.x = view->x, .y = view->y, .width = view->width, .height = view->height, .opacity = 1, .corner_radius = {radius, radius, radius, radius},
		.background = background_gradient(&owner->gradient), .border = {.width = 1, .color = color_create_dynamic((SDL_Color){0, 0, 0, 32}, (SDL_Color){255, 255, 255, 32})}
	};
	if (channel == TRACK_ALPHA && !draw_checks(&track, *ctx)) return false;
	if (!view_draw_background(&track, ctx)) return false;
	const float center = view->x + radius + value * (view->width - radius * 2), half = KNOB_SIZE / 2;
	SDL_Color shown = picker->color;
	if (channel != TRACK_ALPHA) shown.a = 255;
	const View knob = {
		.x = center - half, .y = view->y + radius - half, .width = KNOB_SIZE, .height = KNOB_SIZE, .opacity = 1, .corner_radius = {half, half, half, half},
		.background = background_color(shown), .border = {.width = KNOB_BORDER, .color = {255, 255, 255, 255}}, .shadow = {.color = {0, 0, 0, 255}, .radius = 3, .opacity = 0.3f}
	};
	return view_draw_shadow(&knob, ctx) && view_draw_background(&knob, ctx);
}

static void set_channel(ColorPicker *picker, int channel, float value) {
	value = clamp_unit(value);
	const SDL_Color color = get_color_at(picker, channel, value);
	if (channel == TRACK_BRIGHTNESS) picker->brightness = 1 - value;
	change_color(picker, color, channel == TRACK_BRIGHTNESS || channel == TRACK_ALPHA);
}

static void SDLCALL track_touch_moved(View *view, Touch *touch) {
	const float radius = view->height / 2, x = touch_get_location(touch, view).x - view->x - radius;
	set_channel(find_picker(view), TO_VIEW(view, ColorTrack)->channel, x / (view->width - radius * 2));
}

static bool SDLCALL track_touch_began(View *view, Touch *touch) {
	track_touch_moved(view, touch);
	return true;
}

static bool SDLCALL track_can_cancel(View *view, const Touch *touch, bool vertical) {
	(void)view, (void)touch;
	return vertical;
}

static bool SDLCALL track_press_began(View *view, const KeyPress *press) {
	if (!view->is_first_responder || (press->key != SDLK_LEFT && press->key != SDLK_RIGHT)) return false;
	const int channel = TO_VIEW(view, ColorTrack)->channel;
	ColorPicker *picker = find_picker(view);
	set_channel(picker, channel, get_channel(picker, channel) + (press->key == SDLK_RIGHT ? 1 : -1) / 255.0f);
	return true;
}

static void SDLCALL get_track_accessibility(const View *view, AccessibilityElement *element) {
	element->role = ACCESSIBILITY_ROLE_SLIDER;
	element->value = get_channel(find_picker(view), TO_VIEW(view, ColorTrack)->channel);
	element->max_value = 1;
	element->enabled = true;
}

static const ViewClass track_class = {.draw_content = draw_track, .get_drawn_bounds = view_draws_nearby, .get_accessibility = get_track_accessibility};
static const ViewResponder track_responder = {
	.touch_began = track_touch_began, .touch_moved = track_touch_moved, .can_cancel_tracking = track_can_cancel, .accepts_first_mouse = view_always_accepts_first_mouse,
	.press_began = track_press_began
};

// MARK: ---输入---
static bool parse_hex(const char *text, SDL_Color *color) {
	if (*text == '#') text++;
	const size_t length = SDL_strlen(text);
	if (length != 6 && length != 3) return false;
	for (size_t i = 0; i < length; i++) {
		if (!SDL_isxdigit((unsigned char)text[i])) return false;
	}
	Uint32 value = (Uint32)SDL_strtoul(text, NULL, 16);
	if (length == 3) value = (value >> 8 & 15) * 0x110000 | (value >> 4 & 15) * 0x1100 | (value & 15) * 0x11; // 如 F80
	*color = (SDL_Color){(Uint8)(value >> 16), (Uint8)(value >> 8), (Uint8)value, color->a};
	return true;
}

static int get_field_index(const TextField *field) {
	return (int)(field - find_picker(&field->base)->fields);
}

// 输入时立即改变，还不完整时不变。
static void SDLCALL edit_field(TextField *field) {
	ColorPicker *picker = find_picker(&field->base);
	const int index = get_field_index(field);
	SDL_Color color = picker->color;
	if (index == FIELD_HEX) {
		if (parse_hex(field->text, &color)) change_color(picker, color, false);
		return;
	}
	char *end;
	const long value = SDL_strtol(field->text, &end, 10);
	if (end == field->text || value < 0) return;
	if (index == FIELD_ALPHA) color.a = to_byte((float)value / 100);
	if (index == FIELD_RED) color.r = (Uint8)SDL_min(value, 255);
	if (index == FIELD_GREEN) color.g = (Uint8)SDL_min(value, 255);
	if (index == FIELD_BLUE) color.b = (Uint8)SDL_min(value, 255);
	change_color(picker, color, index == FIELD_ALPHA);
}

// 按下回车时换成整理之后的数值，如 300 变成 255。
static void SDLCALL submit_field(TextField *field) {
	ColorPicker *picker = find_picker(&field->base);
	const bool focused = field->base.is_first_responder;
	field->base.is_first_responder = false;
	update_fields(picker);
	field->base.is_first_responder = focused;
}

// MARK: ---其他几页---
static void change_rgb(ColorPicker *picker, SDL_Color color) {
	color.a = picker->color.a;
	change_color(picker, color, false);
}

static void SDLCALL pick_from_palette(ColorPaletteView *view, SDL_Color color) {
	change_rgb(find_picker(&view->base), color);
}

static void SDLCALL pick_from_image(ColorImageView *view, SDL_Color color) {
	change_rgb(find_picker(&view->base), color);
}

static void SDLCALL pick_from_pencils(ColorPencilView *view, SDL_Color color) {
	change_rgb(find_picker(&view->base), color);
}

static void set_page_size(const ColorPicker *picker, View *page) {
	page->sizing_rule_horizontal = page->sizing_rule_vertical = SIZING_RULE_FIXED;
	view_set_size(page, picker->base.width, picker->pages.min_height);
}

static void add_page(ColorPicker *picker, View *page) {
	if (!page) return;
	page->hidden = true;
	set_page_size(picker, page);
	view_add_subview(&picker->pages, page);
	view_release(page); // 由 picker 持有
}

ColorPaletteView *color_picker_get_palette_view(ColorPicker *picker) {
	if (picker->palettes) return picker->palettes;
	picker->palettes = color_palette_view_create();
	if (picker->palettes) picker->palettes->on_select = pick_from_palette;
	add_page(picker, color_palette_view_as_view(picker->palettes));
	return picker->palettes;
}

ColorImageView *color_picker_get_image_view(ColorPicker *picker) {
	if (picker->images) return picker->images;
	picker->images = color_image_view_create();
	if (picker->images) picker->images->on_select = pick_from_image;
	add_page(picker, color_image_view_as_view(picker->images));
	return picker->images;
}

static ColorPencilView *get_pencils(ColorPicker *picker) {
	if (picker->pencils) return picker->pencils;
	picker->pencils = color_pencil_view_create();
	if (picker->pencils) picker->pencils->on_select = pick_from_pencils;
	add_page(picker, color_pencil_view_as_view(picker->pencils));
	return picker->pencils;
}

void color_picker_set_mode(ColorPicker *picker, ColorPickerMode mode) {
	if (mode == COLOR_PICKER_PALETTES) color_picker_get_palette_view(picker);
	if (mode == COLOR_PICKER_IMAGE) color_picker_get_image_view(picker);
	if (mode == COLOR_PICKER_PENCILS) get_pencils(picker);
	View *const pages[] = {&picker->wheel_page, &picker->slider_page, color_palette_view_as_view(picker->palettes), color_image_view_as_view(picker->images), color_pencil_view_as_view(picker->pencils)};
	for (int i = 0; i < COLOR_PICKER_MODE_COUNT; i++) if (pages[i]) view_set_hidden(pages[i], i != (int)mode);
	segmented_control_set_selected(&picker->modes, mode, true);
	update_pages(picker);
}

static void SDLCALL change_mode(SegmentedControl *control, int segment) {
	color_picker_set_mode(control->userdata, (ColorPickerMode)segment);
}

// 依次为色轮、滑块、几种颜色、图片和铅笔，大小为 16 × 16。
static View *create_mode_icon(int mode) {
	static const char *const data[COLOR_PICKER_MODE_COUNT] = {
		"M8 1.6A6.4 6.4 0 1 1 8 14.4A6.4 6.4 0 1 1 8 1.6ZM8 1.6V14.4M2.46 4.8L13.54 11.2M13.54 4.8L2.46 11.2",
		"M1.6 4H4M8 4H14.4M6 2A2 2 0 1 1 6 6A2 2 0 1 1 6 2ZM1.6 12H8M12 12H14.4M10 10A2 2 0 1 1 10 14A2 2 0 1 1 10 10Z",
		"M2.2 2.2H6.6V6.6H2.2ZM9.4 2.2H13.8V6.6H9.4ZM2.2 9.4H6.6V13.8H2.2ZM9.4 9.4H13.8V13.8H9.4Z",
		"M1.6 3H14.4V13H1.6ZM1.6 11L5.6 7L9 10.4L10.8 8.6L14.4 12M10.6 5.2H10.7",
		"M4 14.4V6.4L5.6 2.2L7.2 6.4V14.4ZM8.8 14.4V6.4L10.4 2.2L12 6.4V14.4ZM4 6.4H7.2M8.8 6.4H12"
	};
	static Path *paths[COLOR_PICKER_MODE_COUNT]; // 一直保留
	if (!paths[mode]) paths[mode] = path_create_svg(data[mode]);
	Shape *icon = shape_create(paths[mode]);
	if (!icon) return NULL;
	icon->view_box = (SDL_FRect){0, 0, 16, 16};
	icon->fill_color.a = 0;
	icon->stroke_color = COLOR_LABEL;
	icon->stroke = (StrokeStyle){.width = 1.2f, .cap = LINE_CAP_ROUND, .join = LINE_JOIN_ROUND, .trim_end = 1};
	return &icon->base;
}

void color_picker_set_page_size(ColorPicker *picker, float width, float height) {
	width = SDL_max(width, WIDTH);
	height = SDL_max(height, PAGE_HEIGHT);
	if (width == picker->base.width && height == picker->pages.min_height) return;
	picker->base.width = width;
	picker->pages.min_height = height;
	picker->wheel.width = picker->wheel.height = SDL_min(width, height - WHEEL_MARGIN);
	for (int i = 0; i < TRACK_COUNT; i++) picker->tracks[i].base.width = i == TRACK_BRIGHTNESS ? width : width - FIELD_WIDTH - FIELD_GAP;
	View *const pages[] = {color_palette_view_as_view(picker->palettes), color_image_view_as_view(picker->images), color_pencil_view_as_view(picker->pencils)};
	for (int i = 0; i < 3; i++) if (pages[i]) set_page_size(picker, pages[i]);
	view_set_needs_layout(&picker->base);
	view_set_needs_display(&picker->base);
}

// MARK: ---LifeCycle---

static void SDLCALL deinit_view(View *view) {
	ColorPicker *picker = TO_VIEW(view, ColorPicker);
	for (int i = 0; i < FIELD_COUNT; i++) {
		label_deinit(&picker->rows[i].label);
		picker->fields[i].on_change = NULL;
	}
	picker->palettes = NULL; // 随子视图释放
	picker->images = NULL;
	picker->pencils = NULL;
}

static const ViewClass picker_class = {.deinit = deinit_view};

static ColorPicker *find_picker(const View *view) {
	while (view->view_class != &picker_class) view = view->parent;
	return TO_VIEW(view, ColorPicker);
}

static void init_stack(View *view, float spacing) {
	view_init(view);
	view->spacing = spacing;
	view->sizing_rule_horizontal = SIZING_RULE_GROW;
}

static void init_track(ColorPicker *picker, int channel, float width) {
	View *view = &picker->tracks[channel].base;
	view_init(view);
	picker->tracks[channel].channel = channel;
	view->view_class = &track_class;
	view->responder = &track_responder;
	view->focus_rule = FOCUS_SYSTEM;
	view->sizing_rule_horizontal = view->sizing_rule_vertical = SIZING_RULE_FIXED;
	view->width = width;
	view->height = TRACK_HEIGHT;
	view->corner_radius = (CornerRadii){TRACK_HEIGHT / 2, TRACK_HEIGHT / 2, TRACK_HEIGHT / 2, TRACK_HEIGHT / 2}; // 焦点框的形状
}

// 标题在上面，下面为滑块和输入框。十六进制没有滑块，标题在输入框的左边。
static void init_row(ColorPicker *picker, int index, const char *title, int channel) {
	View *row = &picker->rows[index].row, *line = &picker->rows[index].line;
	Label *label = &picker->rows[index].label;
	TextField *field = &picker->fields[index];
	init_stack(row, 3);
	init_stack(line, FIELD_GAP);
	line->axis = AXIS_HORIZONTAL;
	line->alignment_y = 0.5f;
	label_init(label, title);
	label_set_font(label, LABEL_SIZE, FONT_WEIGHT_REGULAR);
	label->text_color = COLOR_SECONDARY_LABEL;
	label->max_lines = 1;
	text_field_init(field, NULL);
	text_field_set_control_size(field, CONTROL_SIZE_SMALL);
	field->base.sizing_rule_horizontal = SIZING_RULE_FIXED;
	field->base.width = channel < 0 ? HEX_WIDTH : FIELD_WIDTH;
	field->on_change = edit_field;
	field->on_submit = submit_field;
	if (channel < 0) {
		line->alignment_x = 1;
		view_add_subview(line, &label->base);
	} else {
		view_add_subview(row, &label->base);
		init_track(picker, channel, WIDTH - FIELD_WIDTH - FIELD_GAP);
		view_add_subview(line, &picker->tracks[channel].base);
	}
	view_add_subview(line, &field->base);
	view_add_subview(row, line);
}

void color_picker_init(ColorPicker *picker) {
	static const char *const titles[2][FIELD_COUNT] = {{"Red", "Green", "Blue", "Hex Color #", "Opacity"}, {"红色", "绿色", "蓝色", "十六进制颜色 #", "不透明度"}};
	const bool chinese = prefers_chinese();
	SDL_zerop(picker);
	picker->color = (SDL_Color){255, 255, 255, 255};
	View *base = &picker->base, *wheel = &picker->wheel;
	view_init(base);
	base->view_class = &picker_class;
	base->sizing_rule_horizontal = SIZING_RULE_FIXED;
	base->width = WIDTH;
	base->spacing = 12;
	base->alignment_x = 0.5f;
	segmented_control_init(&picker->modes, SEGMENT_SWITCH_TRACKING_SELECT_ONE);
	for (int i = 0; i < COLOR_PICKER_MODE_COUNT; i++) {
		View *icon = create_mode_icon(i);
		segmented_control_add_segment(&picker->modes, NULL, icon);
		view_release(icon); // 由分段选择持有
	}
	segmented_control_set_selected(&picker->modes, 0, true);
	picker->modes.on_change = change_mode;
	picker->modes.userdata = picker;
	init_stack(&picker->pages, 0);
	picker->pages.min_height = PAGE_HEIGHT;
	init_stack(&picker->wheel_page, 20);
	picker->wheel_page.alignment_x = 0.5f;
	init_stack(&picker->slider_page, 10);
	view_init(wheel);
	wheel->view_class = &wheel_class;
	wheel->responder = &wheel_responder;
	wheel->sizing_rule_horizontal = wheel->sizing_rule_vertical = SIZING_RULE_FIXED;
	wheel->width = wheel->height = WHEEL_SIZE;
	view_add_subview(&picker->wheel_page, wheel);
	init_track(picker, TRACK_BRIGHTNESS, WIDTH);
	view_add_subview(&picker->wheel_page, &picker->tracks[TRACK_BRIGHTNESS].base);
	view_add_subview(&picker->pages, &picker->wheel_page);
	view_add_subview(&picker->pages, &picker->slider_page);
	view_add_subview(base, &picker->modes.base);
	view_add_subview(base, &picker->pages);
	for (int i = 0; i < FIELD_COUNT; i++) {
		init_row(picker, i, titles[chinese][i], i <= FIELD_BLUE ? TRACK_RED + i : i == FIELD_ALPHA ? TRACK_ALPHA : -1);
		view_add_subview(i == FIELD_ALPHA ? base : &picker->slider_page, &picker->rows[i].row);
	}
	picker->slider_page.hidden = picker->rows[FIELD_ALPHA].row.hidden = true;
	color_picker_set_color(picker, picker->color);
}

void color_picker_set_shows_alpha(ColorPicker *picker, bool shows_alpha) {
	picker->shows_alpha = shows_alpha;
	view_set_hidden(&picker->rows[FIELD_ALPHA].row, !shows_alpha);
	color_picker_set_color(picker, picker->color);
}

ColorPicker *color_picker_create(void) {
	ColorPicker *picker = calloc(1, sizeof *picker);
	if (!picker) return NULL;
	color_picker_init(picker);
	view_manage_allocation(&picker->base);
	return picker;
}
