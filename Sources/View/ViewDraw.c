#include "Foundation/math.h"
#include "Graphics/Renderer.h"
#include "ImageDraw.h"
#include "PathDraw.h"
#include "ViewInternal.h"

// MARK: ---Draw---
// 四个点的外接矩形。
static SDL_FRect get_bounds(const SDL_FPoint points[4]) {
	float x0 = points[0].x, y0 = points[0].y, x1 = x0, y1 = y0;
	for (int i = 1; i < 4; i++) {
		x0 = minf(x0, points[i].x);
		y0 = minf(y0, points[i].y);
		x1 = maxf(x1, points[i].x);
		y1 = maxf(y1, points[i].y);
	}
	return (SDL_FRect){x0, y0, x1 - x0, y1 - y0};
}

SDL_FColor view_resolve_color(const ViewDrawContext *ctx, SDL_Color color) {
	const SDL_Color replaced[] = {COLOR_LABEL, COLOR_TEXT}; // MSVC 不能用它们初始化静态变量
	for (size_t i = 0; ctx->label_color.a && i < SDL_arraysize(replaced); i++) {
		if (SDL_memcmp(&color, &replaced[i], sizeof color) == 0) {
			color = ctx->label_color;
			break;
		}
	}
	SDL_FColor components = color_get_components(color, ctx->dark);
	if (color_is_wide(components)) ctx->renderer->list.has_deep_color = true;
	return components;
}

static void color_to_float(const ViewDrawContext *ctx, float out[4], SDL_Color color) {
	SDL_FColor components = view_resolve_color(ctx, color);
	SDL_memcpy(out, &components, 4 * sizeof *out);
}

// 将后续绘制限制在 v 的边框以内。完全不可见时 ctx->clip 为空。
bool view_clip_to_bounds(const View *v, ViewDrawContext *ctx) {
	float inset = v->border.color.a ? SDL_max(0.0f, v->border.width) : 0.0f;
	const CornerRadii *radii = &v->corner_radius;
	bool rounded = radii->top_left > 0 || radii->top_right > 0 ||
		radii->bottom_left > 0 || radii->bottom_right > 0;

	float x = v->x + ctx->offset_x, y = v->y + ctx->offset_y;
	float left = (x + inset) * ctx->scale, right = (x + v->width - inset) * ctx->scale;
	float top = (y + inset) * ctx->scale, bottom = (y + v->height - inset) * ctx->scale;
	// 直角只用裁剪矩形，对齐到最近的像素。圆角的边缘由遮罩处理，矩形只需包住它。
	int x0 = (int)(rounded ? SDL_floorf(left) : SDL_roundf(left));
	int y0 = (int)(rounded ? SDL_floorf(top) : SDL_roundf(top));
	int x1 = (int)(rounded ? SDL_ceilf(right) : SDL_roundf(right));
	int y1 = (int)(rounded ? SDL_ceilf(bottom) : SDL_roundf(bottom));
	SDL_Rect bounds = {x0, y0, x1 - x0, y1 - y0}, clip;
	if (!SDL_GetRectIntersection(&ctx->clip, &bounds, &clip)) {
		ctx->clip = (SDL_Rect){0};
		return true;
	}
	ctx->clip = clip;
	if (!rounded) return true;

	ClipMask mask = {
		.rect = {x, y, v->width, v->height},
		.corner_radius = {radii->top_left, radii->top_right, radii->bottom_right, radii->bottom_left},
		.inset = inset
	};
	return render_list_add_mask(&ctx->renderer->list, mask, &ctx->mask);
}

bool view_is_visible(const ViewDrawContext *ctx, SDL_FRect bounds) {
	const SDL_Rect *clip = &ctx->clip;
	return bounds.x < (float)(clip->x + clip->w) && bounds.x + bounds.w > (float)clip->x &&
		bounds.y < (float)(clip->y + clip->h) && bounds.y + bounds.h > (float)clip->y;
}

static bool append_shadow(const View *v, const ViewDrawContext *ctx, float opacity) {
	RenderList *list = &ctx->renderer->list;
	float x = v->x + ctx->offset_x, y = v->y + ctx->offset_y;
	float blur = SDL_max(0.0f, v->shadow.radius);
	SDL_FRect bounds = {
		(x + v->shadow.offset_x - blur) * ctx->scale, (y + v->shadow.offset_y - blur) * ctx->scale,
		(v->width + blur * 2) * ctx->scale, (v->height + blur * 2) * ctx->scale
	};
	if (!view_is_visible(ctx, bounds)) return true;
	ShadowInstance *items = render_list_reserve(list->shadows, list->shadow_count + 1,
		&list->shadow_capacity, sizeof(ShadowInstance));
	if (!items) return false;
	list->shadows = items;
	Uint32 index = list->shadow_count++;
	ShadowInstance *shadow = &items[index];
	*shadow = (ShadowInstance){
		.rect = {x, y, v->width, v->height},
		.corner_radius = {
			v->corner_radius.top_left,
			v->corner_radius.top_right,
			v->corner_radius.bottom_right,
			v->corner_radius.bottom_left
		},
		.blur_radius = blur,
		.offset = {v->shadow.offset_x, v->shadow.offset_y},
		.opacity = opacity * SDL_clamp(v->shadow.opacity, 0.0f, 1.0f)
	};
	color_to_float(ctx, shadow->color, v->shadow.color);
	return render_list_append(list, (DrawCommand){
		.kind = DRAW_SHADOW, .first = index, .count = 1, .clip = ctx->clip, .mask = ctx->mask
	}, bounds);
}

_Static_assert((int)GRADIENT_MAX_STOPS == (int)GRADIENT_DATA_STOPS, "gradient stops");

// 返回渐变编号，失败时返回 0。
static Uint32 append_gradient(const ViewDrawContext *ctx, const Gradient *gradient) {
	RenderList *list = &ctx->renderer->list;
	int count = gradient->stop_count;
	if (!gradient_validate(gradient)) return 0;
	GradientData data = {
		.start = {gradient->start.x, gradient->start.y}, .end = {gradient->end.x, gradient->end.y},
		.radial = gradient->type == GRADIENT_RADIAL, .count = (Uint32)count, .wide = gradient_is_wide(gradient, ctx->dark)
	};
	for (int i = 0; i < count; i++) {
		data.positions[i] = gradient_get_position(gradient, i);
		SDL_FColor color = view_resolve_color(ctx, gradient->stops[i].color);
		if (data.wide) color = color_to_p3(color);
		SDL_memcpy(data.colors[i], &color, sizeof data.colors[i]);
	}
	return render_list_add_gradient(list, &data, (const char *)gradient + ctx->dark); // 同一个渐变在两种外观下不同
}

static const Gradient *get_gradient(const View *v) {
	return v->background.type == BACKGROUND_GRADIENT ? v->background.gradient : NULL;
}

static bool append_view(const View *v, const ViewDrawContext *ctx, float opacity, DrawKind kind) {
	RenderList *list = &ctx->renderer->list;
	float x = v->x + ctx->offset_x, y = v->y + ctx->offset_y;
	SDL_FRect bounds = {x * ctx->scale, y * ctx->scale, v->width * ctx->scale, v->height * ctx->scale};
	if (!view_is_visible(ctx, bounds)) return true;
	Uint32 gradient = 0;
	if (get_gradient(v)) {
		gradient = append_gradient(ctx, get_gradient(v));
		if (!gradient) return false;
	}
	ViewInstance *items = render_list_reserve(list->views, list->view_count + 1,
		&list->view_capacity, sizeof(ViewInstance));
	if (!items) return false;
	list->views = items;
	Uint32 index = list->view_count++;
	ViewInstance *view = &items[index];
	*view = (ViewInstance){
		.rect = {x, y, v->width, v->height},
		.corner_radius = {
			v->corner_radius.top_left,
			v->corner_radius.top_right,
			v->corner_radius.bottom_right,
			v->corner_radius.bottom_left
		},
		.border_width = SDL_max(0.0f, v->border.width),
		.opacity = opacity, .gradient = gradient
	};
	color_to_float(ctx, view->color, v->background.type == BACKGROUND_COLOR ? v->background.color : (SDL_Color){0});
	color_to_float(ctx, view->border_color, v->border.color);
	return render_list_append(list, (DrawCommand){
		.kind = kind, .first = index, .count = 1, .clip = ctx->clip, .mask = ctx->mask
	}, bounds);
}

// 限制在圆角矩形以内。不透明的边框会盖住下面的内容，到边框的中间为止，边缘才不会露出颜色。
// adds 为真时与边框相加，所以到边框的内侧为止。
static bool clip_to_outline(const View *v, ViewDrawContext *ctx, bool adds) {
	View part = *v;
	SDL_Color color = color_resolve(v->border.color, ctx->dark);
	bool bordered = v->border.width > 0 && color.a;
	part.border.width = !bordered || (color.a < 255 && !adds) ? 0 : adds ? v->border.width : v->border.width / 2;
	return view_clip_to_bounds(&part, ctx);
}

