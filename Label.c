#include "Label.h"
#include "Image.h"
#include "Renderer.h"
#include "View.h"
#include "utils.h"
#include <float.h>
#include <stdlib.h>
#include <SDL3_ttf/SDL_textengine.h>

// MARK: ---Layout---

// 文字或字体变化后重新测量，否则使用缓存。没有内容时返回 NULL。
static const char *get_content(const Label *label) {
	return label->attributed ? attributed_text_get_string(label->attributed) : label->text;
}

static TextLayout *measure(Label *label) {
	const char *content = get_content(label);
	if (!content || !*content || !label->font) return NULL;
	label->layout = text_layout_measure(label->layout, content, label->attributed, label->font);
	return label->layout;
}

static Size layout_lines(Label *label, float width) {
	label->lines = NULL;
	label->line_nums = 0;
	label->text_height = 0;
	TextLayout *layout = measure(label);
	if (!layout) return (Size){0};
	label->lines = text_layout_wrap(layout, width, label->max_lines, label->line_spacing,
		&label->line_nums, &label->text_height);
	float widest = 0;
	for (int i = 0; i < label->line_nums; i++) {
		const TextLine *line = &label->lines[i];
		widest = SDL_max(widest, line->width + line->indent + line->tail_indent);
	}
	return (Size){.width = widest, .height = label->text_height};
}

float label_get_min_width(Label *label) {
	TextLayout *layout = label ? measure(label) : NULL;
	return layout ? text_layout_get_min_width(layout) : 0;
}

static Size fitting_size(View *view, float width, float height) {
	(void)height;
	Label *label = TO_VIEW(view, Label);
	if (width != FLT_MAX) return layout_lines(label, width);
	TextLayout *layout = measure(label); // 此时只需要宽度
	return (Size){.width = layout ? text_layout_get_natural_width(layout) : 0};
}

void label_wrap_lines(Label *label, float width) {
	if (label) label->base.height = layout_lines(label, width).height;
}

static float view_get_min_width(View* view) {
	if (view == NULL) {
		return 0;
	}
	if (view->type != VIEW_TYPE_LABEL) {
		return 0;
	}
	Label *label = TO_VIEW(view, Label);
	if (label) {
		return label_get_min_width(label);
	}
	return 0;
}

// MARK: ---Draw---

// 粗细变化的途中，由两种粗细按比例相加。
typedef struct GlyphBlend {
	const TTF_TextData *ends[2]; // 起点和终点的排版，字的中心在两者之间按 ratio 过渡
	float ratio;
	const TTF_Font *base;        // 其余字形来自后备字体（中文）
	float base_share, fallback_share; // 正在绘制的这种粗细占的比例
} GlyphBlend;

// 一行文字的绘制位置，单位均为物理像素。整数坐标让字形与像素对齐，避免笔画发虚。
// 粗细变化的途中允许小数，否则每个字会来回跳动。
typedef struct LinePlacement {
	float left;
	int baseline;
	float width;         // 可用宽度，小于 natural_width 时收紧字距
	float natural_width;
	float offset;        // 当前这段文字在行内的起点
	const GlyphBlend *blend;
	float glyph_scale; // emoji 图像缩放到实际大小的比例，普通文字为 1
	int emoji_ascent;  // emoji 顶部到基线的距离，普通文字为 0，使用字体自身的数值
	int emoji_x, emoji_y; // 不同字体的 emoji 图像大小和留白不同，移动到方形区域的正中
	int shift;         // SDL_ttf 为高出的笔画下移的距离
	float scale;
	SDL_FColor color;
	SDL_Rect clip;
	Uint32 mask;
} LinePlacement;

// 顶点不带字体信息，按左上角坐标找到对应的字形。两者顺序基本一致，从上次的位置继续查找。
static const TTF_CopyOperation *find_glyph(const TTF_TextData *data, int *cursor, int x, int y) {
	for (int n = 0; n < data->num_ops; n++) {
		int i = (*cursor + n) % data->num_ops;
		const TTF_DrawOperation *op = &data->ops[i];
		if (op->cmd == TTF_DRAW_COMMAND_COPY && op->copy.dst.x == x && op->copy.dst.y == y) {
			*cursor = i + 1;
			return &op->copy;
		}
	}
	return NULL;
}

