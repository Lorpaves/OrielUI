#include "Label.h"
#include "Renderer.h"
#include "View.h"
#include "utils.h"
#include <float.h>
#include <stdlib.h>
#include <SDL3_ttf/SDL_textengine.h>

// MARK: ---Layout---

// 文字或字体变化后重新测量，否则使用缓存。没有内容时返回 NULL。
static TextLayout *measure(Label *label) {
	if (!label->text || !*label->text || !label->font) return NULL;
	label->layout = text_layout_measure(label->layout, label->text, label->font);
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
	for (int i = 0; i < label->line_nums; i++) widest = SDL_max(widest, label->lines[i].width);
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

// 一行文字的绘制位置，单位均为物理像素。整数坐标让字形与像素对齐，避免笔画发虚。
typedef struct LinePlacement {
	int left, baseline;
	int width;         // 可用宽度，小于 natural_width 时收紧字距
	int natural_width;
	int offset;        // 当前这段文字在行内的起点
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

// 将 SDL_ttf 索引展开成三角形顶点，保留原始 UV。xy 的 Y 轴向上，View 的 Y 轴向下。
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
			int new_x = line->offset + (int)SDL_lroundf((float)x * k);
			if (line->width < line->natural_width) {
				new_x = (int)SDL_lroundf((float)new_x * (float)line->width / (float)line->natural_width);
				new_x = SDL_min(new_x, line->width - (int)SDL_ceilf((float)glyph->dst.w * k));
			}
			int ascent = line->emoji_ascent ? line->emoji_ascent : TTF_GetFontAscent(glyph->glyph_font);
			origin = (SDL_FPoint){(float)x, (float)y};
			corner.x = (float)(line->left + new_x + line->emoji_x);
			corner.y = (float)(line->baseline - ascent - line->shift + line->emoji_y + (int)SDL_lroundf((float)y * k));
		}
		vertices[i] = (TextVertex){
			.pos = {
				(corner.x + (seq->xy[j].x - origin.x) * k) / line->scale,
				(corner.y + (-seq->xy[j].y - origin.y) * k) / line->scale
			},
			.uv = seq->uv[j],
			.color = color
		};
	}
	return render_list_append(list, (DrawCommand){
		.kind = DRAW_TEXT, .first = first, .count = count,
		.texture = seq->atlas_texture, .clip = line->clip, .mask = line->mask
	}, (SDL_FRect){(float)line->clip.x, (float)line->clip.y, (float)line->clip.w, (float)line->clip.h});
}

static bool has_glyph_image(const TTF_Text *text) {
	for (int i = 0; i < text->internal->num_ops; i++) {
		if (text->internal->ops[i].cmd == TTF_DRAW_COMMAND_COPY) return true;
	}
	return false;
}

// 创建一段用于绘制的文字并交给 list 持有，width 为它占用的物理像素。
static TTF_Text *add_text(RenderList *list, TTF_TextEngine *engine, TTF_Font *font, const TextRun *run, int *width) {
	TTF_Text **lines = render_list_reserve(list->lines, list->line_count + 1,
		&list->line_capacity, sizeof(TTF_Text *));
	if (!lines) return NULL;
	list->lines = lines;
	TTF_Text *text = TTF_CreateText(engine, font, run->text, run->length);
	if (!text) return NULL;
	list->lines[list->line_count++] = text;
	if (run->direction != TTF_DIRECTION_INVALID && !TTF_SetTextDirection(text, run->direction)) return NULL;
	return TTF_GetTextSize(text, width, NULL) ? text : NULL;
}