// 着色器只有线性和径向，角向的渐变由许多三角形组成，再按圆角裁剪，边框画在上面。
static bool append_conic(const View *v, const ViewDrawContext *ctx, float opacity, DrawKind kind) {
	SDL_Surface *white = renderer_get_white(ctx->renderer);
	if (!white) return false;
	bool bordered = v->border.width > 0 && v->border.color.a, adds = kind == DRAW_VIEW_ADD;
	View part = *v;
	ViewDrawContext inner = *ctx;
	inner.opacity = opacity;
	SDL_FRect rect = {v->x + ctx->offset_x, v->y + ctx->offset_y, v->width, v->height};
	if (!clip_to_outline(v, &inner, adds)) return false;
	if (!SDL_RectEmpty(&inner.clip) && !image_draw_mask_gradient(&inner, white, rect, get_gradient(v), rect, adds)) return false;
	if (!bordered) return true;
	part.border = v->border;
	part.background = (Background){0};
	return append_view(&part, ctx, opacity, kind);
}

static bool append_fill(const View *v, const ViewDrawContext *ctx, float opacity, DrawKind kind) {
	const Gradient *gradient = get_gradient(v);
	return gradient && gradient->type == GRADIENT_CONIC ? append_conic(v, ctx, opacity, kind) : append_view(v, ctx, opacity, kind);
}

static bool append_background(const View *v, const ViewDrawContext *ctx, float opacity) {
	float weights[GRADIENT_TYPE_COUNT];
	const Gradient *gradients = animation_get_gradients(v, get_gradient(v), weights);
	if (!gradients) return append_fill(v, ctx, opacity, DRAW_VIEW);

	// 从一种类型变为另一种的途中，都画出来，乘以各自的比例后相加。
	RenderList *list = &ctx->renderer->list;
	RenderGroup group = {.opacity = opacity, .scale = ctx->scale, .in_transform = ctx->transformed};
	if (!render_list_begin_group(list, group, ctx->clip, ctx->mask)) return false;
	ViewDrawContext inner = *ctx;
	inner.mask = 0;
	for (int i = 0; i < GRADIENT_TYPE_COUNT; i++) {
		View part = *v;
		part.background = background_gradient(&gradients[i]);
		if (weights[i] > 0 && !append_fill(&part, &inner, weights[i], DRAW_VIEW_ADD)) return false;
	}
	render_list_end_group(list, NULL);
	return true;
}

static bool has_inner_shadow(const View *v) {
	return v->width > 0 && v->height > 0 && v->inner_shadow.opacity > 0 && v->inner_shadow.color.a;
}

// 使用 ViewInstance，border_color 改为偏移和模糊的距离。
static bool append_inner_shadow(const View *v, const ViewDrawContext *ctx, float opacity) {
	const Shadow *shadow = &v->inner_shadow;
	View part = *v;
	part.background = background_color(shadow->color);
	Uint32 count = ctx->renderer->list.view_count;
	if (!append_view(&part, ctx, opacity * SDL_clamp(shadow->opacity, 0.0f, 1.0f), DRAW_INNER_SHADOW)) return false;
	if (ctx->renderer->list.view_count == count) return true; // 看不见
	SDL_memcpy(ctx->renderer->list.views[count].border_color, (float[4]){shadow->offset_x, shadow->offset_y, SDL_max(0, shadow->radius)}, 4 * sizeof(float));
	return true;
}

bool view_draw_shadow(const View *v, ViewDrawContext *ctx) {
	return append_shadow(v, ctx, ctx->opacity * SDL_clamp(v->opacity, 0.0f, 1.0f));
}

bool view_draw_background(const View *v, ViewDrawContext *ctx) {
	return append_background(v, ctx, ctx->opacity * SDL_clamp(v->opacity, 0.0f, 1.0f));
}

static bool has_shadow(const View *v) {
	return v->width > 0 && v->height > 0 && v->shadow.opacity > 0 && v->shadow.color.a;
}

static bool has_background(const View *v) {
	bool colored = v->background.type == BACKGROUND_COLOR && v->background.color.a;
	return v->width > 0 && v->height > 0 && (colored || get_gradient(v) || (v->border.width > 0 && v->border.color.a));
}

// 完全透明的视图仍然响应点击，但不需要绘制。
static bool is_invisible(const View *v) {
	return v->opacity <= 0 || view_is_hidden(v) || view_shows_nothing(v);
}

// 只显示一部分，需要画完之后再处理。
static bool is_masked(const View *v) {
	return v->clip_path || v->mask_gradient;
}

bool view_has_filters(const View *view) {
	return view->content_filters.count > 0 || view->blur_radius > 0;
}

FilterEffect view_get_filter_effect(const View *view, bool dark) {
	FilterEffect effect = filter_resolve(view->content_filters, dark);
	float radius = maxf(0, view->blur_radius);
	effect.blur = SDL_sqrtf(effect.blur * effect.blur + radius * radius); // 模糊两次，相当于一次更宽的
	return effect;
}

// 动画途中的滤镜由动画提供。
static FilterEffect get_filter(const View *v, bool dark) {
	FilterEffect effect;
	return animation_get_filter(v, &effect) ? effect : view_get_filter_effect(v, dark);
}

// 滤镜会改变画面。动态颜色在两种外观下可能不同，都要检查。
static bool has_filter(const View *v) {
	FilterEffect effect;
	if (!view_has_filters(v) && !animation_get_filter(v, &effect)) return false;
	FilterEffect light = get_filter(v, false), dark = get_filter(v, true);
	return !filter_is_identity(&light) || !filter_is_identity(&dark);
}

// 阴影需要按画出的内容计算。
static bool casts_content_shadow(const View *v) {
	return (v->shadow.follows_content || is_masked(v) || has_filter(v)) && v->shadow.opacity > 0 && v->shadow.color.a;
}

static const GlassEffect *get_glass(const View *view) {
	return view->background.type == BACKGROUND_GLASS ? view->background.glass : NULL;
}

static bool merges_glass(const View *view) {
	return view->background.type == BACKGROUND_GLASS_GROUP;
}

// 需要取出后面的画面。
static bool has_backdrop(const View *view) {
	return view->background.type >= BACKGROUND_MATERIAL && view->background.type != BACKGROUND_MATERIAL_BEHIND_WINDOW;
}

static bool shows_desktop(const View *view) {
	return view->background.type == BACKGROUND_MATERIAL_BEHIND_WINDOW && view->width > 0 && view->height > 0;
}

// 子树会画出几层内容。达到 2 层就可能互相重叠，不必继续数。
static int count_layers(const View *v) {
	if (is_invisible(v)) return 0;
	const ViewClass *view_class = view_get_class(v);
	int layers = has_shadow(v) + shows_desktop(v) + has_background(v) + has_inner_shadow(v) + has_backdrop(v) + (v->is_first_responder && v->shows_focus_ring) + (view_class->draw_above != NULL); // 滚动条会盖住内容
	if (v->width > 0 && v->height > 0 && view_class->draw_content) {
		// 普通文字和图片只有一层，富文本有背景和下划线，自定义内容可能自行叠加多层。
		layers += view_class->draws_single_layer ? 1 : 2;
	}
	for (const View *child = v->first_child; child && layers < 2; child = child->next_sibling)
		layers += count_layers(child);
	for (const View *child = animation_first_leaving(v); child && layers < 2; child = child->next_sibling)
		layers += count_layers(child);
	return layers;
}

// MARK: ---Culling---
static const SDL_FRect unlimited_bounds = {-1e9f, -1e9f, 2e9f, 2e9f};

static bool is_empty_bounds(SDL_FRect bounds) {
	return bounds.w < 0;
}

static SDL_FRect unite_bounds(SDL_FRect a, SDL_FRect b) {
	if (is_empty_bounds(a)) return b;
	if (is_empty_bounds(b)) return a;
	float x = minf(a.x, b.x), y = minf(a.y, b.y);
	return (SDL_FRect){x, y, maxf(a.x + a.w, b.x + b.w) - x, maxf(a.y + a.h, b.y + b.h) - y};
}

// 不知道会画到哪里，或者必须画的视图。
static bool has_unknown_bounds(const View *view) {
	if (view->is_first_responder || animation_is_active(view)) return true; // 输入框绘制时才会打开输入法
	const ViewClass *view_class = view_get_class(view);
	return view_class->draw_content && !view_class->get_drawn_bounds && !view->clip_to_bounds && !view->mask_gradient;
}

bool SDLCALL view_draws_nearby(const View *view, SDL_FRect *bounds) {
	(void)view;
	(void)bounds;
	return true;
}

