#include "TextDraw.h"
#include "ImageDraw.h"
#include "Graphics/Renderer.h"
#include "Foundation/utils.h"
#include <SDL3_ttf/SDL_textengine.h>

// MARK: ---Glyph---
// 粗细变化的途中，由两种粗细按比例相加。
typedef struct GlyphBlend {
	const TTF_TextData *ends[2]; // 起点和终点的排版
	const TTF_Font *base;        // 其余字形来自后备字体（中文）
	float base_share, fallback_share; // 正在绘制的这种粗细占的比例
} GlyphBlend;

// 粗细变化的途中，每个字的中心在起点和终点的位置之间过渡。
typedef struct LineBlend {
	bool active;
	float ratio;
	// 静止在起点或终点时，标签与最终位置的距离是现在的多少倍，0 表示这一端就是最终的样子。
	// 由此得到两端静止时的准确位置，动画开始和结束时才不会跳动。
	float distances[2];
	float offsets[2], widths[2], natural_widths[2]; // 含义与 LinePlacement 相同
} LineBlend;

// 文字使用的渐变，area 为它的范围，包括 ctx 的 offset。
typedef struct TextGradient {
	const Gradient *gradient;
	const Gradient *mixed; // 从一种类型变为另一种的途中，每种类型各一个，否则为 NULL
	float weights[GRADIENT_TYPE_COUNT];
	SDL_FRect area;
} TextGradient;