static SDL_FRect get_vertex_bounds(const TextVertex *vertices, Uint32 count, float scale) {
	SDL_FPoint low = vertices[0].pos, high = low;
	for (Uint32 i = 1; i < count; i++) {
		low = (SDL_FPoint){SDL_min(low.x, vertices[i].pos.x), SDL_min(low.y, vertices[i].pos.y)};
		high = (SDL_FPoint){SDL_max(high.x, vertices[i].pos.x), SDL_max(high.y, vertices[i].pos.y)};
	}
	return (SDL_FRect){low.x * scale, low.y * scale, (high.x - low.x) * scale, (high.y - low.y) * scale};
}

// 第 index 个字形左边缘的位置。不同粗细的同一个字中心对齐。
static float get_blended_x(const GlyphBlend *blend, const TTF_TextData *data, int index) {
	const SDL_Rect *rect = &data->ops[index].copy.dst;
	float centers[2];
	for (int i = 0; i < 2; i++) {
		const TTF_TextData *end = blend->ends[i];
		if (end->num_ops != data->num_ops || end->ops[index].cmd != TTF_DRAW_COMMAND_COPY) return (float)rect->x;
		centers[i] = (float)end->ops[index].copy.dst.x + (float)end->ops[index].copy.dst.w / 2;
	}
	return centers[0] + (centers[1] - centers[0]) * blend->ratio - (float)rect->w / 2;
}

// 将 SDL_ttf 索引展开成三角形顶点。xy 的 Y 轴向上，View 的 Y 轴向下。
static bool append_glyphs(RenderList *list, const TTF_GPUAtlasDrawSequence *seq,
		const TTF_TextData *data, int *cursor, const LinePlacement *line) {
	if (!seq->num_indices) return true;
	SDL_FColor color = line->color;
	if (seq->image_type == TTF_IMAGE_COLOR)
		color.r = color.g = color.b = 1.0f;
	else if (seq->image_type != TTF_IMAGE_ALPHA)
		return SDL_SetError("Unsupported glyph type: %d", seq->image_type);

	Uint32 first = list->vertex_count;
	Uint32 count = (Uint32)seq->num_indices;
	TextVertex *vertices = render_list_add_vertices(list, count);
	if (!vertices) return false;
	int quad = -1;
	float k = line->glyph_scale;
	SDL_FPoint origin = {0}, corner = {0}; // 字形左上角在原排版和窗口中的位置
	for (Uint32 i = 0; i < count; i++) {
		int j = seq->indices[i];
		// 每个字形占 4 个顶点，第一个是左上角。整体平移，不随字距收紧而变形。
		if (j / 4 != quad) {
			quad = j / 4;
			int x = (int)seq->xy[quad * 4].x, y = (int)-seq->xy[quad * 4].y;
			const TTF_CopyOperation *glyph = find_glyph(data, cursor, x, y);
			if (!glyph) return SDL_SetError("Glyph not found in text layout");
			float new_x = line->offset + SDL_roundf((float)x * k);
			if (line->width < line->natural_width) {
				new_x = SDL_roundf(new_x * line->width / line->natural_width);
				new_x = SDL_min(new_x, line->width - SDL_ceilf((float)glyph->dst.w * k));
			}
			if (line->blend) {
				new_x = line->offset + get_blended_x(line->blend, data, *cursor - 1);
				color.a = line->color.a * (glyph->glyph_font == line->blend->base ? line->blend->base_share : line->blend->fallback_share);
			}
			int ascent = line->emoji_ascent ? line->emoji_ascent : TTF_GetFontAscent(glyph->glyph_font);
			origin = (SDL_FPoint){(float)x, (float)y};
			corner.x = line->left + new_x + (float)line->emoji_x;
			corner.y = (float)(line->baseline - ascent - line->shift + line->emoji_y + (int)SDL_lroundf((float)y * k));
		}
		vertices[i] = (TextVertex){
			.pos = {
				(corner.x + (seq->xy[j].x - origin.x) * k) / line->scale,
				(corner.y + (-seq->xy[j].y - origin.y) * k) / line->scale
			},
			// SDL_ttf 3.2.2 重复使用图集中的位置时，uv 会多出一个像素，把旁边的残留也显示出来，所以按字形的大小计算。
			.uv = {
				seq->uv[quad * 4].x + (seq->xy[j].x - origin.x) / TEXT_ATLAS_SIZE,
				seq->uv[quad * 4].y + (-seq->xy[j].y - origin.y) / TEXT_ATLAS_SIZE
			},
			.color = color
		};
	}
	SDL_FRect bounds = {(float)line->clip.x, (float)line->clip.y, (float)line->clip.w, (float)line->clip.h};
	if (line->blend) bounds = get_vertex_bounds(vertices, count, line->scale); // 决定离屏纹理的大小，越小越好
	return render_list_append(list, (DrawCommand){
		.kind = line->blend ? DRAW_TEXT_ADD : DRAW_TEXT, .first = first, .count = count,
		.texture = seq->atlas_texture, .clip = line->clip, .mask = line->mask
	}, bounds);
}