// 计算自己连同子视图画出的范围，坐标与 view 的 x、y 相同，宽度小于 0 表示什么也没有。
static SDL_FRect measure_bounds(View *view) {
	if (view_is_drawing_to_screen()) view_update_displayed(view); // 存成图片不算显示过
	const ViewClass *view_class = view_get_class(view);
	SDL_FRect bounds = {view->x, view->y, view->width, view->height};
	if (view_class->draw_content) {
		// 笔画、输入框的边框等可能略微超出视图。
		float outset = 8 + view->height / 2;
		bounds = (SDL_FRect){bounds.x - outset, bounds.y - outset, bounds.w + outset * 2, bounds.h + outset * 2};
	}
	bool known = !view_class->get_drawn_bounds || view_class->get_drawn_bounds(view, &bounds);
	if (has_shadow(view) && !casts_content_shadow(view)) {
		float blur = maxf(0, view->shadow.radius);
		bounds = unite_bounds(bounds, (SDL_FRect){
			view->x + view->shadow.offset_x - blur, view->y + view->shadow.offset_y - blur, view->width + blur * 2, view->height + blur * 2
		});
	}
	SDL_FPoint shift = animation_get_shift(view);
	float scale = view_get_content_magnification(view).scale;
	for (View *child = view->first_child; child; child = child->next_sibling) {
		SDL_FRect inner = measure_bounds(child);
		if (view->clip_to_bounds || view->mask_gradient || is_empty_bounds(inner)) continue;
		SDL_FPoint corner = view_from_content(view, (SDL_FPoint){inner.x + child->shift.x, inner.y + child->shift.y});
		bounds = unite_bounds(bounds, (SDL_FRect){corner.x + shift.x, corner.y + shift.y, inner.w * scale, inner.h * scale});
	}
	if (view_has_filters(view)) {
		float blur = get_filter(view, false).blur * 3; // 再远就看不出来了
		bounds = (SDL_FRect){bounds.x - blur, bounds.y - blur, bounds.w + blur * 2, bounds.h + blur * 2};
	}
	if (casts_content_shadow(view)) {
		float blur = maxf(0, view->shadow.radius) * 1.2f + 2; // 略大于圆角矩形的阴影
		bounds = unite_bounds(bounds, (SDL_FRect){
			bounds.x + view->shadow.offset_x - blur, bounds.y + view->shadow.offset_y - blur, bounds.w + blur * 2, bounds.h + blur * 2
		});
	}
	if (is_invisible(view)) {
		bounds = (SDL_FRect){.w = -1};
	} else if (!known || has_unknown_bounds(view)) {
		bounds = unlimited_bounds;
	} else if (view_has_transform(view)) {
		SDL_FPoint corners[4], anchor = view_get_anchor(view);
		TransformMatrix matrix = view_get_matrix(view);
		bool visible = true;
		for (int i = 0; i < 4; i++) {
			SDL_FPoint point = {bounds.x + (i & 1 ? bounds.w : 0) - anchor.x, bounds.y + (i & 2 ? bounds.h : 0) - anchor.y};
			visible &= transform_apply(&matrix, point, &corners[i]);
			corners[i] = (SDL_FPoint){anchor.x + corners[i].x, anchor.y + corners[i].y};
		}
		bounds = visible ? get_bounds(corners) : unlimited_bounds; // 有的部分在观看者身后
	} else {
		bounds.x += view->transform.translation.x;
		bounds.y += view->transform.translation.y;
	}
	return view->internal.drawn_bounds = bounds;
}

// 整个视图都在屏幕或裁剪范围以外。多留 2 个像素，用于取整和平滑边缘。
static bool is_out_of_sight(const View *view, const ViewDrawContext *ctx) {
	SDL_FRect bounds = view->internal.drawn_bounds;
	if (is_empty_bounds(bounds)) return true;
	bounds = (SDL_FRect){
		(bounds.x + ctx->offset_x) * ctx->scale - 2, (bounds.y + ctx->offset_y) * ctx->scale - 2,
		bounds.w * ctx->scale + 4, bounds.h * ctx->scale + 4
	};
	ViewDrawContext window = *ctx;
	window.clip = ctx->limit;
	return !view_is_visible(ctx, bounds) || !view_is_visible(&window, bounds);
}

static bool draw_leaving(const View *view, ViewDrawContext *ctx) {
	for (const View *child = animation_first_leaving(view); child; child = child->next_sibling) {
		if (!view_draw_tree(child, ctx)) return false;
	}
	return true;
}

// 依次绘制背景、自己的内容和子视图。ctx->opacity 已包含当前节点。
static SDL_FPoint to_window(const ViewDrawContext *ctx, SDL_FPoint point) {
	transform_apply(&ctx->to_window, point, &point);
	return point;
}

// 视图在当前画布中的像素，向外取整。
static SDL_Rect get_pixel_rect(const View *view, const ViewDrawContext *ctx, float outset) {
	float left = (view->x + ctx->offset_x - outset) * ctx->scale, top = (view->y + ctx->offset_y - outset) * ctx->scale;
	SDL_Rect rect = {.x = (int)SDL_floorf(left), .y = (int)SDL_floorf(top)};
	rect.w = (int)SDL_ceilf(left + (view->width + outset * 2) * ctx->scale) - rect.x;
	rect.h = (int)SDL_ceilf(top + (view->height + outset * 2) * ctx->scale) - rect.y;
	return rect;
}

// region 的四个角在窗口中的位置，0–1。
static void get_window_corners(const ViewDrawContext *ctx, SDL_Rect region, SDL_FPoint corners[4]) {
	int width = 1, height = 1;
	renderer_get_output_size(ctx->renderer, &width, &height);
	for (int i = 0; i < 4; i++) {
		SDL_FPoint pixel = to_window(ctx, (SDL_FPoint){
			(float)(region.x + (i & 1 ? region.w : 0)) / ctx->scale, (float)(region.y + (i & 2 ? region.h : 0)) / ctx->scale
		});
		corners[i] = (SDL_FPoint){pixel.x / (float)SDL_max(width, 1), pixel.y / (float)SDL_max(height, 1)};
	}
}

static SDL_Window *get_top_window(SDL_Window *window) {
	for (SDL_Window *parent; (parent = SDL_GetWindowParent(window));) window = parent;
	return window;
}

bool view_window_is_active(const ViewDrawContext *ctx) {
	Renderer *renderer = ctx->renderer;
	renderer->list.follows_window_state = true;
	SDL_Window *window = renderer->owner ? renderer->owner->window : renderer->window; // 存成图片时与窗口中的样子相同
	if (!window || SDL_GetWindowFlags(window) & SDL_WINDOW_INPUT_FOCUS) return true;
	SDL_Window *focus = SDL_GetKeyboardFocus(); // 列表和弹出框等小窗口，与所属的窗口一起激活
	return focus && get_top_window(focus) == get_top_window(window);
}

// 系统把模糊后的桌面画在整个窗口的下面，我们在窗口的内容上挖一个洞露出它。画到离屏纹理时挖不到窗口。
static bool can_punch(const ViewDrawContext *ctx) {
	const RenderList *list = &ctx->renderer->list;
	return !list->current_group && !ctx->transformed && list->window_backdrop_count < MAX_WINDOW_BACKDROPS && renderer_shows_desktop(ctx->renderer);
}

static SDL_FColor get_opaque(SDL_FColor color, SDL_FColor tint) {
	return color.a > 0 ? color : (SDL_FColor){tint.r, tint.g, tint.b, 1};
}

// 透出桌面，不能透出时画不透明的颜色。
static bool append_desktop(const View *view, const ViewDrawContext *ctx, float opacity) {
	const Material *material = material_resolve(view->background.material, ctx->dark);
	bool active = view_window_is_active(ctx), punched = ctx->punched == view;
	SDL_FColor opaque = get_opaque(active ? material->opaque : material->inactive.color, material->tint);
	View part = {
		.x = view->x, .y = view->y, .width = view->width, .height = view->height, .corner_radius = view->corner_radius,
		.background = background_color(color_create_temporary(opaque))
	};
	if (!punched && !can_punch(ctx)) return append_view(&part, ctx, opacity, DRAW_VIEW);
	RenderList *list = &ctx->renderer->list;
	Uint32 index = list->view_count;
	if (!append_view(&part, ctx, opacity, DRAW_VIEW_ERASE)) return false;
	SDL_Rect region = get_pixel_rect(view, ctx, 0);
	bool visible = list->view_count > index && SDL_GetRectIntersection(&region, &ctx->clip, &region) && SDL_GetRectIntersection(&region, &ctx->limit, &region);
	if (punched || !visible) return true;
	WindowBackdrop backdrop = {.view = index, .system = {
		.frame = {(float)region.x / ctx->scale, (float)region.y / ctx->scale, (float)region.w / ctx->scale, (float)region.h / ctx->scale},
		.blur = material->blur, .saturation = material->saturation, .tint = material->tint,
		.darkest = material->darkest, .brightest = material->brightest, .wallpaper = material->wallpaper
	}};
	if (!active) backdrop.system = (SystemBackdrop){.frame = backdrop.system.frame, .saturation = 1, .tint = opaque, .brightest = 1, .wallpaper = material->inactive.wallpaper};
	list->window_backdrops[list->window_backdrop_count++] = backdrop;
	return true;
}