// 一行文字的绘制位置，单位均为物理像素。整数坐标让字形与像素对齐，避免笔画发虚。
// 粗细变化的途中允许小数，否则每个字会来回跳动。
typedef struct LinePlacement {
	float left;
	int baseline;
	float width;         // 可用宽度，与 natural_width 不同时略微调整字距
	float natural_width;
	float offset;        // 当前这段文字在行内的起点
	const GlyphBlend *blend;
	const LineBlend *line;
	float glyph_scale; // emoji 图像缩放到实际大小的比例，普通文字为 1
	int emoji_ascent;  // emoji 顶部到基线的距离，普通文字为 0，使用字体自身的数值
	int emoji_x, emoji_y; // 不同字体的 emoji 图像大小和留白不同，移动到方形区域的正中
	int shift;         // SDL_ttf 为高出的笔画下移的距离
	float scale;
	SDL_FColor color;
	const TextGradient *gradient; // 不为 NULL 时代替 color 的颜色
	const TextBlock *block;
	const ViewDrawContext *ctx;
	size_t text_start; // 这段文字从哪里开始，用于 get_color 和 gap
	TextExpansion expansion; // 两端对齐时拉开多少
	const TextRun *run;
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

// 字距按整行的宽度调整后，字形左边缘的位置。
static float fit_glyph(float x, float glyph_width, float width, float natural_width) {
	if (width == natural_width || natural_width <= 0) return x;
	x = SDL_roundf(x * width / natural_width);
	return width < natural_width ? SDL_min(x, width - SDL_ceilf(glyph_width)) : x;
}

// 两端对齐时，这个字形移动多少。从右向左的文字，靠前的字在右边。
static float get_gap_shift(const LinePlacement *line, size_t offset) {
	if (line->expansion.space == 0 && line->expansion.letter == 0) return 0;
	const TextLayout *layout = line->block->layout;
	const TextGaps before = text_layout_get_gaps(layout, line->text_start), here = text_layout_get_gaps(layout, line->text_start + offset);
	const float own = text_expansion_get_distance(line->expansion, (TextGaps){here.spaces - before.spaces, here.letters - before.letters});
	return SDL_roundf(line->run->level % 2 ? text_expansion_get_distance(line->expansion, line->run->gaps) - own : own);
}

// 粗细变化的途中，第 index 个字形左边缘的位置。不同粗细的同一个字中心对齐。
static float get_blended_x(const LinePlacement *line, const TTF_TextData *data, int index, float x, float width) {
	const LineBlend *blend = line->line;
	float centers[2];
	for (int i = 0; i < 2; i++) {
		float end_x = x, end_width = width;
		const TTF_TextData *end = line->blend ? line->blend->ends[i] : NULL;
		if (end && end->num_ops == data->num_ops && end->ops[index].cmd == TTF_DRAW_COMMAND_COPY) {
			end_x = (float)end->ops[index].copy.dst.x;
			end_width = (float)end->ops[index].copy.dst.w;
		}
		centers[i] = fit_glyph(blend->offsets[i] + end_x, end_width, blend->widths[i], blend->natural_widths[i]) + end_width / 2;
	}
	return centers[0] + (centers[1] - centers[0]) * blend->ratio - width / 2;
}

// 把 rect 分成小块，每个顶点为几种类型按比例混合的颜色。只在动画途中使用。
static bool add_mixed_mesh(GradientMesh *mesh, const TextGradient *gradient, SDL_FRect rect) {
	const float size = 6;
	int columns = SDL_clamp((int)SDL_ceilf(rect.w / size), 1, 8), rows = SDL_clamp((int)SDL_ceilf(rect.h / size), 1, 8);
	int count = mesh->count + columns * rows * 6;
	if (count > mesh->capacity) {
		GradientVertex *vertices = SDL_realloc(mesh->vertices, (size_t)count * 2 * sizeof *vertices);
		if (!vertices) return false;
		mesh->vertices = vertices;
		mesh->capacity = count * 2;
	}
	GradientVertex grid[9][9];
	for (int y = 0; y <= rows; y++) {
		for (int x = 0; x <= columns; x++) {
			GradientVertex *vertex = &grid[y][x];
			vertex->pos = (SDL_FPoint){rect.x + rect.w * (float)x / (float)columns, rect.y + rect.h * (float)y / (float)rows};
			SDL_FColor sum = {0};
			for (int i = 0; i < GRADIENT_TYPE_COUNT; i++) {
				if (gradient->weights[i] <= 0) continue;
				SDL_FColor color = gradient_get_color(&gradient->mixed[i], gradient->area, vertex->pos);
				float share = color.a * gradient->weights[i]; // 透明的颜色不影响混合的结果
				sum = (SDL_FColor){sum.r + color.r * share, sum.g + color.g * share, sum.b + color.b * share, sum.a + share};
			}
			if (sum.a > 0) sum = (SDL_FColor){sum.r / sum.a, sum.g / sum.a, sum.b / sum.a, sum.a};
			vertex->color = sum;
		}
	}
	static const int order[6][2] = {{0, 0}, {1, 0}, {1, 1}, {1, 1}, {0, 1}, {0, 0}};
	for (int y = 0; y < rows; y++) {
		for (int x = 0; x < columns; x++) {
			for (int i = 0; i < 6; i++) mesh->vertices[mesh->count++] = grid[y + order[i][1]][x + order[i][0]];
		}
	}
	return true;
}

// 把从 first 开始的字形，换成按渐变着色的许多小三角形。每个字形原来为 6 个顶点。
static bool apply_gradient(RenderList *list, Uint32 first, const TextGradient *gradient, float scale) {
	Uint32 count = list->vertex_count - first;
	TextVertex *glyphs = SDL_malloc(count * sizeof *glyphs);
	if (!glyphs) return false;
	SDL_memcpy(glyphs, list->vertices + first, count * sizeof *glyphs);
	list->vertex_count = first;
	GradientMesh mesh = {0};
	bool ok = true;
	for (Uint32 i = 0; ok && i + 6 <= count; i += 6) {
		const TextVertex *low = &glyphs[i], *high = low; // 左上角和右下角
		for (Uint32 k = i + 1; k < i + 6; k++) {
			if (glyphs[k].pos.x + glyphs[k].pos.y < low->pos.x + low->pos.y) low = &glyphs[k];
			if (glyphs[k].pos.x + glyphs[k].pos.y > high->pos.x + high->pos.y) high = &glyphs[k];
		}
		SDL_FRect rect = {low->pos.x, low->pos.y, high->pos.x - low->pos.x, high->pos.y - low->pos.y};
		if (rect.w <= 0 || rect.h <= 0) continue;
		mesh.count = 0;
		ok = gradient->mixed ? add_mixed_mesh(&mesh, gradient, rect) : gradient_add_mesh(&mesh, gradient->gradient, rect, gradient->area, scale);
		TextVertex *vertices = ok ? render_list_add_vertices(list, (Uint32)mesh.count) : NULL;
		ok = ok && vertices;
		for (int k = 0; ok && k < mesh.count; k++) {
			const GradientVertex *vertex = &mesh.vertices[k];
			vertices[k] = (TextVertex){
				.pos = vertex->pos, .color = {vertex->color.r, vertex->color.g, vertex->color.b, vertex->color.a * low->color.a},
				.uv = {
					low->uv.x + (high->uv.x - low->uv.x) * (vertex->pos.x - rect.x) / rect.w,
					low->uv.y + (high->uv.y - low->uv.y) * (vertex->pos.y - rect.y) / rect.h
				}
			};
		}
	}
	SDL_free(mesh.vertices);
	SDL_free(glyphs);
	return ok;
}

static bool is_shown(const TextBlock *block, size_t offset) {
	return !block->limits_range || (offset >= block->shown_range.start && offset - block->shown_range.start < block->shown_range.length);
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
	bool shown = true;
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
			float glyph_x = SDL_roundf((float)x * k), glyph_width = (float)glyph->dst.w * k;
			float new_x = line->line ? get_blended_x(line, data, *cursor - 1, glyph_x, glyph_width)
				: fit_glyph(line->offset + glyph_x, glyph_width, line->width, line->natural_width);
			new_x += get_gap_shift(line, (size_t)glyph->text_offset);
			if (line->blend) {
				color.a = line->color.a * (glyph->glyph_font == line->blend->base ? line->blend->base_share : line->blend->fallback_share);
			}
			shown = is_shown(line->block, line->text_start + (size_t)glyph->text_offset);
			SDL_Color own;
			if (line->block->get_color && seq->image_type == TTF_IMAGE_ALPHA) {
				const bool colored = line->block->get_color(line->block->context, line->text_start + (size_t)glyph->text_offset, &own);
				color = colored ? view_resolve_color(line->ctx, own) : line->color;
				if (colored) color.a *= line->ctx->opacity;
			}
			int ascent = line->emoji_ascent ? line->emoji_ascent : (int)SDL_lroundf((float)TTF_GetFontAscent(glyph->glyph_font) * k);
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
			.color = {color.r, color.g, color.b, shown ? color.a : 0}
		};
	}
	SDL_FRect bounds = {(float)line->clip.x, (float)line->clip.y, (float)line->clip.w, (float)line->clip.h};
	if (line->blend) bounds = get_vertex_bounds(vertices, count, line->scale); // 决定离屏纹理的大小，越小越好
	// 彩色的 emoji 不使用渐变。
	if (line->gradient && seq->image_type == TTF_IMAGE_ALPHA && !apply_gradient(list, first, line->gradient, line->scale)) return false;
	return render_list_append(list, (DrawCommand){
		.kind = line->blend ? DRAW_TEXT_ADD : DRAW_TEXT, .first = first, .count = list->vertex_count - first,
		.texture = seq->atlas_texture, .clip = line->clip, .mask = line->mask
	}, bounds);
}