// Apple Color Emoji 的部分字形（如 🤝 🥹 👨‍👩‍👧）在较小的几档尺寸中使用 FreeType 不支持的格式，
// 解码后是空白。这时改用更大的一档，绘制时再缩小。
static bool add_emoji(Renderer *r, const TextRun *run, float scale) {
	const float factors[] = {1.0f, 1.6f, 3.2f, 8.0f};
	for (size_t i = 0; i < SDL_arraysize(factors); i++) {
		TTF_Font *font = renderer_get_font(r, run->font, scale * factors[i]);
		if (!font) return false;
		int width;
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
static SDL_Rect get_line_clip(const Label *label, int line, TTF_Text **texts, const TextRun *runs, Uint32 count,
	int baseline, SDL_Rect clip, bool fits) {
	int above = 0, bottom = clip.y + clip.h;
	for (Uint32 i = 0; fits && i < count; i++) {
		if (runs[i].is_emoji) continue; // emoji 的大小已经包含在行高中
		TTF_Font *font = TTF_GetTextFont(texts[i]);
		if (line == 0) above = SDL_max(above, text_get_shift(texts[i]));
		if (line == label->line_nums - 1) bottom = SDL_max(bottom, baseline - TTF_GetFontDescent(font));
	}
	return (SDL_Rect){clip.x, clip.y - above, clip.w, bottom - clip.y + above};
}

static bool SDLCALL label_draw(const View *v, ViewDrawContext *ctx) {
	const Label *label = (const Label *)v;
	Renderer *r = ctx->renderer;
	float scale = ctx->scale;
	if (!label->text || !*label->text || !label->text_color.a) return true;
	if (!r->text_engine || !label->font) return SDL_SetError("Label needs a font and a GPU text engine");
	if (!label->line_nums) return true;
	RenderList *list = &r->list;
	const FontSet *set = text_get_emoji_set(label->font);
	int emoji_size = set ? (int)SDL_lroundf((float)set->emoji_height * scale) : 0;
	int emoji_ascent = set ? (int)SDL_lroundf((float)(set->emoji_height - set->emoji_below) * scale) : 0;
	SDL_Color c = label->text_color;
	SDL_FColor color = {c.r / 255.f, c.g / 255.f, c.b / 255.f,
		c.a / 255.f * ctx->opacity};
	float left = v->x + ctx->offset_x + v->padding.left;
	float top = v->y + ctx->offset_y + v->padding.top;
	float width = v->width - v->padding.left - v->padding.right;
	float height = v->height - v->padding.top - v->padding.bottom;
	if (width <= 0 || height <= 0) return true;
	SDL_Rect clip = {
		.x = (int)SDL_floorf(left * scale),
		.y = (int)SDL_floorf(top * scale)
	};
	clip.w = (int)SDL_ceilf((left + width) * scale) - clip.x;
	clip.h = (int)SDL_ceilf((top + height) * scale) - clip.y;
	SDL_Rect visible;
	if (!SDL_GetRectIntersection(&clip, &ctx->clip, &visible)) return true;
	float start_y = top + (height - label->text_height) * v->alignment_y;
	size_t bytes = SDL_strlen(label->text);
	for (int i = 0; i < label->line_nums; i++) {
		TextLine line = label->lines[i];
		if (line.start_index > bytes || line.length > bytes - line.start_index)
			return SDL_SetError("Label text changed, call view_layout before view_draw");
		if (!line.draw_length && !line.ellipsis) continue;

		// 一行可能包含几种字体，先创建全部文字，得到整行宽度。
		int run_count;
		const TextRun *runs = text_layout_get_runs(label->layout, &line, &run_count);
		if (!runs) return false;
		Uint32 first_run = list->line_count;
		int pixel_width = 0;
		for (int j = 0; j < run_count; j++) {
			int run_width = emoji_size;
			if (runs[j].is_emoji) {
				if (!add_emoji(r, &runs[j], scale)) return false;
			} else {
				TTF_Font *font = renderer_get_font(r, runs[j].font, scale);
				if (!font || !add_text(list, r->text_engine, font, &runs[j], &run_width)) return false;
			}
			pixel_width += run_width;
		}

		int baseline = (int)SDL_lroundf((start_y + line.y + line.ascent) * scale);
		SDL_Rect line_clip = get_line_clip(label, i, list->lines + first_run, runs, list->line_count - first_run,
			baseline, clip, label->text_height <= height + 0.5f);
		if (!SDL_GetRectIntersection(&line_clip, &ctx->clip, &line_clip)) continue;

		// 高分屏下字距取整可能让整行多出几像素，收紧字距以免截掉最后一个字。
		int available = (int)(width * scale);
		bool tighten = line.width <= width && pixel_width > available;
		int line_width = tighten ? available : pixel_width;
		LinePlacement placement = {
			.left = (int)SDL_lroundf(left * scale + (width * scale - (float)line_width) * v->alignment_x),
			.baseline = baseline,
			.width = line_width, .natural_width = pixel_width,
			.scale = scale, .color = color, .clip = line_clip, .mask = ctx->mask
		};
		for (Uint32 j = first_run; j < list->line_count; j++) {
			TTF_Text *text = list->lines[j];
			bool is_emoji = runs[j - first_run].is_emoji;
			placement.glyph_scale = 1;
			placement.emoji_ascent = placement.emoji_x = placement.emoji_y = 0;
			placement.shift = text_get_shift(text);
			if (is_emoji) place_emoji(&placement, text, emoji_size, emoji_ascent);
			int cursor = 0;
			SDL_ClearError();
			TTF_GPUAtlasDrawSequence *seq = TTF_GetGPUTextDrawData(text);
			if (!seq && *SDL_GetError()) return false; // 纯空格也可能没有可绘制的字形
			for (; seq; seq = seq->next) {
				if (!append_glyphs(list, seq, text->internal, &cursor, &placement)) return false;
			}
			placement.offset += is_emoji ? emoji_size : text->internal->w;
		}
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
}

bool label_set_font(Label *label, float size, FontWeight weight) {
	TTF_Font *font = font_manager_get_font(size, weight);
	if (!font) return false;
	label->font = font;
	return true;
}

void label_init(Label *label, char *text) {
	*label = (Label){.text = text, .text_color = {0, 0, 0, 255}};
	view_init(&label->base);
	label_set_font(label, 16.0f, FONT_WEIGHT_REGULAR);
	label->base.deinit = deinit_view;
	label->base.draw_content = label_draw;
	label->base.get_min_width = view_get_min_width;
	label->base.type = VIEW_TYPE_LABEL;
	label->base.sizing_rule_horizontal = SIZING_RULE_FIT;
	label->base.sizing_rule_vertical = SIZING_RULE_FIT;
	label->base.fitting_size = fitting_size;
}