// 一起画的几块液态玻璃，位置包括 ctx 的 offset。
typedef struct GlassGroup {
	const View *views[LIQUID_MAX_SHAPES];
	SDL_FPoint offsets[LIQUID_MAX_SHAPES];
	int count;
} GlassGroup;

// 自己画完之后还要整体处理，里面的液态玻璃不能与外面的合并。
static bool is_separate(const View *view) {
	return view_has_transform(view) || is_masked(view) || has_filter(view);
}

// 找到里面的液态玻璃，超过 LIQUID_MAX_SHAPES 的单独绘制。
static void collect_glass(const View *view, SDL_FPoint offset, GlassGroup *group) {
	if (view_get_content_magnification(view).scale != 1) return; // 放大的内容画在离屏纹理中
	SDL_FPoint shift = animation_get_shift(view), origin = view->bounds_origin;
	offset = (SDL_FPoint){offset.x + shift.x - origin.x, offset.y + shift.y - origin.y};
	for (const View *child = view->first_child; child; child = child->next_sibling) {
		if (is_invisible(child) || is_separate(child)) continue;
		SDL_FPoint moved = {offset.x + child->transform.translation.x, offset.y + child->transform.translation.y};
		if (get_glass(child) && group->count < LIQUID_MAX_SHAPES) {
			group->views[group->count] = child;
			group->offsets[group->count++] = moved;
		} else {
			collect_glass(child, moved, group);
		}
	}
}

// 已经由外层的 BACKGROUND_GLASS_GROUP 画好。
static bool is_merged_glass(const View *view) {
	const View *group = view->parent;
	for (; group && !merges_glass(group); group = group->parent) {
		if (is_separate(group)) return false;
	}
	if (!group || !get_glass(view) || is_separate(view)) return false;
	GlassGroup merged = {0};
	collect_glass(group, (SDL_FPoint){0}, &merged);
	for (int i = 0; i < merged.count; i++) {
		if (merged.views[i] == view) return true;
	}
	return false;
}

// 按下时略微放大。x 和 y 为视图在当前画布中的位置。
static SDL_FRect get_glass_rect(const View *view, float x, float y) {
	float scale = get_glass(view)->press.scale, dx = view->width * scale / 2, dy = view->height * scale / 2;
	return (SDL_FRect){x - dx, y - dy, view->width + dx * 2, view->height + dy * 2};
}

static bool add_liquid(const View *view, ViewDrawContext *ctx, Uint32 *glass) {
	GlassGroup group = {.views = {view}, .offsets = {{ctx->offset_x, ctx->offset_y}}, .count = 1};
	if (merges_glass(view)) {
		group.count = 0;
		collect_glass(view, (SDL_FPoint){ctx->offset_x, ctx->offset_y}, &group);
		if (!group.count) return true;
	}
	// 样式以第一块为准，厚度以最大的一块为准。
	GlassEffect own = glass_resolve(*get_glass(group.views[0]));
	const GlassEffect *effect = &own;
	float spacing = merges_glass(view) ? view->background.glass_spacing : 0;
	own.dark |= ctx->dark;
	own.tint_color = color_resolve(own.tint_color, ctx->dark);
	float size = 0;
	GlassItem item = {0};
	LiquidUniform *liquid = &item.liquid;
	for (int i = 0; i < group.count; i++) {
		const View *part = group.views[i];
		const CornerRadii *radii = &part->corner_radius;
		const GlassPress *press = &get_glass(part)->press;
		SDL_FRect rect = get_glass_rect(part, part->x + group.offsets[i].x, part->y + group.offsets[i].y);
		SDL_memcpy(liquid->rects[i], &rect, sizeof rect);
		SDL_memcpy(liquid->radii[i], (float[4]){radii->top_left, radii->top_right, radii->bottom_right, radii->bottom_left}, 4 * sizeof(float));
		for (int k = 0; k < 4; k++) liquid->radii[i][k] *= 1 + press->scale;
		SDL_memcpy(liquid->press[i], (float[4]){rect.x + rect.w / 2 + press->point.x, rect.y + rect.h / 2 + press->point.y, press->glow, press->shade}, 4 * sizeof(float));
		if (press->glow || press->shade) liquid->pressed = 1;
		size = SDL_max(size, SDL_min(part->width, part->height));
		SDL_Rect pixels = get_pixel_rect(&(View){.x = rect.x, .y = rect.y, .width = rect.w, .height = rect.h}, &(ViewDrawContext){.scale = ctx->scale}, spacing / 4);
		if (i) SDL_GetRectUnion(&item.bounds, &pixels, &item.bounds);
		else item.bounds = pixels;
	}
	GlassValues values = glass_get_values(effect, size, size, view_window_is_active(ctx));
	SDL_Rect visible;
	const int rim = (int)SDL_ceilf(values.rim_width * ctx->scale); // 暗边在玻璃的外面
	item.bounds = (SDL_Rect){item.bounds.x - rim, item.bounds.y - rim, item.bounds.w + rim * 2, item.bounds.h + rim * 2};
	if (!SDL_GetRectIntersection(&item.bounds, &ctx->limit, &item.bounds) || !SDL_GetRectIntersection(&item.bounds, &ctx->clip, &visible)) return true;
	glass_get_tint(effect->tint_color, effect->dark, &liquid->tint_low, &liquid->tint);
	liquid->count = (float)group.count;
	liquid->smoothness = spacing;
	liquid->pixels = ctx->scale;
	liquid->opacity = ctx->opacity;
	SDL_memcpy(&liquid->refraction, &values.refraction, offsetof(GlassValues, thickness) - offsetof(GlassValues, refraction));
	liquid->prepared = effect->style == GLASS_STYLE_REGULAR && values.blur_near > 0.4f; // 小块的几乎不模糊，需要清楚的画面
	liquid->thickness = values.thickness;
	liquid->damping = values.damping;
	liquid->rim_width = values.rim_width;
	liquid->rim_threshold = values.rim_threshold;
	liquid->rim_curve = values.rim_curve;
	liquid->rim_shade = values.rim_shade;
	// 模糊会用到周围的画面，所以多取一圈。
	int margin = (int)SDL_ceilf(GLASS_FROST_BLUR * 2 * ctx->scale);
	item.region = (SDL_Rect){item.bounds.x - margin, item.bounds.y - margin, item.bounds.w + margin * 2, item.bounds.h + margin * 2};
	SDL_GetRectIntersection(&item.region, &ctx->limit, &item.region);
	if (ctx->scale >= 2) { // 取一半的精度，宽和高为偶数时，边缘的像素才是完整的
		item.region.w -= item.region.w > 1 && item.region.w % 2;
		item.region.h -= item.region.h > 1 && item.region.h % 2;
	}
	SDL_FPoint corners[4];
	get_window_corners(ctx, item.region, corners);
	const float sigma[2] = {GLASS_BLUR * ctx->scale, GLASS_FROST_BLUR * ctx->scale};
	return renderer_add_liquid(ctx->renderer, item, sigma, corners, glass);
}

// 取出现在的画面并模糊，在画阴影之前调用。glass 返回编号，从 1 开始，看不见时为 0。
static bool capture_backdrop(const View *view, ViewDrawContext *ctx, Uint32 *glass) {
	*glass = 0;
	const GlassEffect *effect = get_glass(view);
	const Material *material = view->background.type == BACKGROUND_MATERIAL ? material_resolve(view->background.material, ctx->dark) : NULL;
	bool supported = renderer_supports_liquid(ctx->renderer), liquid = supported && (effect || merges_glass(view));
	if (supported && effect && is_merged_glass(view)) return true;
	if (effect && !liquid) material = material_get(MATERIAL_HUD, effect->dark || ctx->dark);
	if (!liquid && !material) return true;
	SDL_Rect region = get_pixel_rect(view, ctx, 0), visible;
	if (!liquid && (!SDL_GetRectIntersection(&region, &ctx->limit, &region) || !SDL_GetRectIntersection(&region, &ctx->clip, &visible))) return true;
	Uint32 index = SDL_MAX_UINT32;
	if (liquid) {
		if (!add_liquid(view, ctx, &index)) return false;
	} else {
		SDL_FPoint corners[4];
		get_window_corners(ctx, region, corners);
		GlassItem item = {
			.region = region, .bounds = region, .saturation = material->saturation, .tint = material->tint,
			.darkest = material->darkest, .brightest = material->brightest
		};
		if (!renderer_add_glass(ctx->renderer, item, material->blur * ctx->scale, corners, ctx->opacity, &index)) return false;
	}
	if (index == SDL_MAX_UINT32) return true;
	*glass = index + 1;
	return render_list_append(&ctx->renderer->list, (DrawCommand){.kind = DRAW_BACKDROP, .first = index, .count = 1}, (SDL_FRect){0});
}