static bool has_glyph_image(const TTF_Text *text) {
	for (int i = 0; i < text->internal->num_ops; i++) {
		if (text->internal->ops[i].cmd == TTF_DRAW_COMMAND_COPY) return true;
	}
	return false;
}

// 创建一段用于绘制的文字并交给 list 持有，width 为它占用的物理像素。
static TTF_Text *add_text(RenderList *list, TTF_TextEngine *engine, TTF_Font *font, const TextRun *run, float *width) {
	TTF_Text **lines = render_list_reserve(list->lines, list->line_count + 1,
		&list->line_capacity, sizeof(TTF_Text *));
	if (!lines) return NULL;
	list->lines = lines;
	TTF_Text *text = TTF_CreateText(engine, font, run->text, run->length);
	if (!text) return NULL;
	list->lines[list->line_count++] = text;
	if (run->direction != TTF_DIRECTION_INVALID && !TTF_SetTextDirection(text, run->direction)) return NULL;
	int size;
	if (!TTF_GetTextSize(text, &size, NULL)) return NULL;
	*width = (float)size;
	return text;
}

// Apple Color Emoji 的部分字形（如 🤝 🥹 👨‍👩‍👧）在较小的几档尺寸中使用 FreeType 不支持的格式，
// 解码后是空白。这时改用更大的一档，绘制时再缩小。
static bool add_emoji(Renderer *r, const TextRun *run, float scale) {
	const float factors[] = {1.0f, 1.6f, 3.2f, 8.0f};
	for (size_t i = 0; i < SDL_arraysize(factors); i++) {
		TTF_Font *font = renderer_get_font(r, run->font, scale * factors[i]);
		if (!font) return false;
		float width;
		TTF_Text *text = add_text(&r->list, r->text_engine, font, run, &width);
		if (!text) return false;
		if (has_glyph_image(text)) return true;
		if (i + 1 < SDL_arraysize(factors)) TTF_DestroyText(r->list.lines[--r->list.line_count]);
	}
	return true;
}

// 按图像的实际范围缩放，让它正好放进边长为 size 的方形。
static void place_emoji(LinePlacement *line, const TTF_Text *text, int size, int ascent) {
	SDL_Rect bounds = {0};
	for (int i = 0; i < text->internal->num_ops; i++) {
		const TTF_DrawOperation *op = &text->internal->ops[i];
		if (op->cmd != TTF_DRAW_COMMAND_COPY) continue;
		if (SDL_RectEmpty(&bounds)) bounds = op->copy.dst;
		else SDL_GetRectUnion(&bounds, &op->copy.dst, &bounds);
	}
	int longest = SDL_max(bounds.w, bounds.h);
	float k = longest ? (float)size / (float)longest : 1;
	line->glyph_scale = k;
	line->emoji_ascent = ascent;
	line->emoji_x = (int)SDL_lroundf(((float)size - (float)bounds.w * k) / 2 - (float)bounds.x * k);
	line->emoji_y = (int)SDL_lroundf(((float)size - (float)bounds.h * k) / 2 - (float)bounds.y * k);
	line->shift = 0;
}

