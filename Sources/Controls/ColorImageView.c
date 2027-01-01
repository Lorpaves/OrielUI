#include "ColorImageView.h"
#include "Button.h"
#include "ControlDraw.h"
#include "FilePanel.h"
#include "Foundation/utils.h"
#include "View/Dragging.h"
#include "View/ImageDraw.h"
#include <SDL3_image/SDL_image.h>
#include <stdlib.h>

// 以下从 macOS 27 的 NSColorPickerUser 的视图中读取。
#define WIDTH 226.0f
#define HEIGHT 243.0f
#define CANVAS_Y 34.0f
#define CANVAS_RADIUS 6.0f
#define OPEN_WIDTH 30.0f
#define OPEN_GAP 6.0f

enum { IMAGE_SIZE_LIMIT = 1024 }; // 更大的图片先缩小，显示和取颜色都够用

static ColorImageView *from_canvas(const View *canvas) {
	return (ColorImageView *)((char *)canvas - offsetof(ColorImageView, canvas));
}

static SDL_Surface *get_image(const ColorImageView *view) {
	return view->images[view->shown_image];
}

// 图片等比例放到最大并居中，光谱占满。
static SDL_FRect get_image_frame(const ColorImageView *view) {
	const View *canvas = &view->canvas;
	const SDL_Surface *image = get_image(view);
	if (!image) return (SDL_FRect){canvas->x, canvas->y, canvas->width, canvas->height};
	const float scale = SDL_min(canvas->width / (float)image->w, canvas->height / (float)image->h), width = (float)image->w * scale, height = (float)image->h * scale;
	return (SDL_FRect){canvas->x + (canvas->width - width) / 2, canvas->y + (canvas->height - height) / 2, width, height};
}

// MARK: ---颜色---
// 从上到下为色相，左半边混合白色，右半边混合黑色。
static SDL_Color get_spectrum_color(SDL_FPoint point) {
	static const SDL_Color hues[] = {{255, 0, 0, 255}, {255, 255, 0, 255}, {0, 255, 0, 255}, {0, 255, 255, 255}, {0, 0, 255, 255}, {255, 0, 255, 255}, {255, 0, 0, 255}};
	const float at = point.y * 6, part = at - SDL_floorf(at), side = SDL_fabsf(point.x * 2 - 1), edge = point.x < 0.5f ? 255 : 0;
	const int index = SDL_clamp((int)at, 0, 5);
	const SDL_Color *first = &hues[index], *last = &hues[index + 1];
	const float parts[] = {(float)first->r + (float)(last->r - first->r) * part, (float)first->g + (float)(last->g - first->g) * part, (float)first->b + (float)(last->b - first->b) * part};
	Uint8 result[3];
	for (int i = 0; i < 3; i++) result[i] = (Uint8)SDL_lroundf(parts[i] + (edge - parts[i]) * side);
	return (SDL_Color){result[0], result[1], result[2], 255};
}

static SDL_Color get_color(const ColorImageView *view) {
	SDL_Surface *image = get_image(view);
	if (!image) return get_spectrum_color(view->point);
	SDL_Color color = {0, 0, 0, 255};
	SDL_ReadSurfacePixel(image, SDL_min((int)(view->point.x * (float)image->w), image->w - 1), SDL_min((int)(view->point.y * (float)image->h), image->h - 1), &color.r, &color.g, &color.b, &color.a);
	color.a = 255;
	return color;
}