// 液态玻璃自带的阴影，没有设置 shadow 时使用。
static bool append_glass_shadow(const View *view, const ViewDrawContext *ctx) {
	GlassEffect effect = glass_resolve(*get_glass(view));
	effect.dark |= ctx->dark;
	GlassValues values = glass_get_values(&effect, view->width, view->height, view_window_is_active(ctx));
	View part = *view;
	SDL_FRect rect = get_glass_rect(view, view->x, view->y);
	part.x = rect.x;
	part.y = rect.y;
	part.width = rect.w;
	part.height = rect.h;
	// 系统使用正态分布的模糊，换算为相同宽度的 smoothstep。
	part.shadow = (Shadow){.color = {0, 0, 0, 255}, .radius = values.shadow_radius * 1.12f, .offset_y = values.shadow_offset, .opacity = values.shadow_opacity};
	return values.shadow_opacity <= 0 || append_shadow(&part, ctx, ctx->opacity);
}

// 合并的几块玻璃的阴影，都画在整块玻璃的下面，不会落到旁边的玻璃上。
static bool append_merged_shadows(const View *view, const ViewDrawContext *ctx) {
	GlassGroup group = {0};
	collect_glass(view, (SDL_FPoint){ctx->offset_x, ctx->offset_y}, &group);
	for (int i = 0; i < group.count; i++) {
		const View *part = group.views[i];
		ViewDrawContext moved = *ctx;
		moved.offset_x = group.offsets[i].x;
		moved.offset_y = group.offsets[i].y;
		if (!(has_shadow(part) ? append_shadow(part, &moved, ctx->opacity) : append_glass_shadow(part, &moved))) return false;
	}
	return true;
}

static bool draw_glass(const View *view, ViewDrawContext ctx, Uint32 glass) {
	const GlassItem *item = &ctx.renderer->list.glasses[glass - 1];
	if (!item->is_liquid && !clip_to_outline(view, &ctx, false)) return false; // 液态玻璃的形状由着色器计算
	SDL_FRect bounds;
	SDL_RectToFRect(&item->bounds, &bounds);
	return SDL_RectEmpty(&ctx.clip) || render_list_append(&ctx.renderer->list, (DrawCommand){
		.kind = DRAW_GLASS, .first = glass - 1, .count = 1, .clip = ctx.clip, .mask = ctx.mask
	}, bounds);
}

// 怎样变换。magnification 为大约放大多少，决定离屏纹理的精细程度。
typedef struct Projection {
	TransformMatrix matrix;
	SDL_FPoint anchor; // 与 view 的 x、y 使用同一坐标
	float magnification;
	enum { PROJECT_VIEW, PROJECT_BODY, PROJECT_SUBVIEWS } part; // 整个视图，毛玻璃以外的内容，或者只有子视图
	bool exact; // 按 magnification 绘制，与直接画一样清晰。每次改变都会重新生成文字
} Projection;

static bool draw_projected(const View *view, Projection projection, const ViewDrawContext *ctx, float opacity);

static bool draw_subviews(const View *view, ViewDrawContext ctx) {
	if (view->leaves_below && !draw_leaving(view, &ctx)) return false;
	// 没有背景或尺寸为零的布局容器也可能有可见的子视图。
	for (const View *child = view->first_child; child; child = child->next_sibling) {
		ViewDrawContext inner = ctx;
		inner.offset_x += child->shift.x;
		inner.offset_y += child->shift.y;
		if (is_out_of_sight(child, &inner)) continue;
		if (!view_draw_tree(child, &inner)) return false;
	}
	return view->leaves_below || draw_leaving(view, &ctx);
}

// 自己的内容和子视图。
static bool draw_content(const View *view, ViewDrawContext ctx) {
	const ViewClass *view_class = view_get_class(view);
	if (view->width > 0 && view->height > 0 && view_class->draw_content &&
	    !view_class->draw_content(view, &ctx)) return false;

	// 滚动只移动子视图。对齐到物理像素，避免滚动时文字和背景错开。
	ContentMagnification magnified = view_get_content_magnification(view);
	float scale = magnified.scale;
	SDL_FPoint shift = animation_get_shift(view);
	SDL_FPoint origin = {
		SDL_roundf(view->bounds_origin.x * scale * ctx.scale) / ctx.scale, SDL_roundf(view->bounds_origin.y * scale * ctx.scale) / ctx.scale
	};
	if (scale != 1) return draw_projected(view, (Projection){
		.matrix = {.x = {scale, 0}, .y = {0, scale}, .translation = {shift.x - origin.x, shift.y - origin.y}}, .anchor = {view->x, view->y},
		.magnification = scale, .part = PROJECT_SUBVIEWS, .exact = !magnified.changing
	}, &ctx, ctx.opacity);
	ctx.offset_x -= origin.x;
	ctx.offset_y -= origin.y;
	ctx.offset_x += shift.x;
	ctx.offset_y += shift.y;
	return draw_subviews(view, ctx);
}

static SDL_FRect get_area(const View *view, const ViewDrawContext *ctx) {
	return (SDL_FRect){view->x + ctx->offset_x, view->y + ctx->offset_y, view->width, view->height};
}

// 先把内容和子视图画到离屏纹理，再按渐变淡出。
static bool draw_faded_content(const View *view, const ViewDrawContext *ctx, const Gradient *masks, int count) {
	RenderList *list = &ctx->renderer->list;
	RenderGroup group = {.opacity = ctx->opacity, .scale = ctx->scale, .in_transform = ctx->transformed};
	if (!render_list_begin_group(list, group, ctx->clip, ctx->mask)) return false;
	ViewDrawContext inner = *ctx;
	inner.opacity = 1;
	inner.mask = 0;
	if (!draw_content(view, inner)) return false;
	for (int i = 0; i < count; i++) {
		if (!image_apply_gradient_mask(&inner, &masks[i], get_area(view, ctx))) return false;
	}
	render_list_end_group(list, NULL);
	return true;
}

// 毛玻璃以外的内容。
static bool draw_body(const View *view, ViewDrawContext ctx) {
	if (shows_desktop(view) && !append_desktop(view, &ctx, ctx.opacity)) return false;
	if (has_background(view) && !append_background(view, &ctx, ctx.opacity)) return false;
	if (has_inner_shadow(view) && !append_inner_shadow(view, &ctx, ctx.opacity)) return false;

	// 阴影和背景不受 clip_to_bounds 影响，只裁剪内容和子视图。
	if (view->clip_to_bounds) {
		if (!view_clip_to_bounds(view, &ctx)) return false;
		if (SDL_RectEmpty(&ctx.clip)) return true;
	}
	const ViewClass *view_class = view_get_class(view);
	ViewDrawContext content = ctx;
	if (view_class->get_occupied_edges) {
		const EdgeInset edges = view_class->get_occupied_edges(view);
		const View area = {
			.x = view->x + edges.left, .y = view->y + edges.top, .width = view->width - edges.left - edges.right, .height = view->height - edges.top - edges.bottom
		};
		bool occupied = edges.left > 0 || edges.right > 0 || edges.top > 0 || edges.bottom > 0;
		if (occupied && !view_clip_to_bounds(&area, &content)) return false;
	}
	Gradient masks[2];
	int count = view_class->get_content_masks ? view_class->get_content_masks(view, masks) : 0;
	if (!(count ? draw_faded_content(view, &content, masks, count) : draw_content(view, content))) return false;
	return !view_class->draw_above || view_class->draw_above(view, &ctx); // 固定不动，不随子视图滚动
}

static bool draw_contents(const View *view, ViewDrawContext ctx, Uint32 glass) {
	if (glass && !draw_glass(view, ctx, glass)) return false;
	const GlassEffect *effect = get_glass(view);
	if (!effect || !effect->press.scale || !renderer_supports_liquid(ctx.renderer)) return draw_body(view, ctx);
	// 玻璃的形状已经放大，内容跟着放大。
	float scale = 1 + effect->press.scale;
	return draw_projected(view, (Projection){
		.matrix = {.x = {scale, 0}, .y = {0, scale}}, .anchor = {view->x + view->width / 2, view->y + view->height / 2}, .magnification = scale, .part = PROJECT_BODY
	}, &ctx, ctx.opacity);
}

// 毛玻璃、阴影和内容。shadow 为假时，阴影已经由外层处理。
static bool draw_plain(const View *view, ViewDrawContext ctx, bool shadow) {
	Uint32 glass = 0;
	if (has_backdrop(view) && !capture_backdrop(view, &ctx, &glass)) return false;
	if (renderer_supports_liquid(ctx.renderer)) {
		if (get_glass(view) && is_merged_glass(view)) return draw_contents(view, ctx, 0); // 玻璃和阴影已经由外层画好
		if (merges_glass(view) && !append_merged_shadows(view, &ctx)) return false;
	}
	if (shadow && get_glass(view) && !has_shadow(view) && !append_glass_shadow(view, &ctx)) return false;
	return (!shadow || !has_shadow(view) || append_shadow(view, &ctx, ctx.opacity)) && draw_contents(view, ctx, glass);
}