// 高出第一行的笔画（如越南文的音符）和最后一行取整后多出的一两个像素，与系统一样显示在外面，不裁掉。
// 文字放不下时仍严格裁剪。
static SDL_Rect get_line_clip(const Label *label, int line, TTF_Text **texts, const TextRun *runs, int count,
	int baseline, SDL_Rect clip, bool fits) {
	int above = 0, bottom = clip.y + clip.h;
	for (int i = 0; fits && i < count; i++) {
		if (!runs[i].text_count) continue;
		TTF_Text *text = *texts;
		texts += runs[i].text_count;
		if (runs[i].is_emoji) continue; // emoji 的大小已经包含在行高中
		if (line == 0) above = SDL_max(above, text_get_shift(text));
		if (line == label->line_nums - 1) bottom = SDL_max(bottom, baseline - TTF_GetFontDescent(TTF_GetTextFont(text)));
	}
	return (SDL_Rect){clip.x, clip.y - above, clip.w, bottom - clip.y + above};
}

// MARK: ---Decoration---
// 与系统字体中的数值一致，单位为字号的倍数。
#define UNDERLINE_POSITION 0.1514f // 下划线中心到基线的距离
#define UNDERLINE_THICKNESS 0.0586f
#define BOLD_UNDERLINE_POSITION 0.1367f
#define BOLD_UNDERLINE_THICKNESS 0.0928f
#define STRIKETHROUGH_POSITION 0.2637f // x 高度的一半

// 位置均为物理像素。
static bool draw_box(ViewDrawContext *ctx, SDL_Rect box, SDL_Color color) {
	View view = {
		.x = (float)box.x / ctx->scale - ctx->offset_x, .y = (float)box.y / ctx->scale - ctx->offset_y,
		.width = (float)box.w / ctx->scale, .height = (float)box.h / ctx->scale, .background_color = color, .opacity = 1
	};
	return view_draw_background(&view, ctx);
}

static bool draw_text_line(ViewDrawContext *ctx, TextLineStyle style, int x, int width, float center, float thickness, SDL_Color color) {
	if (style == TEXT_LINE_NONE) return true;
	int height = SDL_max(1, (int)SDL_lroundf(thickness * (style == TEXT_LINE_THICK ? 2 : 1)));
	int y = (int)SDL_lroundf(center - (float)height / 2);
	if (!draw_box(ctx, (SDL_Rect){x, y, width, height}, color)) return false;
	return style != TEXT_LINE_DOUBLE || draw_box(ctx, (SDL_Rect){x, y + height * 2, width, height}, color);
}

static bool is_link(const TextStyle *style) {
	return style->attributes & TEXT_LINK && style->link;
}

static SDL_Color get_text_color(const Label *label, const TextStyle *style) {
	if (style->attributes & TEXT_COLOR) return style->color;
	return is_link(style) ? label->link_color : label->text_color;
}

// (x, baseline) 为这段文字的起点。above 为真时画删除线，否则画下划线。
static bool draw_run_line(ViewDrawContext *ctx, const Label *label, const TextRun *run, int x, int width, int baseline, bool above) {
	const TextStyle *style = &run->style->run.style;
	TextLineStyle line = above ? (style->attributes & TEXT_STRIKETHROUGH ? style->strikethrough : TEXT_LINE_NONE)
		: style->attributes & TEXT_UNDERLINE ? style->underline : is_link(style) ? TEXT_LINE_SINGLE : TEXT_LINE_NONE;
	if (line == TEXT_LINE_NONE) return true;
	const FontSet *set = run->style->set;
	float size = (set ? set->spec.size : TTF_GetFontSize(run->style->font)) * ctx->scale;
	bool bold = set && set->spec.weight == FONT_WEIGHT_BOLD;
	float position = above ? -STRIKETHROUGH_POSITION : bold ? BOLD_UNDERLINE_POSITION : UNDERLINE_POSITION;
	return draw_text_line(ctx, line, x, width, (float)baseline + position * size,
		(bold ? BOLD_UNDERLINE_THICKNESS : UNDERLINE_THICKNESS) * size,
		style->attributes & TEXT_LINE_COLOR ? style->line_color : get_text_color(label, style));
}

// MARK: ---Link---
typedef struct LabelLink {
	size_t id;      // 在文字中的位置加 1
	SDL_FRect rect; // 相对于 Label 左上角
} LabelLink;

