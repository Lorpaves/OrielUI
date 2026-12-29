#include "Focus.h"
#include "Foundation/math.h"
#include "Graphics/Renderer.h"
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

static void color_to_float(float out[4], SDL_Color color) {
	out[0] = color.r / 255.0f;
	out[1] = color.g / 255.0f;
	out[2] = color.b / 255.0f;
	out[3] = color.a / 255.0f;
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
	color_to_float(shadow->color, v->shadow.color);
	return render_list_append(list, (DrawCommand){
		.kind = DRAW_SHADOW, .first = index, .count = 1, .clip = ctx->clip, .mask = ctx->mask
	}, bounds);
}

_Static_assert((int)GRADIENT_MAX_STOPS == (int)GRADIENT_DATA_STOPS, "gradient stops");

// 返回渐变编号，失败时返回 0。
static Uint32 append_gradient(RenderList *list, const Gradient *gradient) {
	int count = gradient->stop_count;
	if (!gradient_validate(gradient)) return 0;
	GradientData data = {
		.start = {gradient->start.x, gradient->start.y}, .end = {gradient->end.x, gradient->end.y},
		.radial = gradient->type == GRADIENT_RADIAL, .count = (Uint32)count
	};
	for (int i = 0; i < count; i++) {
		data.positions[i] = gradient_get_position(gradient, i);
		color_to_float(data.colors[i], gradient->stops[i].color);
	}
	return render_list_add_gradient(list, &data, gradient);
}