// MARK: ---绘制---
static bool SDLCALL draw_canvas(const View *canvas, ViewDrawContext *ctx) {
	static const Gradient hues = {.end = {0, 1}, .stop_count = 7, .stops = {
		{{255, 0, 0, 255}, 0}, {{255, 255, 0, 255}, 0}, {{0, 255, 0, 255}, 0}, {{0, 255, 255, 255}, 0}, {{0, 0, 255, 255}, 0}, {{255, 0, 255, 255}, 0}, {{255, 0, 0, 255}, 0}
	}};
	static const Gradient light = {.end = {0.5f, 0}, .stop_count = 2, .stops = {{{255, 255, 255, 255}, 0}, {{255, 255, 255, 0}, 1}}};
	static const Gradient dark = {.start = {0.5f, 0}, .end = {1, 0}, .stop_count = 2, .stops = {{{0, 0, 0, 0}, 0}, {{0, 0, 0, 255}, 1}}};
	const ColorImageView *view = from_canvas(canvas);
	const SDL_FRect frame = get_image_frame(view);
	SDL_Surface *image = get_image(view);
	ViewDrawContext inner = *ctx;
	if (!view_clip_to_bounds(canvas, &inner)) return false;
	if (image && !image_draw_surface(&inner, image, frame, (SDL_FRect){0, 0, 1, 1})) return false;
	for (int i = 0; !image && i < 3; i++) {
		const Gradient *const layers[] = {&hues, &light, &dark};
		const View layer = {.x = frame.x, .y = frame.y, .width = frame.w, .height = frame.h, .opacity = 1, .background = background_gradient(layers[i])};
		if (!view_draw_background(&layer, &inner)) return false;
	}
	if (view->is_target) {
		const View ring = {.x = canvas->x, .y = canvas->y, .width = canvas->width, .height = canvas->height, .opacity = 1, .corner_radius = canvas->corner_radius, .border = {.width = 2, .color = COLOR_ACCENT}};
		if (!view_draw_background(&ring, ctx)) return false;
	}
	if (view->point.x < 0) return true;
	const SDL_Color color = get_color(view);
	const float luminance = (float)color.r * 0.3f + (float)color.g * 0.59f + (float)color.b * 0.11f;
	const SDL_Color ink = luminance > 110 ? (SDL_Color){0, 0, 0, 160} : (SDL_Color){255, 255, 255, 200};
	const SDL_FPoint at = {frame.x + view->point.x * frame.w, frame.y + view->point.y * frame.h};
	const View ring = {.x = at.x - 5.5f, .y = at.y - 5.5f, .width = 11, .height = 11, .opacity = 1, .corner_radius = {5.5f, 5.5f, 5.5f, 5.5f}, .border = {.width = 1, .color = ink}};
	return view_draw_background(&ring, &inner) && control_draw_shape((SDL_FRect){at.x - 7.5f, at.y - 0.5f, 15, 1}, 0, ink, &inner) && control_draw_shape((SDL_FRect){at.x - 0.5f, at.y - 7.5f, 1, 15}, 0, ink, &inner);
}

static const ViewClass canvas_class = {.draw_content = draw_canvas};

// MARK: ---图片---
static void show_image(ColorImageView *view, int index) {
	view->shown_image = SDL_clamp(index, 0, view->image_count - 1);
	view->point = (SDL_FPoint){-1, -1};
	pop_up_button_select_index(view->groups, view->shown_image);
	view_set_needs_display(&view->base);
}

static bool add_image(ColorImageView *view, const char *name, SDL_Surface *image) {
	SDL_Surface **grown = SDL_realloc(view->images, (size_t)(view->image_count + 1) * sizeof *grown);
	if (!grown) return false;
	view->images = grown;
	grown[view->image_count++] = image;
	pop_up_button_add_item(view->groups, name);
	return true;
}

bool color_image_view_add_image(ColorImageView *view, const char *name, SDL_Surface *image) {
	if (!image || image->w <= 0 || image->h <= 0) return SDL_SetError("Missing image");
	const float scale = SDL_min((float)IMAGE_SIZE_LIMIT / (float)SDL_max(image->w, image->h), 1);
	SDL_Surface *copy = scale < 1 ? SDL_ScaleSurface(image, SDL_max((int)((float)image->w * scale), 1), SDL_max((int)((float)image->h * scale), 1), SDL_SCALEMODE_LINEAR) : SDL_DuplicateSurface(image);
	if (!copy || !add_image(view, name, copy)) {
		SDL_DestroySurface(copy);
		return false;
	}
	show_image(view, view->image_count - 1);
	return true;
}

void color_image_view_clear_point(ColorImageView *view) {
	view->point = (SDL_FPoint){-1, -1};
	view_set_needs_display(&view->base);
}

static bool open_file(ColorImageView *view, const char *path) {
	SDL_Surface *image = path ? IMG_Load(path) : NULL;
	if (!image) return false;
	const char *name = path;
	for (const char *p = path; *p; p++) if (*p == '/' || *p == '\\') name = p + 1;
	const bool added = color_image_view_add_image(view, name, image);
	SDL_DestroySurface(image);
	return added;
}

static void SDLCALL open_chosen(FilePanel *panel, const char *const *paths, int count, void *context) {
	(void)panel;
	for (int i = 0; i < count; i++) open_file(context, paths[i]);
}

static void SDLCALL release_view(void *context) {
	view_release(&((ColorImageView *)context)->base);
}

static void SDLCALL choose_file(Button *button, void *context) {
	(void)context;
	ColorImageView *view = TO_VIEW(button->base.parent, ColorImageView);
	FilePanel *panel = file_panel_create(FILE_PANEL_OPEN);
	if (!panel) return;
	panel->allows_multiple_selection = true;
	file_panel_add_type(panel, prefers_chinese() ? "图片" : "Images", "png;jpg;jpeg;gif;bmp;webp;tif;tiff;avif;heic");
	view_retain(&view->base); // 选择的途中可能关闭颜色面板
	file_panel_show(panel, window_find(view_get_window(&view->base)), open_chosen, view, release_view);
	file_panel_release(panel);
}

static void SDLCALL change_image(PopUpButton *button) {
	show_image(TO_VIEW(button->base.parent, ColorImageView), pop_up_button_get_selected_index(button));
}