static SDL_Rect expand_rect(SDL_Rect rect, int x, int y) {
	return (SDL_Rect){rect.x - x, rect.y - y, rect.w + x * 2, rect.h + y * 2};
}

// 有滤镜时先画到离屏纹理，处理之后再显示。
static bool draw_filtered(const View *view, ViewDrawContext ctx, bool shadow) {
	if (!has_filter(view)) return draw_plain(view, ctx, shadow);
	FilterEffect effect = get_filter(view, ctx.dark);
	RenderList *list = &ctx.renderer->list;
	RenderGroup group = {.opacity = ctx.opacity, .scale = ctx.scale, .in_transform = ctx.transformed};
	int margin;
	if (!render_list_set_filter(list, &group, &effect, ctx.scale, &margin)) return false;
	ViewDrawContext inner = ctx;
	inner.opacity = 1;
	inner.mask = 0;
	if (view->clip_to_bounds) {
		const View area = {.x = view->x, .y = view->y, .width = view->width, .height = view->height, .corner_radius = view->corner_radius};
		if (!view_clip_to_bounds(&area, &ctx)) return false;
	}
	SDL_Rect visible;
	if (!SDL_GetRectIntersection(&ctx.clip, &ctx.limit, &visible)) return true;
	inner.clip = inner.limit = expand_rect(visible, margin, margin); // 看不见的部分模糊之后也可能看得见，所以多画一圈
	if (!render_list_begin_group(list, group, ctx.clip, ctx.mask) || !draw_plain(view, inner, shadow)) return false;
	render_list_end_group(list, NULL);
	return true;
}

// 先画到离屏纹理，再按形状裁剪或者按渐变淡出，并用画出的内容产生阴影。
static bool draw_in_group(const View *view, const ViewDrawContext *ctx, bool shadow) {
	RenderList *list = &ctx->renderer->list;
	ViewDrawContext inner = *ctx;
	inner.opacity = 1;
	inner.mask = 0;
	RenderGroup group = {.opacity = ctx->opacity, .scale = ctx->scale, .in_transform = ctx->transformed};
	if (shadow) {
		const Shadow *style = &view->shadow;
		float parts[4];
		color_to_float(ctx, parts, style->color);
		SDL_FColor color = {parts[0], parts[1], parts[2], parts[3] * SDL_clamp(style->opacity, 0.0f, 1.0f) * ctx->opacity};
		if (!render_list_set_shadow(list, &group, color, style->radius * ctx->scale,
				(SDL_FPoint){style->offset_x * ctx->scale, style->offset_y * ctx->scale})) return false;
		// 看不见的部分也可能产生看得见的阴影，所以多画一圈。
		SDL_Rect visible;
		if (!SDL_GetRectIntersection(&ctx->clip, &ctx->limit, &visible)) return true;
		int x = group.shadow.blur.margin + SDL_abs(group.shadow.offset_x), y = group.shadow.blur.margin + SDL_abs(group.shadow.offset_y);
		inner.clip = inner.limit = expand_rect(visible, x, y);
	}
	if (view->mask_gradient) {
		// 超出视图的部分不显示，圆角仍由 clip_to_bounds 决定。
		const View area = {.x = view->x, .y = view->y, .width = view->width, .height = view->height};
		if (!view_clip_to_bounds(&area, &inner)) return false;
		if (SDL_RectEmpty(&inner.clip)) return true;
	}
	SDL_FRect rect = {0};
	SDL_Surface *mask = NULL;
	if (view->clip_path) {
		View *owner = (View *)view;
		if (!owner->internal.clip_cache) owner->internal.clip_cache = SDL_calloc(1, sizeof *owner->internal.clip_cache);
		if (!owner->internal.clip_cache) return false;
		if (!path_cache_update(owner->internal.clip_cache, view->clip_path, view, view->clip_view_box, NULL, view->clip_even_odd, &inner, &rect)) return false;
		mask = owner->internal.clip_cache->mask.surface;
		SDL_Rect pixels = {
			(int)SDL_lroundf(rect.x * ctx->scale), (int)SDL_lroundf(rect.y * ctx->scale),
			(int)SDL_lroundf(rect.w * ctx->scale), (int)SDL_lroundf(rect.h * ctx->scale)
		};
		if (!mask || !SDL_GetRectIntersection(&inner.clip, &pixels, &inner.clip)) return true;
	}
	if (!render_list_begin_group(list, group, ctx->clip, ctx->mask) || !draw_filtered(view, inner, false)) return false;
	if (mask && !image_apply_mask(&inner, mask, rect)) return false;
	if (view->mask_gradient && !image_apply_gradient_mask(&inner, view->mask_gradient, get_area(view, ctx))) return false;
	render_list_end_group(list, NULL);
	return true;
}

static bool draw_below_ring(const View *view, ViewDrawContext ctx) {
	bool shadow = casts_content_shadow(view);
	return shadow || is_masked(view) ? draw_in_group(view, &ctx, shadow) : draw_filtered(view, ctx, true);
}

// 焦点框在最上面，不受自身裁剪影响。
static bool draw_layers(const View *view, ViewDrawContext ctx) {
	return draw_below_ring(view, ctx) && view_draw_focus_ring(view, &ctx);
}

// Metal 纹理最大为 16384，四周还要各留一个像素。
#define MAX_LAYER_SIZE 16382

// 离屏绘制的精细程度。放大时提高，文字和边缘保持清晰，缩小时降低以节省内存。
// 只取 2 的整数次幂，动画过程中不必每帧重新生成字体。略微放大时仍用原尺寸，避免画面突然变化。
static float get_raster_scale(const View *view, float magnification, float pixel_scale) {
	float scale = magnification / 1.2f;
	float raster = 1;
	while (raster < scale && raster < 4) raster *= 2;
	while (raster / 2 >= scale && raster > 1 / 16.0f) raster /= 2;
	// 只压扁一个方向时，另一个方向可能超出纹理的最大尺寸。
	float longest = maxf(view->width, view->height) * pixel_scale;
	while (longest * raster > MAX_LAYER_SIZE && raster > 1 / 16.0f) raster /= 2;
	return raster;
}

// 每边分成多少格。有透视时，每一格近似为没有透视，与准确的位置相差约 0.2 个像素，看不出来。
enum { MAX_CELLS = 64 };

static int get_cell_count(const TransformMatrix *matrix, SDL_FRect rect, float scale) {
	if (matrix->tilt_x == 0 && matrix->tilt_y == 0) return 1;
	float nearest = 1e9f, farthest = 0;
	for (int i = 0; i < 4; i++) {
		float depth = transform_get_depth(matrix, (SDL_FPoint){rect.x + (i & 1 ? rect.w : 0), rect.y + (i & 2 ? rect.h : 0)});
		nearest = minf(nearest, depth);
		farthest = maxf(farthest, depth);
	}
	nearest = maxf(nearest, 0.1f);
	float length = maxf(rect.w, rect.h) * scale / nearest;
	return SDL_clamp((int)SDL_ceilf(SDL_sqrtf(length * farthest * (farthest - nearest) / 0.8f) / nearest), 1, MAX_CELLS);
}

// 把整张离屏纹理贴到 rect 变换后的位置，rect 相对于 anchor。covered 返回占据的范围，都以逻辑单位表示。
static bool add_projected_quad(RenderList *list, RenderGroup *group, const Projection *projection, SDL_FRect rect, SDL_FPoint snap,
		float scale, float opacity, SDL_FRect *covered) {
	static const int order[6][2] = {{0, 0}, {1, 0}, {0, 1}, {0, 1}, {1, 0}, {1, 1}};
	int count = get_cell_count(&projection->matrix, rect, scale);
	group->first_vertex = list->vertex_count;
	TextVertex *vertices = render_list_add_vertices(list, (Uint32)(count * count) * 6);
	if (!vertices) return false;
	struct { SDL_FPoint pos, uv; bool visible; } rows[2][MAX_CELLS + 1];
	*covered = (SDL_FRect){.w = -1};
	for (int y = 0; y <= count; y++) {
		for (int x = 0; x <= count; x++) {
			SDL_FPoint uv = {(float)x / (float)count, (float)y / (float)count}, pos;
			bool visible = transform_apply(&projection->matrix, (SDL_FPoint){rect.x + rect.w * uv.x, rect.y + rect.h * uv.y}, &pos);
			pos = (SDL_FPoint){projection->anchor.x + pos.x + snap.x, projection->anchor.y + pos.y + snap.y};
			rows[y & 1][x].pos = pos;
			rows[y & 1][x].uv = uv;
			rows[y & 1][x].visible = visible;
			if (visible) *covered = unite_bounds(*covered, (SDL_FRect){pos.x, pos.y, 0, 0});
		}
		for (int x = 0; y > 0 && x < count; x++) {
			int above = (y - 1) & 1;
			// 在观看者身后的部分不画。
			if (!rows[above][x].visible || !rows[above][x + 1].visible || !rows[!above][x].visible || !rows[!above][x + 1].visible) continue;
			for (int i = 0; i < 6; i++) {
				int row = order[i][1] ? !above : above, column = x + order[i][0];
				*vertices++ = (TextVertex){.pos = rows[row][column].pos, .uv = rows[row][column].uv, .color = {1, 1, 1, opacity}};
			}
			group->vertex_count += 6;
		}
	}
	list->vertex_count = group->first_vertex + group->vertex_count;
	return true;
}