static void add_link(Label *label, size_t start, SDL_FRect rect) {
	LabelLink *links = render_list_reserve(label->links, (Uint32)label->link_count + 1, (Uint32 *)&label->link_capacity, sizeof *links);
	if (!links) return; // 内存不足时只是不能点击
	label->links = links;
	links[label->link_count++] = (LabelLink){start + 1, rect};
}

static void SDLCALL open_link(View *view) {
	Label *label = TO_VIEW(view, Label);
	int count = 0;
	const TextStyleRun *runs = label->attributed ? attributed_text_get_runs(label->attributed, &count) : NULL;
	for (int i = 0; i < count; i++) {
		if (runs[i].start + 1 != label->clicked_link || !is_link(&runs[i].style)) continue;
		if (label->on_link) label->on_link(label, runs[i].style.link);
		else SDL_OpenURL(runs[i].style.link);
		return;
	}
}

static void SDLCALL handle_pointer(View *view, PointerEvent *event) {
	Label *label = TO_VIEW(view, Label);
	if (!label->link_count) return;
	size_t over = 0;
	SDL_FPoint point = {event->x - view->x, event->y - view->y};
	for (int i = 0; event->over && i < label->link_count; i++) {
		if (SDL_PointInRectFloat(&point, &label->links[i].rect)) over = label->links[i].id;
	}
	if (event->phase == POINTER_DOWN) label->pressed_link = over;
	if (event->phase == POINTER_UP && over && over == label->pressed_link) {
		label->clicked_link = over;
		event->action = open_link;
		event->target = view;
	}
	if (!event->held) label->pressed_link = 0;
	if (!over) return; // 不影响外层的按钮
	event->handled = true;
	event->cursor = SDL_SYSTEM_CURSOR_POINTER;
}

static void SDLCALL animatable(View *view, AnimatableList *list) {
	Label *label = TO_VIEW(view, Label);
	label->shown_size = label->font ? TTF_GetFontSize(label->font) : 0;
	animatable_add_layout_number(list, &label->shown_size);
	label->shown_weight = font_get_weight(label->font);
	animatable_add_layout_number(list, &label->shown_weight);
	animatable_add_color(list, &label->text_color);
	animatable_add_color(list, &label->link_color);
}

// MARK: ---Line---
typedef struct LineArea {
	float left, width; // 逻辑坐标，已经去掉缩进
	int baseline;
	SDL_Rect clip;
	bool fits;
} LineArea;

static float get_alignment(const Label *label, TextAlignment alignment) {
	switch (alignment) {
		case TEXT_ALIGN_LEFT: return 0;
		case TEXT_ALIGN_CENTER: return 0.5f;
		case TEXT_ALIGN_RIGHT: return 1;
		default: return label->base.alignment_x;
	}
}

static bool is_changing_weight(const Label *label) {
	return label->base.animator && SDL_fabsf(label->shown_weight - font_get_weight(label->font)) > 1;
}

// 粗细变化的途中，依次创建 steps 和 ends 两种文字。
static bool add_blended_texts(Renderer *r, TextRun *run, float scale, float weight) {
	BlendedFont font;
	if (!renderer_get_blended_font(r, run->font, scale, weight, &font)) return false;
	float widths[2], ignored;
	for (int i = 0; i < 2; i++) {
		if (!add_text(&r->list, r->blend_engine, font.steps[i], run, &ignored)) return false;
	}
	for (int i = 0; i < 2; i++) {
		if (!add_text(&r->list, r->text_engine, font.ends[i], run, &widths[i])) return false;
	}
	run->pixel_width = widths[0] + (widths[1] - widths[0]) * font.ratio;
	run->text_count = 4;
	return true;
}