static bool append_view(const View *v, const ViewDrawContext *ctx, float opacity, DrawKind kind) {
	RenderList *list = &ctx->renderer->list;
	float x = v->x + ctx->offset_x, y = v->y + ctx->offset_y;
	SDL_FRect bounds = {x * ctx->scale, y * ctx->scale, v->width * ctx->scale, v->height * ctx->scale};
	if (!view_is_visible(ctx, bounds)) return true;
	Uint32 gradient = 0;
	if (v->background_gradient) {
		gradient = append_gradient(list, v->background_gradient);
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
	color_to_float(view->color, v->background_color);
	color_to_float(view->border_color, v->border.color);
	return render_list_append(list, (DrawCommand){
		.kind = kind, .first = index, .count = 1, .clip = ctx->clip, .mask = ctx->mask
	}, bounds);
}

static bool append_background(const View *v, const ViewDrawContext *ctx, float opacity) {
	float radial;
	const Gradient *gradients = animation_get_gradients(v, v->background_gradient, &radial);
	if (!gradients || radial <= 0 || radial >= 1) return append_view(v, ctx, opacity, DRAW_VIEW);

	// 线性和径向互相变化的途中，两种都画出来，乘以各自的比例后相加。
	RenderList *list = &ctx->renderer->list;
	RenderGroup group = {.opacity = opacity, .scale = ctx->scale, .in_transform = ctx->transformed};
	if (!render_list_begin_group(list, group, ctx->clip, ctx->mask)) return false;
	ViewDrawContext inner = *ctx;
	inner.mask = 0;
	for (int i = 0; i < 2; i++) {
		View part = *v;
		part.background_gradient = &gradients[i];
		if (!append_view(&part, &inner, i ? radial : 1 - radial, DRAW_VIEW_ADD)) return false;
	}
	render_list_end_group(list, NULL);
	return true;
}

bool view_draw_shadow(const View *v, ViewDrawContext *ctx) {
	return append_shadow(v, ctx, ctx->opacity * SDL_clamp(v->opacity, 0.0f, 1.0f));
}

bool view_draw_background(const View *v, ViewDrawContext *ctx) {
	return append_background(v, ctx, ctx->opacity * SDL_clamp(v->opacity, 0.0f, 1.0f));
}

static bool has_shadow(const View *v) {
	return v->width > 0 && v->height > 0 && v->shadow.opacity > 0 && v->shadow.color.a > 0;
}

static bool has_background(const View *v) {
	return v->width > 0 && v->height > 0 &&
		(v->background_color.a || v->background_gradient || (v->border.width > 0 && v->border.color.a));
}

// 子树会画出几层内容。达到 2 层就可能互相重叠，不必继续数。
static int count_layers(const View *v) {
	if (view_is_hidden(v)) return 0;
	int layers = has_shadow(v) + has_background(v) + (v->focused && v->shows_focus_ring) + (v->draw_above != NULL); // 滚动条会盖住内容
	if (v->width > 0 && v->height > 0 && v->draw_content && v->draw_content != view_draw_default_content) {
		// 普通文字和图片只有一层，富文本有背景和下划线，自定义内容可能自行叠加多层。
		layers += v->draws_single_layer ? 1 : 2;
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
	if (view->focused || animation_is_active(view)) return true; // 输入框绘制时才会打开输入法
	bool custom = view->draw_content && view->draw_content != view_draw_default_content;
	return custom && !view->get_drawn_bounds && !view->clip_to_bounds;
}

bool SDLCALL view_draws_nearby(const View *view, SDL_FRect *bounds) {
	(void)view;
	(void)bounds;
	return true;
}

// 计算自己连同子视图画出的范围，坐标与 view 的 x、y 相同，宽度小于 0 表示什么也没有。
static SDL_FRect measure_bounds(View *view) {
	view->displayed = !view->attachment.omitted;
	SDL_FRect bounds = {view->x, view->y, view->width, view->height};
	if (view->draw_content != view_draw_default_content) {
		// 笔画、输入框的边框等可能略微超出视图。
		float outset = 8 + view->height / 2;
		bounds = (SDL_FRect){bounds.x - outset, bounds.y - outset, bounds.w + outset * 2, bounds.h + outset * 2};
	}
	bool known = !view->get_drawn_bounds || view->get_drawn_bounds(view, &bounds);
	if (has_shadow(view)) {
		float blur = maxf(0, view->shadow.radius);
		bounds = unite_bounds(bounds, (SDL_FRect){
			view->x + view->shadow.offset_x - blur, view->y + view->shadow.offset_y - blur, view->width + blur * 2, view->height + blur * 2
		});
	}
	SDL_FPoint shift = animation_get_shift(view);
	if (view->scrolling) {
		SDL_FPoint offset = view->scrolling->get_offset(view);
		shift.x -= offset.x;
		shift.y -= offset.y;
	}
	for (View *child = view->first_child; child; child = child->next_sibling) {
		SDL_FRect inner = measure_bounds(child);
		if (view->clip_to_bounds || is_empty_bounds(inner)) continue;
		inner.x += shift.x + child->attachment.shift.x;
		inner.y += shift.y + child->attachment.shift.y;
		bounds = unite_bounds(bounds, inner);
	}
	if (view_is_hidden(view)) {
		bounds = (SDL_FRect){.w = -1};
	} else if (!known || has_unknown_bounds(view)) {
		bounds = unlimited_bounds;
	} else if (view_has_transform(view)) {
		SDL_FPoint corners[4], center = {view->x + view->width / 2, view->y + view->height / 2};
		for (int i = 0; i < 4; i++) {
			SDL_FPoint delta = view_to_parent_delta(view, (SDL_FPoint){
				bounds.x + (i & 1 ? bounds.w : 0) - center.x, bounds.y + (i & 2 ? bounds.h : 0) - center.y
			});
			corners[i] = (SDL_FPoint){center.x + delta.x, center.y + delta.y};
		}
		bounds = get_bounds(corners);
	}
	return view->drawn_bounds = bounds;
}

// 整个视图都在屏幕或裁剪范围以外。多留 2 个像素，用于取整和平滑边缘。
static bool is_out_of_sight(const View *view, const ViewDrawContext *ctx) {
	SDL_FRect bounds = view->drawn_bounds;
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

// 依次绘制阴影、背景、自己的内容和子视图。ctx->opacity 已包含当前节点。
static bool draw_below_ring(const View *view, ViewDrawContext ctx) {
	if (has_shadow(view) && !append_shadow(view, &ctx, ctx.opacity)) return false;
	if (has_background(view) && !append_background(view, &ctx, ctx.opacity)) return false;

	// 阴影和背景不受自身裁剪影响，只裁剪内容和子视图。
	if (view->clip_to_bounds) {
		if (!view_clip_to_bounds(view, &ctx)) return false;
		if (SDL_RectEmpty(&ctx.clip)) return true;
	}
	if (view->width > 0 && view->height > 0 && view->draw_content &&
	    !view->draw_content(view, &ctx)) return false;

	// 滚动只移动子视图。对齐到物理像素，避免滚动时文字和背景错开。
	ViewDrawContext own = ctx;
	if (view->scrolling) {
		SDL_FPoint offset = view->scrolling->get_offset(view);
		ctx.offset_x -= SDL_roundf(offset.x * ctx.scale) / ctx.scale;
		ctx.offset_y -= SDL_roundf(offset.y * ctx.scale) / ctx.scale;
	}
	SDL_FPoint shift = animation_get_shift(view);
	ctx.offset_x += shift.x;
	ctx.offset_y += shift.y;
	if (view->leaves_below && !draw_leaving(view, &ctx)) return false;
	// 没有背景或尺寸为零的布局容器也可能有可见的子视图。
	for (const View *child = view->first_child; child; child = child->next_sibling) {
		ViewDrawContext inner = ctx;
		inner.offset_x += child->attachment.shift.x;
		inner.offset_y += child->attachment.shift.y;
		if (is_out_of_sight(child, &inner)) continue;
		if (!view_draw_tree(child, &inner)) return false;
	}
	if (!view->leaves_below && !draw_leaving(view, &ctx)) return false;
	return !view->draw_above || view->draw_above(view, &own); // 固定不动，不随子视图滚动
}

// 焦点框在最上面，不受自身裁剪影响。
static bool draw_layers(const View *view, ViewDrawContext ctx) {
	return draw_below_ring(view, ctx) && focus_draw_ring(view, &ctx);
}

// Metal 纹理最大为 16384，四周还要各留一个像素。
#define MAX_LAYER_SIZE 16382

// 离屏绘制的精细程度。放大时提高，文字和边缘保持清晰，缩小时降低以节省内存。
// 只取 2 的整数次幂，动画过程中不必每帧重新生成字体。略微放大时仍用原尺寸，避免画面突然变化。
static float get_raster_scale(const View *view, float pixel_scale) {
	float scale = maxf(SDL_fabsf(view->scale_x), SDL_fabsf(view->scale_y)) / 1.2f;
	float raster = 1;
	while (raster < scale && raster < 4) raster *= 2;
	while (raster / 2 >= scale && raster > 1 / 16.0f) raster /= 2;
	// 只压扁一个方向时，另一个方向可能超出纹理的最大尺寸。
	float longest = maxf(view->width, view->height) * pixel_scale;
	while (longest * raster > MAX_LAYER_SIZE && raster > 1 / 16.0f) raster /= 2;
	return raster;
}

// 先按没有旋转和缩放的样子画到离屏纹理，再把纹理贴到变换后的位置。
static bool draw_transformed(const View *view, const ViewDrawContext *ctx, float opacity) {
	SDL_Rect visible;
	if (view->scale_x == 0 || view->scale_y == 0 || !SDL_GetRectIntersection(&ctx->clip, &ctx->limit, &visible)) return true;
	ViewDrawContext inner = *ctx;
	inner.scale *= get_raster_scale(view, ctx->scale);
	inner.opacity = 1;
	inner.mask = 0;
	inner.transformed = true;

	// 可见区域反向换算到变换之前，只绘制这个范围。
	SDL_FPoint center = {
		view->x + ctx->offset_x + view->width / 2, view->y + ctx->offset_y + view->height / 2
	};
	SDL_FPoint corners[4];
	for (int i = 0; i < 4; i++) {
		SDL_FPoint delta = view_to_local_delta(view, (SDL_FPoint){
			(float)(visible.x + (i & 1 ? visible.w : 0)) / ctx->scale - center.x,
			(float)(visible.y + (i & 2 ? visible.h : 0)) / ctx->scale - center.y
		});
		corners[i] = (SDL_FPoint){(center.x + delta.x) * inner.scale, (center.y + delta.y) * inner.scale};
	}
	SDL_FRect area = get_bounds(corners);
	const float half = MAX_LAYER_SIZE / 2;
	SDL_FPoint middle = {SDL_roundf(center.x * inner.scale), SDL_roundf(center.y * inner.scale)};
	int x0 = (int)SDL_floorf(maxf(area.x, middle.x - half)), y0 = (int)SDL_floorf(maxf(area.y, middle.y - half));
	int x1 = (int)SDL_ceilf(minf(area.x + area.w, middle.x + half));
	int y1 = (int)SDL_ceilf(minf(area.y + area.h, middle.y + half));
	inner.clip = inner.limit = (SDL_Rect){x0, y0, SDL_max(0, x1 - x0), SDL_max(0, y1 - y0)};
	if (SDL_RectEmpty(&inner.clip)) return true;

	RenderList *list = &ctx->renderer->list;
	RenderGroup info = {.opacity = opacity, .scale = inner.scale, .transformed = true, .in_transform = true};
	if (!render_list_begin_group(list, info, ctx->clip, ctx->mask)) return false;
	if (!draw_layers(view, inner)) return false; // 出错后整个列表都会清空

	Uint32 first = list->vertex_count;
	TextVertex *vertices = render_list_add_vertices(list, 6);
	if (!vertices) return false;
	RenderGroup *group = &list->groups[list->current_group - 1];
	group->first_vertex = first;
	if (!SDL_RectEmpty(&group->bounds)) {
		// 四周留出一圈透明像素，旋转后的边缘才是平滑的。
		group->bounds.x--;
		group->bounds.y--;
		group->bounds.w += 2;
		group->bounds.h += 2;
	}
	const int order[6] = {0, 1, 2, 2, 1, 3};
	for (int i = 0; i < 4; i++) {
		SDL_FPoint delta = view_to_parent_delta(view, (SDL_FPoint){
			(float)(group->bounds.x + (i & 1 ? group->bounds.w : 0)) / inner.scale - center.x,
			(float)(group->bounds.y + (i & 2 ? group->bounds.h : 0)) / inner.scale - center.y
		});
		corners[i] = (SDL_FPoint){center.x + delta.x, center.y + delta.y};
	}
	// 直角旋转和镜像时每个像素一一对应，对齐后与没有变换时一样清晰。
	float cosine, sine;
	view_get_rotation(view, &cosine, &sine);
	if ((cosine == 0 || sine == 0) && SDL_fabsf(view->scale_x) * ctx->scale == inner.scale &&
	    SDL_fabsf(view->scale_y) * ctx->scale == inner.scale) {
		float dx = SDL_roundf(corners[0].x * ctx->scale) / ctx->scale - corners[0].x;
		float dy = SDL_roundf(corners[0].y * ctx->scale) / ctx->scale - corners[0].y;
		for (int i = 0; i < 4; i++) {
			corners[i].x += dx;
			corners[i].y += dy;
		}
	}
	for (int i = 0; i < 6; i++) {
		vertices[i] = (TextVertex){
			.pos = corners[order[i]], .uv = {(float)(order[i] & 1), (float)(order[i] >> 1)}, .color = {1, 1, 1, opacity}
		};
	}
	SDL_FRect covered = get_bounds(corners);
	covered = (SDL_FRect){covered.x * ctx->scale, covered.y * ctx->scale, covered.w * ctx->scale, covered.h * ctx->scale};
	render_list_end_group(list, &covered);
	return true;
}

bool view_draw_tree(const View *view, ViewDrawContext *ctx) {
	float own = SDL_clamp(view->opacity, 0.0f, 1.0f);
	if (view->get_opacity) own *= view->get_opacity(view);
	float opacity = ctx->opacity * own;
	if (opacity <= 0 || view->attachment.omitted) return true;
	if (view_has_transform(view)) return draw_transformed(view, ctx, opacity);

	ViewDrawContext inner = *ctx;
	inner.opacity = opacity;
	if (own >= 1 || count_layers(view) < 2) return draw_layers(view, inner);

	// 有重叠的半透明子树先按不透明画好，再整体叠加。外层的圆角裁剪在叠加时处理。
	RenderList *list = &ctx->renderer->list;
	RenderGroup group = {.opacity = opacity, .scale = ctx->scale, .in_transform = ctx->transformed};
	if (!render_list_begin_group(list, group, ctx->clip, ctx->mask)) return false;
	inner.opacity = 1;
	inner.mask = 0;
	if (!draw_layers(view, inner)) return false; // 出错后整个列表都会清空
	render_list_end_group(list, NULL);
	return true;
}

static bool update_tree(View *view, Uint64 now, Uint64 *next) {
	bool changed = view->update && view->update(view, now, next);
	changed |= animation_update(view, now, next);
	for (View *child = view->first_child; child; child = child->next_sibling)
		changed |= update_tree(child, now, next);
	for (View *child = animation_first_leaving(view); child; child = child->next_sibling)
		changed |= update_tree(child, now, next);
	return changed;
}

bool view_update(View *root, Uint64 now, Uint64 *next) {
	*next = VIEW_UPDATE_NEVER;
	if (!root) return false;
	bool changed = update_tree(root, now, next);
	return animation_run_completions() || changed;
}

// 输入法只在有输入框等待输入时打开，否则按键会被它拦截。
static void update_text_input(Renderer *renderer) {
	if (!renderer->window) return;
	bool wanted = renderer->text_input.wanted;
	if (wanted) {
		SDL_FRect area = renderer->text_input.area;
		float unit = view_get_window_unit(renderer->window);
		SDL_Rect rect = {
			(int)(area.x * unit), (int)(area.y * unit), (int)SDL_ceilf(area.w * unit), (int)SDL_ceilf(area.h * unit)
		};
		SDL_SetTextInputArea(renderer->window, &rect, 0);
	}
	if (wanted == renderer->text_input.started) return;
	renderer->text_input.started = wanted;
	if (wanted) SDL_StartTextInput(renderer->window);
	else SDL_StopTextInput(renderer->window);
}

// 返回是否有视图使用了动画。
static bool prepare_tree(View *view) {
	if (view->prepare_draw) view->prepare_draw(view);
	bool animated = view->animator || view->animation.type;
	for (View *child = view->first_child; child; child = child->next_sibling) animated |= prepare_tree(child);
	return animated;
}

bool view_prepare_draw(View *root, Renderer *renderer) {
	if (!root || !renderer) return SDL_SetError("Missing root view or renderer");
	ViewDrawContext ctx = {
		.renderer = renderer,
		.scale = renderer->window ? renderer_get_scale(renderer) : 1.0f,
		.opacity = 1.0f,
		.clip = {0, 0, 1 << 24, 1 << 24} // 提交时再与实际窗口求交
	};
	ctx.limit = ctx.clip;
	if (renderer->window) SDL_GetWindowSizeInPixels(renderer->window, &ctx.limit.w, &ctx.limit.h);
	renderer_reset_list(renderer);
	renderer->text_input.wanted = false;
	renderer->animating = animation_commit(root, prepare_tree(root));
	animation_present(root);
	measure_bounds(root);
	bool ok = ctx.scale > 0 && view_draw_tree(root, &ctx);
	animation_restore(root);
	renderer_finish_list(renderer, ok);
	update_text_input(renderer);
	return ok;
}

bool view_redraw(Renderer *renderer) {
	return renderer_draw_frame(renderer);
}