// MARK: ---响应---
static void SDLCALL canvas_touch_moved(View *canvas, Touch *touch) {
	ColorImageView *view = from_canvas(canvas);
	const SDL_FPoint at = touch_get_location(touch, canvas);
	const SDL_FRect frame = get_image_frame(view);
	view->point = (SDL_FPoint){SDL_clamp((at.x - frame.x) / frame.w, 0.0f, 1.0f), SDL_clamp((at.y - frame.y) / frame.h, 0.0f, 1.0f)};
	view_set_needs_display(canvas);
	if (view->on_select) view->on_select(view, get_color(view));
}

static bool SDLCALL canvas_touch_began(View *canvas, Touch *touch) {
	canvas_touch_moved(canvas, touch);
	return true;
}

static bool SDLCALL never_cancel(View *canvas, const Touch *touch, bool vertical) {
	(void)canvas, (void)touch, (void)vertical;
	return false;
}

static DragOperation SDLCALL file_entered(View *canvas, const DraggingInfo *info) {
	from_canvas(canvas)->is_target = true;
	return info->source_operations & DRAG_OPERATION_COPY;
}

static void SDLCALL file_ended(View *canvas, const DraggingInfo *info) {
	(void)info;
	from_canvas(canvas)->is_target = false;
	view_set_needs_display(canvas);
}

static bool SDLCALL perform_drop(View *canvas, const DraggingInfo *info) {
	bool added = false;
	for (int i = 0; i < info->item_count; i++) added |= open_file(from_canvas(canvas), info->items[i].file);
	return added;
}

static const DraggingDestination destination = {.types = DRAG_TYPE_FILE, .entered = file_entered, .exited = file_ended, .ended = file_ended, .perform = perform_drop};
static const ViewResponder canvas_responder = {
	.touch_began = canvas_touch_began, .touch_moved = canvas_touch_moved, .can_cancel_tracking = never_cancel, .accepts_first_mouse = view_always_accepts_first_mouse, .dragging_destination = &destination
};

// MARK: ---LifeCycle---
static Size SDLCALL fitting_size(View *view, float width, float height) {
	(void)view, (void)width, (void)height;
	return (Size){WIDTH, HEIGHT};
}

static bool SDLCALL layout_subviews(View *base, LayoutStep step) {
	ColorImageView *view = TO_VIEW(base, ColorImageView);
	if (step != LAYOUT_POSITION) return true;
	view_layout_in(&view->groups->base, (SDL_FRect){base->x, base->y, base->width - OPEN_WIDTH - OPEN_GAP, view->groups->base.height});
	view_layout_in(&view->open_button->base, (SDL_FRect){base->x + base->width - OPEN_WIDTH, base->y, OPEN_WIDTH, view->groups->base.height});
	view_layout_in(&view->canvas, (SDL_FRect){base->x, base->y + CANVAS_Y, base->width, SDL_max(base->height - CANVAS_Y, 0)});
	return true;
}

static void SDLCALL deinit_view(View *base) {
	ColorImageView *view = TO_VIEW(base, ColorImageView);
	for (int i = 0; i < view->image_count; i++) SDL_DestroySurface(view->images[i]);
	SDL_free(view->images);
	view->images = NULL;
	view->image_count = 0;
}

static const ViewClass image_class = {.fitting_size = fitting_size, .layout_subviews = layout_subviews, .deinit = deinit_view};

ColorImageView *color_image_view_create(void) {
	ColorImageView *view = calloc(1, sizeof *view);
	if (!view) return NULL;
	View *base = &view->base, *canvas = &view->canvas;
	view_init(base);
	base->view_class = &image_class;
	view->groups = pop_up_button_create(false);
	view_init(canvas);
	canvas->view_class = &canvas_class;
	canvas->responder = &canvas_responder;
	canvas->corner_radius = (CornerRadii){CANVAS_RADIUS, CANVAS_RADIUS, CANVAS_RADIUS, CANVAS_RADIUS};
	if (view->groups) {
		view->groups->base.sizing_rule_horizontal = SIZING_RULE_GROW;
		view->groups->on_change = change_image;
		view_add_subview(base, &view->groups->base);
		view_release(&view->groups->base);
	}
	view->open_button = button_create("…");
	if (view->open_button) {
		button_set_action(view->open_button, choose_file, NULL, NULL);
		view_set_tool_tip(&view->open_button->base, prefers_chinese() ? "打开图片…" : "Open Image…");
		view_add_subview(base, &view->open_button->base);
		view_release(&view->open_button->base);
	}
	view_add_subview(base, canvas);
	view_manage_allocation(base);
	if (!view->groups || !view->open_button || !add_image(view, prefers_chinese() ? "光谱" : "Spectrum", NULL)) {
		view_release(base);
		return NULL;
	}
	show_image(view, 0);
	return view;
}