// 创建一行中的全部文字，填写每一段的宽度，返回总宽度，出错时返回 -1。
static float create_texts(Renderer *r, const Label *label, TextRun *runs, int count, float scale) {
	bool changing = is_changing_weight(label);
	float total = 0;
	for (int i = 0; i < count; i++) {
		const TextRunStyle *style = runs[i].style;
		float *width = &runs[i].pixel_width;
		runs[i].text_count = !style->run.image;
		if (style->run.image) {
			*width = SDL_roundf(SDL_ceilf(style->run.image_width) * scale);
		} else if (runs[i].is_emoji) {
			if (!add_emoji(r, &runs[i], scale)) return -1;
			*width = SDL_roundf((float)style->set->emoji_height * scale);
		} else if (changing && style->set && runs[i].font == style->set->base && !(style->run.style.attributes & TEXT_WEIGHT)) {
			// 只有沿用 Label 粗细的文字才会变化。
			if (!add_blended_texts(r, &runs[i], scale, label->shown_weight)) return -1;
		} else {
			TTF_Font *font = renderer_get_font(r, runs[i].font, scale);
			if (!font || !add_text(&r->list, r->text_engine, font, &runs[i], width)) return -1;
		}
		total += *width;
	}
	return total;
}

static bool draw_glyphs(RenderList *list, TTF_Text *text, const TextRun *run, LinePlacement *placement) {
	const FontSet *set = run->style->set;
	float scale = placement->scale;
	placement->glyph_scale = 1;
	placement->emoji_ascent = placement->emoji_x = placement->emoji_y = 0;
	placement->shift = text_get_shift(text);
	if (run->is_emoji) {
		int ascent = (int)SDL_lroundf((float)(set->emoji_height - set->emoji_below) * scale);
		place_emoji(placement, text, (int)run->pixel_width, ascent);
	}
	int cursor = 0;
	SDL_ClearError();
	TTF_GPUAtlasDrawSequence *seq = TTF_GetGPUTextDrawData(text);
	if (!seq && *SDL_GetError()) return false; // 纯空格也可能没有可绘制的字形
	for (; seq; seq = seq->next) {
		if (!append_glyphs(list, seq, text->internal, &cursor, placement)) return false;
	}
	return true;
}

// texts 由 add_blended_texts 创建。两种粗细在同一个组中相加，重叠的笔画正好是完整的颜色。
static bool draw_blended(ViewDrawContext *ctx, TTF_Text **texts, const TextRun *run, LinePlacement placement, float weight) {
	RenderList *list = &ctx->renderer->list;
	BlendedFont font;
	if (!renderer_get_blended_font(ctx->renderer, run->font, ctx->scale, weight, &font)) return false;
	RenderGroup group = {.opacity = 1, .scale = ctx->scale, .in_transform = ctx->transformed};
	if (!render_list_begin_group(list, group, placement.clip, placement.mask)) return false;
	placement.mask = 0;
	for (int i = 0; i < 2; i++) {
		GlyphBlend blend = {
			.ends = {texts[2]->internal, texts[3]->internal}, .ratio = font.ratio, .base = font.steps[i],
			.base_share = i ? font.step_ratio : 1 - font.step_ratio, .fallback_share = i ? font.ratio : 1 - font.ratio
		};
		placement.blend = &blend;
		if (!draw_glyphs(list, texts[i], run, &placement)) return false;
	}
	render_list_end_group(list, NULL);
	return true;
}