// 图集放不下太大的字形，超过这个字号（物理像素）时按它生成，绘制时再放大。
#define MAX_GLYPH_SIZE (TEXT_ATLAS_SIZE / 2.0f)

static float get_enlargement(const TextRun *run, float scale) {
	return TTF_FontIsScalable(run->font) ? SDL_max(1.0f, TTF_GetFontSize(run->font) * scale / MAX_GLYPH_SIZE) : 1;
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
static SDL_Rect get_line_clip(const TextBlock *block, int line, TTF_Text **texts, const TextRun *runs, int count,
	int baseline, SDL_Rect clip, bool fits, float scale) {
	int above = 0, bottom = clip.y + clip.h;
	for (int i = 0; fits && i < count; i++) {
		if (!runs[i].text_count) continue;
		TTF_Text *text = *texts;
		texts += runs[i].text_count;
		if (runs[i].is_emoji) continue; // emoji 的大小已经包含在行高中
		float larger = get_enlargement(&runs[i], scale);
		if (line == 0) above = SDL_max(above, (int)SDL_lroundf((float)text_get_shift(text) * larger));
		if (line == block->line_count - 1) bottom = SDL_max(bottom, baseline - (int)SDL_lroundf((float)TTF_GetFontDescent(TTF_GetTextFont(text)) * larger));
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
		.width = (float)box.w / ctx->scale, .height = (float)box.h / ctx->scale, .background = background_color(color), .opacity = 1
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

static SDL_Color get_text_color(const TextBlock *block, const TextStyle *style) {
	if (style->attributes & TEXT_COLOR) return style->color;
	return text_style_is_link(style) ? block->link_color : block->color;
}

// (x, baseline) 为这段文字的起点。above 为真时画删除线，否则画下划线。
static bool draw_run_line(ViewDrawContext *ctx, const TextBlock *block, const TextRun *run, int x, int width, int baseline, bool above) {
	const TextStyle *style = &run->style->run.style;
	TextLineStyle line = above ? (style->attributes & TEXT_STRIKETHROUGH ? style->strikethrough : TEXT_LINE_NONE)
		: style->attributes & TEXT_UNDERLINE ? style->underline : text_style_is_link(style) ? TEXT_LINE_SINGLE : TEXT_LINE_NONE;
	if (line == TEXT_LINE_NONE) return true;
	const FontSet *set = run->style->set;
	float size = (set ? set->spec.size : TTF_GetFontSize(run->style->font)) * ctx->scale;
	bool bold = set && set->spec.weight == FONT_WEIGHT_BOLD;
	float position = above ? -STRIKETHROUGH_POSITION : bold ? BOLD_UNDERLINE_POSITION : UNDERLINE_POSITION;
	return draw_text_line(ctx, line, x, width, (float)baseline + position * size,
		(bold ? BOLD_UNDERLINE_THICKNESS : UNDERLINE_THICKNESS) * size,
		style->attributes & TEXT_LINE_COLOR ? style->line_color : get_text_color(block, style));
}

// MARK: ---Line---
typedef struct LineArea {
	float left, width; // 逻辑坐标，已经去掉缩进
	float moved, grown; // 动画途中，left 和 width 比最终的多出多少
	int baseline;
	SDL_Rect clip;
	bool fits;
	const TextGradient *gradient;
} LineArea;

static bool is_changing_weight(const TextBlock *block, const View *view) {
	// 直到动画走完才换成静止的画法。提前切换时，位置还差一点，取整后会跳动一下。
	return animation_has_state(view) && SDL_fabsf(block->shown_weight - font_get_weight(block->font)) > 0.01f;
}

// 粗细变化的途中，依次创建 steps 和 ends 两种文字。
static bool add_blended_texts(Renderer *r, TextRun *run, float scale, float weight, LineBlend *blend) {
	BlendedFont font;
	if (!renderer_get_blended_font(r, run->font, scale, weight, &font)) return false;
	float final = font_get_weight(run->font), *widths = run->end_widths, ignored;
	for (int i = 0; i < 2; i++) {
		if (!add_text(&r->list, r->blend_engine, font.steps[i], run, &ignored)) return false;
	}
	for (int i = 0; i < 2; i++) {
		if (!add_text(&r->list, r->text_engine, font.ends[i], run, &widths[i])) return false;
		blend->distances[i] = (font.weights[i] - final) / (weight - final);
	}
	run->pixel_width = widths[0] + (widths[1] - widths[0]) * font.ratio;
	run->text_count = 4;
	blend->active = true;
	blend->ratio = font.ratio;
	return true;
}

// 创建一行中的全部文字，填写每一段的宽度，返回总宽度，出错时返回 -1。
static float create_texts(Renderer *r, const TextBlock *block, TextRun *runs, int count, float scale, bool changing, LineBlend *blend) {
	float total = 0, measured = 0;
	for (int i = 0; i < count; i++) {
		const TextRunStyle *style = runs[i].style;
		float *width = &runs[i].pixel_width, larger = get_enlargement(&runs[i], scale);
		runs[i].text_count = !runs[i].is_attachment && !runs[i].is_tab;
		measured += (float)runs[i].width;
		if (runs[i].is_tab) {
			*width = SDL_max(1, SDL_roundf(measured * scale) - total); // 之后的文字上下对齐
		} else if (runs[i].is_attachment) {
			*width = SDL_roundf(SDL_ceilf(style->width) * scale);
		} else if (runs[i].is_emoji) {
			if (!add_emoji(r, &runs[i], scale / larger)) return -1;
			*width = SDL_roundf((float)style->set->emoji_height * scale);
		} else if (changing && larger == 1 && style->set && runs[i].font == style->set->base && !(style->run.style.attributes & TEXT_WEIGHT)) {
			// 只有没有指定粗细的文字才会变化。
			if (!add_blended_texts(r, &runs[i], scale, block->shown_weight, blend)) return -1;
		} else {
			TTF_Font *font = renderer_get_font(r, runs[i].font, scale / larger);
			if (!font || !add_text(&r->list, r->text_engine, font, &runs[i], width)) return -1;
			*width *= larger;
		}
		if (runs[i].text_count <= 1) runs[i].end_widths[0] = runs[i].end_widths[1] = *width;
		for (int k = 0; k < 2; k++) blend->natural_widths[k] += runs[i].end_widths[k];
		total += *width;
	}
	return total;
}

static bool draw_glyphs(RenderList *list, TTF_Text *text, const TextRun *run, LinePlacement *placement) {
	const FontSet *set = run->style->set;
	float scale = placement->scale;
	placement->glyph_scale = get_enlargement(run, scale);
	placement->emoji_ascent = placement->emoji_x = placement->emoji_y = 0;
	placement->shift = (int)SDL_lroundf((float)text_get_shift(text) * placement->glyph_scale);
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
			.ends = {texts[2]->internal, texts[3]->internal}, .base = font.steps[i],
			.base_share = i ? font.step_ratio : 1 - font.step_ratio, .fallback_share = i ? font.chinese_ratio : 1 - font.chinese_ratio
		};
		placement.blend = &blend;
		if (!draw_glyphs(list, texts[i], run, &placement)) return false;
	}
	render_list_end_group(list, NULL);
	return true;
}

// 粗细变化的途中，确定起点和终点的行宽，返回这一行现在的宽度。
// correction 为起点对齐到像素需要移动的距离，静止时整行对齐到像素，途中在两端之间过渡。
static float place_blended_line(LineBlend *blend, const TextLine *line, const LineArea *area, float scale, float alignment, float *correction) {
	float corrections[2];
	for (int i = 0; i < 2; i++) {
		// 去掉浮点误差，否则正好在半个像素时，取整的结果会与静止时不同。
		float extra = blend->distances[i] - 1, natural = blend->natural_widths[i];
		float left = SDL_roundf((area->left + area->moved * extra) * 256) / 256, width = SDL_roundf((area->width + area->grown * extra) * 256) / 256;
		float available = SDL_floorf(width * scale);
		// 超出很多时是本来就放不下，静止时也不收紧字距。
		bool fits = blend->distances[i] == 0 ? line->width <= width : natural < available * 1.03f + 2;
		blend->widths[i] = fits && natural > available ? available : natural;
		float start = left * scale + (width * scale - blend->widths[i]) * alignment;
		corrections[i] = SDL_roundf(start) - start;
	}
	*correction = corrections[0] + (corrections[1] - corrections[0]) * blend->ratio;
	return blend->widths[0] + (blend->widths[1] - blend->widths[0]) * blend->ratio;
}

static bool draw_line(const TextBlock *block, const View *view, ViewDrawContext *ctx, int index, LineArea area) {
	const TextLine *line = &block->lines[index];
	Renderer *r = ctx->renderer;
	RenderList *list = &r->list;
	float scale = ctx->scale;
	int run_count;
	TextRun *runs = text_layout_get_runs(block->layout, line, &run_count);
	if (!runs) return false;
	Uint32 next_text = list->line_count;
	bool changing = is_changing_weight(block, view);
	LineBlend blend = {0};
	float pixel_width = create_texts(r, block, runs, run_count, scale, changing, &blend);
	if (pixel_width < 0) return false;
	changing = blend.active;

	ViewDrawContext inner = *ctx;
	SDL_Rect clip = get_line_clip(block, index, list->lines + next_text, runs, run_count, area.baseline, area.clip, area.fits, scale);
	if (!SDL_GetRectIntersection(&clip, &ctx->clip, &inner.clip)) return true;

	// 高分屏下字距取整可能让整行多出几像素，收紧字距以免截掉最后一个字。
	float available = SDL_floorf(area.width * scale);
	// 两端对齐时，按实际的宽度重新分配，右边缘才正好对齐。
	const bool expanded = text_line_is_expanded(line);
	const TextExpansion expansion = expanded ? text_line_get_expansion(line, line->width * scale - pixel_width, line->gap_size * scale) : (TextExpansion){0};
	if (expanded) available = SDL_floorf(line->width * scale);
	bool tighten = !changing && (line->width <= area.width || expanded) && pixel_width > available;
	float alignment = text_line_get_alignment(line, view->alignment_x), correction = 0;
	float line_width = changing ? place_blended_line(&blend, line, &area, scale, alignment, &correction) : tighten ? available : pixel_width;
	// 视图的位置在布局时已经确定，这时每一段文字都放到测量时的位置，不会与它们错开。
	bool anchored = false;
	for (int i = 0; i < run_count; i++) anchored |= runs[i].is_attachment && runs[i].style->run.attachment.view;
	if (anchored && !expanded) line_width = line->width * scale;
	if (expanded) anchored = false; // 视图的位置同样按拉开之后的计算
	float measured = 0;
	float left = area.left * scale + (area.width * scale - line_width) * alignment;
	if (!anchored) left += correction;
	LinePlacement placement = {
		.left = changing ? left : SDL_roundf(left),
		.width = line_width, .natural_width = pixel_width, .scale = scale, .clip = inner.clip, .mask = ctx->mask,
		.line = changing ? &blend : NULL, .block = block, .ctx = ctx, .expansion = expansion
	};
	const float first_left = placement.left;
	float opened = 0; // 前面的几段一共拉开多少
	for (int i = 0; i < run_count; i++) {
		TextRunStyle linked;
		const size_t offset = (size_t)(runs[i].text - text_layout_get_text(block->layout));
		if (block->style_link && text_style_is_link(&runs[i].style->run.style)) {
			linked = *runs[i].style;
			block->style_link(block->context, offset, &linked.run.style);
			runs[i].style = &linked;
		}
		placement.text_start = offset;
		placement.run = &runs[i];
		const TextRunStyle *run_style = runs[i].style;
		const TextStyle *style = &run_style->run.style;
		const TextAttachment *attachment = &run_style->run.attachment;
		bool is_attachment = runs[i].is_attachment;
		if (anchored) {
			placement.left = SDL_roundf(left + measured * scale);
			placement.offset = 0;
			placement.width = (float)runs[i].width * scale;
			placement.natural_width = runs[i].pixel_width;
			measured += (float)runs[i].width;
			for (int k = 0; k < 2; k++) {
				blend.offsets[k] = 0;
				blend.widths[k] = placement.width;
				blend.natural_widths[k] = runs[i].end_widths[k];
			}
		}
		// 调整字距后每一段的实际位置。
		float ratio = placement.natural_width > 0 ? placement.width / placement.natural_width : 1;
		int x = (int)SDL_lroundf(placement.left + placement.offset * ratio);
		const float extra = text_expansion_get_distance(expansion, runs[i].gaps);
		int width = (int)SDL_lroundf(placement.left + (placement.offset + runs[i].pixel_width) * ratio + extra) - x;
		int baseline = area.baseline - (int)SDL_lroundf(run_style->raise * scale);
		int top = baseline - (int)SDL_lroundf((float)TTF_GetFontAscent(run_style->font) * scale);
		int height = (int)SDL_lroundf((float)(TTF_GetFontAscent(run_style->font) - TTF_GetFontDescent(run_style->font)) * scale);
		const bool decorated = is_shown(block, offset) && (!runs[i].length || is_shown(block, offset + runs[i].length - 1)); // 只有一部分时不画背景和线
		if (decorated && style->attributes & TEXT_BACKGROUND && !draw_box(&inner, (SDL_Rect){x, top, width, height}, style->background)) return false;
		if (block->on_run) {
			float run_top = is_attachment ? (float)baseline / scale - run_style->ascent : (float)top / scale;
			block->on_run(block->context, &runs[i], (SDL_FRect){
				(float)x / scale - ctx->offset_x - view->x, run_top - ctx->offset_y - view->y,
				(float)width / scale, is_attachment ? run_style->height : (float)height / scale
			});
		}
		if (decorated && !draw_run_line(&inner, block, &runs[i], x, width, baseline, false)) return false;
		if (is_attachment) {
			// 视图作为子视图绘制。
			SDL_FRect rect = {(float)x / scale, (float)baseline / scale - run_style->ascent, run_style->width, run_style->height};
			if (decorated && !attachment->view && !image_draw_surface(&inner, attachment->image, rect, (SDL_FRect){0, 0, 1, 1})) return false;
		} else if (!runs[i].is_tab) {
			placement.color = view_resolve_color(ctx, get_text_color(block, style));
			placement.color.a *= ctx->opacity;
			// 单独指定了颜色的部分和链接不使用渐变。
			placement.gradient = style->attributes & TEXT_COLOR || text_style_is_link(style) ? NULL : area.gradient;
			if (placement.gradient) placement.color.a = ctx->opacity;
			placement.baseline = baseline;
			TTF_Text **texts = list->lines + next_text;
			next_text += (Uint32)runs[i].text_count;
			if (runs[i].text_count > 1 ? !draw_blended(&inner, texts, &runs[i], placement, block->shown_weight)
				: !draw_glyphs(list, *texts, &runs[i], &placement)) return false;
		}
		if (decorated && !draw_run_line(&inner, block, &runs[i], x, width, baseline, true)) return false;
		placement.offset += runs[i].pixel_width;
		opened += extra;
		if (expanded) placement.left = first_left + SDL_roundf(opened); // 字形与像素对齐
		for (int k = 0; k < 2; k++) blend.offsets[k] += runs[i].end_widths[k];
	}
	return true;
}

// MARK: ---Block---
// area 为文字所在的区域，一般就是 view 自己。
static bool draw_lines(const TextBlock *block, const View *view, const View *area, ViewDrawContext *ctx) {
	bool resizing = animation_is_resizing(view);
	float scale = ctx->scale;
	float left = area->x + ctx->offset_x + area->padding.left;
	float top = area->y + ctx->offset_y + area->padding.top;
	float width = area->width - area->padding.left - area->padding.right;
	float height = area->height - area->padding.top - area->padding.bottom;
	if ((width <= 0 || height <= 0) && !resizing) return true;
	SDL_Rect clip = {
		.x = (int)SDL_floorf(left * scale),
		.y = (int)SDL_floorf(top * scale)
	};
	clip.w = (int)SDL_ceilf((left + width) * scale) - clip.x;
	clip.h = (int)SDL_ceilf((top + height) * scale) - clip.y;
	SDL_Rect visible;
	if (!resizing && !SDL_GetRectIntersection(&clip, &ctx->clip, &visible)) return true;
	float start_y = top + (height - block->height) * area->alignment_y;
	float moved = 0, grown = area == view ? animation_get_extra_width(view) : 0;
	for (const View *moving = area == view ? view : NULL; moving; moving = moving->parent) moved += animation_get_shift(moving).x;
	size_t bytes = SDL_strlen(block->text);
	bool changed = !text_layout_matches(block->layout, block->attributed);
	TextGradient gradient = {.gradient = block->gradient, .area = block->gradient_area};
	gradient.area.x += ctx->offset_x;
	gradient.area.y += ctx->offset_y;
	gradient.mixed = animation_get_gradients(view, block->gradient, gradient.weights);
	Gradient resolved, mixed[GRADIENT_TYPE_COUNT];
	if (gradient.gradient) gradient.gradient = gradient_resolve(gradient.gradient, ctx->dark, &resolved);
	if (gradient.mixed) {
		for (int i = 0; i < GRADIENT_TYPE_COUNT; i++) {
			const Gradient *part = gradient_resolve(&gradient.mixed[i], ctx->dark, &mixed[i]);
			if (part != &mixed[i]) mixed[i] = *part;
		}
		gradient.mixed = mixed;
	}
	if (gradient.gradient && gradient_is_wide(gradient.gradient, false)) ctx->renderer->list.has_deep_color = true;
	for (int i = 0; i < block->line_count; i++) {
		const TextLine *line = &block->lines[i];
		if (changed || line->start_index > bytes || line->length > bytes - line->start_index)
			return SDL_SetError("Label text changed, call view_layout before view_draw");
		if (!line->draw_length && !line->ellipsis) continue;
		LineArea place = {
			.left = left + line->indent, .width = width - line->indent - line->tail_indent,
			.moved = moved, .grown = grown,
			.baseline = (int)SDL_lroundf((start_y + line->y + line->ascent) * scale),
			.clip = clip, .fits = block->height <= height + 0.5f, .gradient = block->gradient ? &gradient : NULL
		};
		// 动画改变大小的途中，文字已经按最终的大小换行，不裁剪。
		if (resizing) place.clip = ctx->clip, place.fits = false;
		if (!draw_line(block, view, ctx, i, place)) return false;
	}
	return true;
}

typedef struct ScaledText {
	View base;
	const TextBlock *block;
	const View *view;
} ScaledText;

// 链接的位置也换算到缩放之后。
static void scale_run(void *context, const TextRun *run, SDL_FRect rect) {
	const ScaledText *text = context;
	const View *box = &text->base;
	float x = box->x + box->width / 2 - text->view->x, y = box->y + box->height / 2 - text->view->y, ratio = box->transform.scale_x;
	text->block->on_run(text->block->context, run, (SDL_FRect){
		x + (rect.x - x) * ratio, y + (rect.y - y) * ratio, rect.w * ratio, rect.h * ratio
	});
}

static bool SDLCALL draw_scaled(const View *box, ViewDrawContext *ctx) {
	ScaledText *text = TO_VIEW(box, ScaledText);
	TextBlock block = *text->block;
	if (block.on_run) {
		block.on_run = scale_run;
		block.context = text;
	}
	// 渐变相对于视图，换算到缩放之前。
	float x = box->x + box->width / 2, y = box->y + box->height / 2;
	SDL_FRect *shown = &block.gradient_area;
	*shown = (SDL_FRect){x + (shown->x - x) / box->transform.scale_x, y + (shown->y - y) / box->transform.scale_y, shown->w / box->transform.scale_x, shown->h / box->transform.scale_y};
	return draw_lines(&block, text->view, box, ctx);
}

float text_block_get_scale(const TextBlock *block, const View *view) {
	float size = block->font ? TTF_GetFontSize(block->font) : 0;
	float ratio = animation_has_state(view) && size > 0 ? block->shown_size / size : 1;
	return SDL_fabsf(ratio - 1) < 1e-3f ? 1 : ratio;
}

bool text_block_draw(const TextBlock *block, const View *view, ViewDrawContext *ctx) {
	if (!ctx->renderer->text_engine || !block->font) return SDL_SetError("Label needs a font and a GPU text engine");
	if (!block->line_count) return true;
	TextBlock own = *block;
	own.gradient_area = (SDL_FRect){view->x, view->y, view->width, view->height};
	block = &own;
	float ratio = text_block_get_scale(block, view);
	if (ratio == 1) return draw_lines(block, view, view, ctx);

	// 字号变化的途中，文字已经按最终的字号排好，再整体缩放，缩放后正好占满现在的区域。
	float width = view->width - view->padding.left - view->padding.right;
	float height = view->height - view->padding.top - view->padding.bottom;
	if (ratio <= 0 || width <= 0 || height <= 0) return true;
	ScaledText text = {.block = block, .view = view};
	View *box = &text.base;
	view_init(box);
	box->width = width / ratio;
	box->height = height / ratio;
	box->x = view->x + view->padding.left + (width - box->width) / 2;
	box->y = view->y + view->padding.top + (height - box->height) / 2;
	box->alignment_x = view->alignment_x;
	box->alignment_y = view->alignment_y;
	box->transform.scale_x = box->transform.scale_y = ratio;
	static const ViewClass scaled_class = {.draw_content = draw_scaled};
	box->view_class = &scaled_class;
	return view_draw_tree(box, ctx);
}