// 直角旋转和镜像时每个像素一一对应，对齐后与没有变换时一样清晰。返回需要移动多少。
static SDL_FPoint get_snap(const Projection *projection, SDL_FPoint corner, float scale, float raster) {
	const TransformMatrix *t = &projection->matrix;
	bool upright = t->x.y == 0 && t->y.x == 0, sideways = t->x.x == 0 && t->y.y == 0;
	float width = SDL_fabsf(t->x.x) + SDL_fabsf(t->x.y), height = SDL_fabsf(t->y.x) + SDL_fabsf(t->y.y);
	if (t->tilt_x != 0 || t->tilt_y != 0 || (!upright && !sideways) || width * scale != raster || height * scale != raster) return (SDL_FPoint){0};
	SDL_FPoint pos;
	transform_apply(t, corner, &pos);
	pos = (SDL_FPoint){projection->anchor.x + pos.x, projection->anchor.y + pos.y};
	return (SDL_FPoint){SDL_roundf(pos.x * scale) / scale - pos.x, SDL_roundf(pos.y * scale) / scale - pos.y};
}

// 先按没有变换的样子画到离屏纹理，再把纹理贴到变换后的位置。
static bool draw_projected(const View *view, Projection projection, const ViewDrawContext *ctx, float opacity) {
	const TransformMatrix *matrix = &projection.matrix;
	SDL_Rect visible;
	SDL_FPoint point;
	if (!SDL_GetRectIntersection(&ctx->clip, &ctx->limit, &visible)) return true;
	if (!transform_invert(matrix, matrix->translation, &point)) return true; // 正好侧对着，看不见
	SDL_FPoint *anchor = &projection.anchor;
	anchor->x += ctx->offset_x;
	anchor->y += ctx->offset_y;
	ViewDrawContext inner = *ctx;
	inner.scale *= projection.exact ? projection.magnification : get_raster_scale(view, projection.magnification, ctx->scale);
	inner.opacity = 1;
	inner.mask = 0;
	inner.transformed = true;
	inner.to_window = transform_concat(&ctx->to_window, matrix, *anchor);

	// 可见区域反向换算到变换之前，只绘制这个范围。看得到平面的尽头时没有范围。
	SDL_FPoint corners[4];
	bool bounded = true;
	for (int i = 0; i < 4; i++) {
		bounded &= transform_invert(matrix, (SDL_FPoint){
			(float)(visible.x + (i & 1 ? visible.w : 0)) / ctx->scale - anchor->x, (float)(visible.y + (i & 2 ? visible.h : 0)) / ctx->scale - anchor->y
		}, &corners[i]);
		corners[i] = (SDL_FPoint){(anchor->x + corners[i].x) * inner.scale, (anchor->y + corners[i].y) * inner.scale};
	}
	SDL_FRect area = bounded ? get_bounds(corners) : unlimited_bounds;
	const float half = MAX_LAYER_SIZE / 2;
	SDL_FPoint middle = {
		SDL_roundf((view->x + ctx->offset_x + view->width / 2) * inner.scale), SDL_roundf((view->y + ctx->offset_y + view->height / 2) * inner.scale)
	};
	if (projection.part == PROJECT_SUBVIEWS) middle = (SDL_FPoint){area.x + area.w / 2, area.y + area.h / 2}; // 可能已经滚动到很远的地方
	float left = maxf(area.x, middle.x - half), right = minf(area.x + area.w, middle.x + half);
	float top = maxf(area.y, middle.y - half), bottom = minf(area.y + area.h, middle.y + half);
	if (left >= right || top >= bottom) return true; // 在屏幕以外。缩得很小时换算后的数值很大，不能直接转为整数
	int x0 = (int)SDL_floorf(left), y0 = (int)SDL_floorf(top), x1 = (int)SDL_ceilf(right), y1 = (int)SDL_ceilf(bottom);
	inner.clip = inner.limit = (SDL_Rect){x0, y0, SDL_max(0, x1 - x0), SDL_max(0, y1 - y0)};
	if (SDL_RectEmpty(&inner.clip)) return true;

	RenderList *list = &ctx->renderer->list;
	RenderGroup info = {.opacity = opacity, .scale = inner.scale, .transformed = true, .in_transform = true};
	if (!render_list_begin_group(list, info, ctx->clip, ctx->mask)) return false;
	bool drawn = projection.part == PROJECT_BODY ? draw_body(view, inner) : projection.part == PROJECT_SUBVIEWS ? draw_subviews(view, inner) : draw_layers(view, inner);
	if (!drawn) return false; // 出错后整个列表都会清空

	RenderGroup *group = &list->groups[list->current_group - 1];
	if (!SDL_RectEmpty(&group->bounds)) group->bounds = expand_rect(group->bounds, 1, 1); // 留出一圈透明像素，旋转后的边缘才是平滑的
	SDL_FRect rect = {
		(float)group->bounds.x / inner.scale - anchor->x, (float)group->bounds.y / inner.scale - anchor->y,
		(float)group->bounds.w / inner.scale, (float)group->bounds.h / inner.scale
	}, covered;
	SDL_FPoint snap = get_snap(&projection, (SDL_FPoint){rect.x, rect.y}, ctx->scale, inner.scale);
	if (!add_projected_quad(list, group, &projection, rect, snap, ctx->scale, opacity, &covered)) return false;
	covered = (SDL_FRect){covered.x * ctx->scale, covered.y * ctx->scale, covered.w * ctx->scale, covered.h * ctx->scale};
	render_list_end_group(list, &covered);
	return true;
}

static bool draw_transformed(const View *view, const ViewDrawContext *ctx, float opacity) {
	Projection projection = {
		.matrix = view_get_matrix(view), .anchor = view_get_anchor(view), .magnification = maxf(SDL_fabsf(view->transform.scale_x), SDL_fabsf(view->transform.scale_y))
	};
	// 近处看起来更大，需要更精细。
	float nearest = 1;
	for (int i = 0; i < 4; i++) {
		SDL_FPoint corner = {view->x + (i & 1 ? view->width : 0) - projection.anchor.x, view->y + (i & 2 ? view->height : 0) - projection.anchor.y};
		nearest = minf(nearest, transform_get_depth(&projection.matrix, corner));
	}
	projection.magnification /= maxf(nearest, 0.25f);
	return draw_projected(view, projection, ctx, opacity);
}

// 先正常画到离屏纹理，再与后面的画面混合。
static bool draw_blended(const View *view, const ViewDrawContext *ctx, float opacity) {
	RenderList *list = &ctx->renderer->list;
	Uint32 backdrop;
	if (!renderer_add_backdrop(ctx->renderer, &backdrop)) return false;
	RenderGroup group = {
		.opacity = opacity, .scale = ctx->scale, .in_transform = ctx->transformed, .blend_mode = view->blend_mode, .backdrop = backdrop + 1
	};
	if (!render_list_begin_group(list, group, ctx->clip, ctx->mask)) return false;
	Uint32 index = list->current_group - 1;
	ViewDrawContext inner = *ctx;
	inner.opacity = 1;
	inner.mask = 0;
	if (!(view_has_transform(view) ? draw_transformed(view, &inner, 1) : draw_layers(view, inner))) return false;
	render_list_end_group(list, NULL);
	// 画完之后才知道需要后面的哪一部分。
	SDL_Rect region;
	SDL_FPoint corners[4];
	if (!SDL_GetRectIntersection(&list->groups[index].bounds, &ctx->limit, &region)) return true;
	get_window_corners(ctx, region, corners);
	renderer_set_backdrop(ctx->renderer, backdrop, region, corners);
	return true;
}