static bool draw_line(Label *label, ViewDrawContext *ctx, int index, const TextLine *line, LineArea area) {
	Renderer *r = ctx->renderer;
	RenderList *list = &r->list;
	float scale = ctx->scale;
	int run_count;
	TextRun *runs = text_layout_get_runs(label->layout, line, &run_count);
	if (!runs) return false;
	Uint32 next_text = list->line_count;
	float pixel_width = create_texts(r, label, runs, run_count, scale);
	if (pixel_width < 0) return false;

	ViewDrawContext inner = *ctx;
	SDL_Rect clip = get_line_clip(label, index, list->lines + next_text, runs, run_count, area.baseline, area.clip, area.fits);
	if (!SDL_GetRectIntersection(&clip, &ctx->clip, &inner.clip)) return true;

	// 高分屏下字距取整可能让整行多出几像素，收紧字距以免截掉最后一个字。
	float available = SDL_floorf(area.width * scale);
	bool changing = is_changing_weight(label);
	bool tighten = !changing && line->width <= area.width && pixel_width > available;
	float line_width = tighten ? available : pixel_width;
	float left = area.left * scale + (area.width * scale - line_width) * get_alignment(label, line->alignment);
	LinePlacement placement = {
		.left = changing ? left : SDL_roundf(left),
		.width = line_width, .natural_width = pixel_width, .scale = scale, .clip = inner.clip, .mask = ctx->mask
	};
	const View *view = &label->base;
	for (int i = 0; i < run_count; i++) {
		const TextRunStyle *run_style = runs[i].style;
		const TextStyle *style = &run_style->run.style;
		// 收紧后每一段的实际位置。
		float ratio = pixel_width > 0 ? line_width / pixel_width : 1;
		int x = (int)SDL_lroundf(placement.left + placement.offset * ratio);
		int width = (int)SDL_lroundf(placement.left + (placement.offset + runs[i].pixel_width) * ratio) - x;
		int baseline = area.baseline - (int)SDL_lroundf(run_style->raise * scale);
		int top = baseline - (int)SDL_lroundf((float)TTF_GetFontAscent(run_style->font) * scale);
		int height = (int)SDL_lroundf((float)(TTF_GetFontAscent(run_style->font) - TTF_GetFontDescent(run_style->font)) * scale);
		if (style->attributes & TEXT_BACKGROUND && !draw_box(&inner, (SDL_Rect){x, top, width, height}, style->background)) return false;
		if (is_link(style)) {
			add_link(label, run_style->run.start, (SDL_FRect){
				(float)x / scale - ctx->offset_x - view->x, (float)top / scale - ctx->offset_y - view->y,
				(float)width / scale, (float)height / scale
			});
		}
		if (!draw_run_line(&inner, label, &runs[i], x, width, baseline, false)) return false;
		if (run_style->run.image) {
			float image_height = run_style->run.image_height;
			SDL_FRect rect = {(float)x / scale, (float)baseline / scale - image_height, run_style->run.image_width, image_height};
			if (!image_draw_surface(&inner, run_style->run.image, rect, (SDL_FRect){0, 0, 1, 1})) return false;
		} else {
			SDL_Color c = get_text_color(label, style);
			placement.color = (SDL_FColor){c.r / 255.f, c.g / 255.f, c.b / 255.f, c.a / 255.f * ctx->opacity};
			placement.baseline = baseline;
			TTF_Text **texts = list->lines + next_text;
			next_text += (Uint32)runs[i].text_count;
			if (runs[i].text_count > 1 ? !draw_blended(&inner, texts, &runs[i], placement, label->shown_weight)
				: !draw_glyphs(list, *texts, &runs[i], &placement)) return false;
		}
		if (!draw_run_line(&inner, label, &runs[i], x, width, baseline, true)) return false;
		placement.offset += runs[i].pixel_width;
	}
	return true;
}

// v 为文字所在的区域，一般就是 Label 自己。
static bool draw_text(Label *label, const View *v, ViewDrawContext *ctx, bool resizing) {
	Renderer *r = ctx->renderer;
	float scale = ctx->scale;
	const char *content = get_content(label);
	label->link_count = 0;
	if (!content || !*content || (!label->attributed && !label->text_color.a)) return true;
	if (!r->text_engine || !label->font) return SDL_SetError("Label needs a font and a GPU text engine");
	if (!label->line_nums) return true;
	float left = v->x + ctx->offset_x + v->padding.left;
	float top = v->y + ctx->offset_y + v->padding.top;
	float width = v->width - v->padding.left - v->padding.right;
	float height = v->height - v->padding.top - v->padding.bottom;
	if ((width <= 0 || height <= 0) && !resizing) return true;
	SDL_Rect clip = {
		.x = (int)SDL_floorf(left * scale),
		.y = (int)SDL_floorf(top * scale)
	};
	clip.w = (int)SDL_ceilf((left + width) * scale) - clip.x;
	clip.h = (int)SDL_ceilf((top + height) * scale) - clip.y;
	SDL_Rect visible;
	if (!resizing && !SDL_GetRectIntersection(&clip, &ctx->clip, &visible)) return true;
	float start_y = top + (height - label->text_height) * v->alignment_y;
	size_t bytes = SDL_strlen(content);
	bool changed = !text_layout_matches(label->layout, label->attributed);
	for (int i = 0; i < label->line_nums; i++) {
		TextLine line = label->lines[i];
		if (changed || line.start_index > bytes || line.length > bytes - line.start_index)
			return SDL_SetError("Label text changed, call view_layout before view_draw");
		if (!line.draw_length && !line.ellipsis) continue;
		LineArea area = {
			.left = left + line.indent, .width = width - line.indent - line.tail_indent,
			.baseline = (int)SDL_lroundf((start_y + line.y + line.ascent) * scale),
			.clip = clip, .fits = label->text_height <= height + 0.5f
		};
		// 动画改变大小的途中，文字已经按最终的大小换行，不裁剪。
		if (resizing) area.clip = ctx->clip, area.fits = false;
		if (!draw_line(label, ctx, i, &line, area)) return false;
	}
	return true;
}