static bool draw_tree(const View *view, ViewDrawContext *ctx) {
	float own = SDL_clamp(view->opacity, 0.0f, 1.0f);
	const ViewClass *view_class = view_get_class(view);
	if (view_class->get_opacity) own *= view_class->get_opacity(view);
	float opacity = ctx->opacity * own;
	if (opacity <= 0 || view->hidden || view->omitted || view_shows_nothing(view)) return true;
	ViewDrawContext moved = *ctx;
	if (!view_has_transform(view)) { // 只有平移时不需要离屏纹理
		moved.offset_x += view->transform.translation.x;
		moved.offset_y += view->transform.translation.y;
		ctx = &moved;
	}
	if (view->blend_mode && renderer_supports_blend(ctx->renderer)) return draw_blended(view, ctx, opacity);
	if (view_has_transform(view)) return draw_transformed(view, ctx, opacity);

	ViewDrawContext inner = *ctx;
	inner.opacity = opacity;
	if (own >= 1 || count_layers(view) < 2) return draw_layers(view, inner);

	// 有重叠的半透明子树先按不透明画好，再整体叠加。外层的圆角裁剪在叠加时处理。
	RenderList *list = &ctx->renderer->list;
	RenderGroup group = {.opacity = opacity, .scale = ctx->scale, .in_transform = ctx->transformed};
	if (shows_desktop(view) && !is_masked(view) && !has_filter(view) && can_punch(ctx)) { // 组中挖不到窗口，所以先挖好
		if (!append_desktop(view, &inner, opacity)) return false;
		inner.punched = view;
	}
	if (!render_list_begin_group(list, group, ctx->clip, ctx->mask)) return false;
	inner.opacity = 1;
	inner.mask = 0;
	if (!draw_layers(view, inner)) return false; // 出错后整个列表都会清空
	render_list_end_group(list, NULL);
	return true;
}

bool view_draw_tree(const View *view, ViewDrawContext *ctx) {
	bool dark = ctx->dark;
	if (view->appearance != APPEARANCE_INHERIT) ctx->dark = view->appearance == APPEARANCE_DARK;
	bool ok = draw_tree(view, ctx);
	ctx->dark = dark;
	return ok;
}

// 等待遍历结束之后执行的回调，按安排的顺序。
typedef struct Perform {
	View *view; // 已经销毁时为 NULL
	void (SDLCALL *method)(View *view);
	struct Perform *next;
} Perform;
static Perform *performs;

void view_perform_after_update(View *view, void (SDLCALL *method)(View *view)) {
	Perform *perform = SDL_malloc(sizeof *perform), **last = &performs;
	if (!perform) return;
	*perform = (Perform){view, method, NULL};
	while (*last) last = &(*last)->next;
	*last = perform;
}

void view_forget_performs(const View *view) {
	for (Perform *perform = performs; perform; perform = perform->next) {
		if (perform->view == view) perform->view = NULL;
	}
}

static bool run_performs(void) {
	bool any = performs;
	while (performs) {
		Perform perform = *performs;
		SDL_free(performs);
		performs = perform.next;
		if (perform.view) perform.method(perform.view);
	}
	return any;
}

static bool update_tree(View *view, bool hidden, Uint64 now, Uint64 *next) {
	hidden |= view->hidden; // 动图等看不见时不需要更新，动画仍要走完
	const ViewClass *view_class = view_get_class(view);
	bool changed = !hidden && view_class->update && view_class->update(view, now, next);
	changed |= animation_update(view, now, next);
	for (View *child = view->first_child; child; child = child->next_sibling)
		changed |= update_tree(child, hidden, now, next);
	for (View *child = animation_first_leaving(view); child; child = child->next_sibling)
		changed |= update_tree(child, hidden, now, next);
	return changed;
}

bool view_update(View *root, Uint64 now, Uint64 *next) {
	*next = VIEW_UPDATE_NEVER;
	if (!root) return false;
	RootGuard guard;
	view_guard_root(&guard, root);
	bool changed = view_update_states(root) && view_update_momentum(root, now, next) && update_tree(root, false, now, next);
	bool performed = run_performs(), completed = animation_run_completions();
	if (performed || completed) view_set_needs_display(NULL); // 可能改变了其他窗口
	if (view_root_is_alive()) view_update_gestures(root, now, next);
	if (view_root_is_alive()) view_update_fingers(root, now, next);
	if (view_root_is_alive()) changed |= view_update_dragging(root, now, next);
	if (view_root_is_alive()) view_update_pointer(root);
	if (view_root_is_alive()) view_update_tool_tip(root, now, next);
	if (view_root_is_alive()) accessibility_update(root, now, next);
	if (!view_unguard_root(&guard)) return true; // 回调中已经销毁
	return view_take_needs_display(root) || changed;
}

// 输入法只在有输入框等待输入时打开，否则按键会被它拦截。
// macOS 上所有窗口共用一个接收文字的对象，只能由正在接收键盘的窗口打开和关闭，否则会关掉另一个窗口的。
// 其他窗口等到激活之后再更新。切换窗口时，SDL 会自动停止原来的，再恢复新的。
static void update_text_input(Renderer *renderer) {
	if (!renderer->window || SDL_GetKeyboardFocus() != renderer->window) return;
	bool wanted = renderer->text_input.wanted;
	if (wanted) {
		SDL_FRect area = renderer->text_input.area;
		float unit = view_get_window_unit(renderer->window);
		SDL_Rect rect = {
			(int)(area.x * unit), (int)(area.y * unit), (int)SDL_ceilf(area.w * unit), (int)SDL_ceilf(area.h * unit)
		};
		SDL_SetTextInputArea(renderer->window, &rect, 0);
	}
	bool changes_kind = wanted && renderer->text_input.started && renderer->text_input.hidden != renderer->text_input.started_hidden;
	if (wanted == renderer->text_input.started && !changes_kind) return;
	if (!wanted || changes_kind) SDL_StopTextInput(renderer->window);
	renderer->text_input.started = wanted;
	renderer->text_input.started_hidden = renderer->text_input.hidden;
	if (!wanted) return;
	if (!renderer->text_input.hidden) {
		SDL_StartTextInput(renderer->window);
		return;
	}
	SDL_PropertiesID properties = SDL_CreateProperties(); // 输入法不提供候选，也不记录
	SDL_SetNumberProperty(properties, SDL_PROP_TEXTINPUT_TYPE_NUMBER, SDL_TEXTINPUT_TYPE_TEXT_PASSWORD_HIDDEN);
	SDL_StartTextInputWithProperties(renderer->window, properties);
	SDL_DestroyProperties(properties);
}

// 返回是否有视图使用了动画。
bool view_prepare_tree(View *view) {
	const ViewClass *view_class = view_get_class(view);
	if (view_class->prepare_draw) view_class->prepare_draw(view);
	bool animated = view->internal.animator || view->animation.type;
	for (View *child = view->first_child; child; child = child->next_sibling) animated |= view_prepare_tree(child);
	return animated;
}

static ViewDrawContext create_context(Renderer *renderer, SDL_FPoint origin, bool dark) {
	ViewDrawContext ctx = {
		.renderer = renderer, .scale = renderer_get_scale(renderer), .opacity = 1.0f,
		.offset_x = -origin.x, .offset_y = -origin.y,
		.clip = {0, 0, 1 << 24, 1 << 24}, // 提交时再与实际窗口求交
		.dark = dark
	};
	ctx.limit = ctx.clip;
	ctx.to_window.x.x = ctx.to_window.y.y = ctx.scale;
	int width, height;
	if (renderer_get_output_size(renderer, &width, &height)) ctx.limit = (SDL_Rect){0, 0, width, height};
	return ctx;
}

bool view_build_list(View *view, Renderer *renderer, SDL_FPoint origin, bool dark) {
	ViewDrawContext ctx = create_context(renderer, origin, dark);
	measure_bounds(view);
	bool ok = ctx.scale > 0 && view_draw_tree(view, &ctx);
	if (view_is_drawing_to_screen()) view->internal.follows_window_state = renderer->list.follows_window_state;
	return ok;
}

bool view_prepare_draw(View *root, Renderer *renderer) {
	if (!root || !renderer) return SDL_SetError("Missing root view or renderer");
	renderer_reset_list(renderer);
	renderer->text_input.wanted = renderer->text_input.hidden = false;
	bool animated = view_prepare_tree(root);
	renderer->animating = animation_commit(root, animated);
	animation_present(root, animated);
	bool ok = view_build_list(root, renderer, (SDL_FPoint){0}, view_is_dark(root));
	animation_restore(root, animated);
	ViewDrawContext above = create_context(renderer, (SDL_FPoint){0}, view_is_dark(root));
	ok = ok && view_draw_dragging(root, &above) && view_draw_tool_tip(root, renderer, view_is_dark(root));
	renderer->animating |= view_needs_pointer_update(root) || view_needs_state_update(root); // 内容移到了指针下面，或者刚刚隐藏等，在 view_update 中更新
	renderer_finish_list(renderer, ok);
	update_text_input(renderer);
	return ok;
}

void view_press_glass(View *view, GlassEffect *glass, bool pressed, SDL_FPoint point, float shade) {
	GlassPress *press = &glass->press;
	if (pressed) press->point = (SDL_FPoint){point.x - view->x - view->width / 2, point.y - view->y - view->height / 2};
	animation_begin(view, ANIMATION_SPRING(pressed ? 0.35f : 0.28f, 0.3f));
	press->scale = pressed ? glass_get_press_scale(view->width, view->height) : 0;
	press->glow = pressed ? GLASS_PRESS_GLOW : 0;
	press->shade = pressed ? shade : 0;
	animation_end();
}

bool view_redraw(Renderer *renderer) {
	return renderer_draw_frame(renderer);
}