typedef struct ScaledText {
	View base;
	Label *label;
	bool resizing;
} ScaledText;

static bool SDLCALL draw_scaled(const View *v, ViewDrawContext *ctx) {
	const ScaledText *text = TO_VIEW(v, ScaledText);
	return draw_text(text->label, v, ctx, text->resizing);
}

static bool SDLCALL label_draw(const View *v, ViewDrawContext *ctx) {
	Label *label = TO_VIEW(v, Label);
	bool resizing = animation_is_resizing(v);
	float size = label->font ? TTF_GetFontSize(label->font) : 0;
	float ratio = v->animator && size > 0 ? label->shown_size / size : 1;
	if (SDL_fabsf(ratio - 1) < 1e-3f) return draw_text(label, v, ctx, resizing);

	// 字号变化的途中，文字已经按最终的字号排好，再整体缩放，缩放后正好占满现在的区域。
	label->link_count = 0;
	float width = v->width - v->padding.left - v->padding.right, height = v->height - v->padding.top - v->padding.bottom;
	if (ratio <= 0 || width <= 0 || height <= 0) return true;
	ScaledText text = {.label = label, .resizing = resizing};
	View *box = &text.base;
	view_init(box);
	box->width = width / ratio;
	box->height = height / ratio;
	box->x = v->x + v->padding.left + (width - box->width) / 2;
	box->y = v->y + v->padding.top + (height - box->height) / 2;
	box->alignment_x = v->alignment_x;
	box->alignment_y = v->alignment_y;
	box->scale_x = box->scale_y = ratio;
	box->draw_content = draw_scaled;
	if (!view_draw_tree(box, ctx)) return false;
	// 链接的位置也换算到缩放之后。
	float center_x = box->x + box->width / 2 - v->x, center_y = box->y + box->height / 2 - v->y;
	for (int i = 0; i < label->link_count; i++) {
		SDL_FRect *rect = &label->links[i].rect;
		*rect = (SDL_FRect){
			center_x + (rect->x - center_x) * ratio, center_y + (rect->y - center_y) * ratio, rect->w * ratio, rect->h * ratio
		};
	}
	return true;
}

Label *label_create(char *text) {

	Label *label = calloc(1, sizeof(Label));

	if (!label) { return NULL; }
	label_init(label, text);
	label->base.allocated = true;
	return label;
}
static void deinit_view(View *view) {
	label_deinit(TO_VIEW(view, Label));
}

void label_deinit(Label *label) {
	if (!label) return;
	text_layout_destroy(label->layout);
	label->layout = NULL;
	label->lines = NULL;
	label->line_nums = 0;
	label->text_height = 0;
	SDL_free(label->links);
	label->links = NULL;
	label->link_count = label->link_capacity = 0;
}

bool label_set_font(Label *label, float size, FontWeight weight) {
	TTF_Font *font = font_manager_get_font(size, weight);
	if (!font) return false;
	label->font = font;
	return true;
}

void label_init(Label *label, char *text) {
	*label = (Label){.text = text, .text_color = {0, 0, 0, 255}, .link_color = {0, 104, 218, 255}};
	view_init(&label->base);
	label_set_font(label, 16.0f, FONT_WEIGHT_REGULAR);
	label->base.deinit = deinit_view;
	label->base.draw_content = label_draw;
	label->base.handle_pointer = handle_pointer;
	label->base.animatable = animatable;
	label->base.get_min_width = view_get_min_width;
	label->base.type = VIEW_TYPE_LABEL;
	label->base.sizing_rule_horizontal = SIZING_RULE_FIT;
	label->base.sizing_rule_vertical = SIZING_RULE_FIT;
	label->base.fitting_size = fitting_size;
}
