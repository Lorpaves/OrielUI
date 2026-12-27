#include "Label.h"
#include "Renderer.h"
#include "View.h"
#include "math.h"
#include "utils.h"
#include <_stdio.h>
#include <float.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include "Font.h"
#include "Emoji.h"
#include <SDL3_ttf/SDL_textengine.h>

// emoji 不经过 SDL_ttf 的回退字体，而是单独排版：回退时组合 emoji 会被拆成多个字形，
// 大小也只能是固定的几档。只有 FontManager 提供的字体带 emoji，其他字体返回 NULL。
static const FontSet *get_emoji_set(const Label *label) {
	const FontSet *set = font_manager_find_set(label->font);
	return set && set->fallbacks[1] ? set : NULL;
}

// str 开头应当显示为 emoji 时，返回它的字节数，否则返回 0。
static size_t emoji_at(const FontSet *set, const char *str, size_t length) {
	if (!set) return 0;
	size_t emoji = emoji_length(str, length);
	const char *p = str;
	if (!emoji && (Uint8)*str < 0xE2) return 0; // 绝大多数文字到此为止，以下为 U+2000 之后的符号
	Uint32 cp = SDL_StepUTF8(&p, &length);
	if (emoji) return TTF_FontHasGlyph(set->fallbacks[1], cp) ? emoji : 0;
	// ✨ ➕ 等符号没有单独标明是 emoji，文字字体都没有时才使用 emoji 字体。
	if (cp < 0x2190 || cp > 0x2BFF || TTF_FontHasGlyph(font_manager->latin, cp)) return 0;
	if (set->fallbacks[0] && TTF_FontHasGlyph(set->fallbacks[0], cp)) return 0;
	return TTF_FontHasGlyph(set->fallbacks[1], cp) ? (size_t)(p - str) : 0;
}

// 取出开头的一个 emoji，或下一个 emoji 之前的全部文字，返回字节数。
static size_t next_run(const FontSet *set, const char *str, size_t length, bool *is_emoji) {
	size_t emoji = emoji_at(set, str, length);
	*is_emoji = emoji > 0;
	if (emoji) return emoji;
	size_t offset = 0;
	// 逐字节查找即可，UTF-8 的后续字节不会被当作 emoji 的开头。
	while (offset < length && !emoji_at(set, str + offset, length - offset)) offset++;
	return offset;
}

// 换行仍交给 SDL_ttf。所有 emoji 等宽，统一用一个简单的占位。
static const char EMOJI_PLACEHOLDER[] = "😀";
enum { PLACEHOLDER_LENGTH = sizeof EMOJI_PLACEHOLDER - 1 };

// 没有 emoji 时直接返回原文，否则返回需要 free 的副本。
static char *create_plain_text(const Label *label) {
	const FontSet *set = get_emoji_set(label);
	size_t length = SDL_strlen(label->text);
	bool is_emoji;
	if (next_run(set, label->text, length, &is_emoji) == length && !is_emoji) return label->text;

	char *plain = malloc(length * 2 + 1); // 最短的 emoji 为 3 字节，占位后变为 4 字节
	if (!plain) return NULL;
	char *out = plain;
	for (size_t i = 0; i < length;) {
		size_t emoji = emoji_at(set, label->text + i, length - i);
		if (emoji) {
			SDL_memcpy(out, EMOJI_PLACEHOLDER, PLACEHOLDER_LENGTH);
			out += PLACEHOLDER_LENGTH;
			i += emoji;
		} else {
			*out++ = label->text[i++];
		}
	}
	*out = '\0';
	return plain;
}

// 占位文本与原文的偏移对应关系。换行结果从前往后处理，只需向前推进。
typedef struct OffsetMap {
	const FontSet *set;
	const char *text;
	size_t length;
	size_t plain, original;
} OffsetMap;

static size_t map_offset(OffsetMap *map, size_t plain) {
	while (map->plain < plain && map->original < map->length) {
		size_t emoji = emoji_at(map->set, map->text + map->original, map->length - map->original);
		map->plain += emoji ? PLACEHOLDER_LENGTH : 1;
		map->original += emoji ? emoji : 1;
	}
	return map->original;
}

typedef struct LineMetrics {
	int width, ascent, height;
} LineMetrics;

// SDL_ttf 混排时让每个字体各自贴着行顶，基线并不一致。
// 这里按实际用到的字体求出共同的基线和行高，绘制时再把字形对齐到这条基线。
static bool measure_line(const Label *label, const char *str, size_t length, LineMetrics *line) {
	const FontSet *set = get_emoji_set(label);
	int below = -TTF_GetFontDescent(label->font);
	*line = (LineMetrics){.ascent = TTF_GetFontAscent(label->font)};
	for (size_t offset = 0; offset < length;) {
		bool is_emoji;
		size_t run = next_run(set, str + offset, length - offset, &is_emoji);
		if (is_emoji) {
			line->width += set->emoji_height;
			line->ascent = SDL_max(line->ascent, set->emoji_height - set->emoji_below);
			below = SDL_max(below, set->emoji_below);
			offset += run;
			continue;
		}
		TTF_Text *text = TTF_CreateText(NULL, label->font, str + offset, run);
		if (!text) return false;
		int width;
		if (!TTF_GetTextSize(text, &width, NULL)) {
			TTF_DestroyText(text);
			return false;
		}
		line->width += width;
		offset += run;
		const TTF_TextData *data = text->internal;
		for (int i = 0; i < data->num_ops; i++) {
			if (data->ops[i].cmd != TTF_DRAW_COMMAND_COPY) continue;
			const TTF_CopyOperation *glyph = &data->ops[i].copy;
			int ascent = TTF_GetFontAscent(glyph->glyph_font);
			line->ascent = SDL_max(line->ascent, ascent);
			below = SDL_max(below, -TTF_GetFontDescent(glyph->glyph_font));
			// 个别字形会超出字体标称的高度，按实际笔画留空间。
			below = SDL_max(below, glyph->dst.y + glyph->dst.h - ascent);
		}
		TTF_DestroyText(text);
	}
	line->height = line->ascent + below;
	return true;
}

static bool get_text_width(const Label *label, const char *str, size_t length, int *width) {
	LineMetrics metrics;
	if (!measure_line(label, str, length, &metrics)) return false;
	*width = metrics.width;
	return true;
}

float label_get_min_width(Label *label) {
	if (!label || !label->text || !label->font) return 0;
	const char *text = label->text;
	size_t text_len = SDL_strlen(text);
	size_t start_index = 0;
	size_t remaining = text_len;
	size_t current_len = 0;
	int max_width = 0;
	
	while (remaining > 0) {
		const char *current_text = text + start_index + current_len;
		size_t prev_remaining = remaining;
		Uint32 cp = SDL_StepUTF8(&current_text, &remaining);

		size_t len = prev_remaining - remaining;
		bool is_cp_cjk = is_cjk(cp);

		bool should_break = is_whitespce_or_newline(cp);
		// if it's whitespace or new line, we need break and calculate next word, ignore if it's cjk or not.
		if (should_break || is_cp_cjk) {
			// calculate prev word.
			int w = 0;
			// in what case current_len will be 0:
			// 	- start from text 
			// 	- meet cjk character.
			//  so if it's not cjk word.
			if (current_len > 0) {
				/// for example: 'abc def'
				if (get_text_width(label, text + start_index, current_len, &w)) {
					// printf("\nCurrent word: '%.*s', ", (int)current_len, text + start_index);
					max_width = maxf(w, max_width);
				}
				// for example: 'a你'  
				if (is_cp_cjk) {
					// printf("CJK: %d, ", is_cp_cjk);
					// need caculate current cjk word width
					if (get_text_width(label, text + start_index + current_len, len, &w)) {
						// printf("JCK word: '%.*s'\t", (int)len, text + start_index + current_len);
						max_width = maxf(w, max_width);
					}
				}
				
			} else if (is_cp_cjk) {
				// else if it is a cjk word.
				// '你好''
				if (get_text_width(label, text + start_index, len, &w)) {
					max_width = maxf(w, max_width);
				}
			} 
			if (len == 0) {
				len = 1;
			}
			start_index += (current_len + len);
			current_len = 0;
		} else {
			current_len += len;
		}
	}
	if (current_len > 0) {
		int w;
		if (get_text_width(label, text + start_index, current_len, &w)) {
			max_width = maxf(w, max_width);
			// printf("\nCurrent word: '%.*s'", (int)current_len, text + start_index);
		}
	}
	// printf("\n");
	return max_width;
}

static void clear_lines(Label *label) {
	free(label->lines);
	label->lines = NULL;
	label->line_nums = 0;
	label->text_height = 0;
}

// 追加一行。start 和 length 为原文的字节范围，draw_length 不含行尾空白。
static bool add_line(Label *label, size_t start, size_t length, size_t draw_length) {
	LineMetrics metrics;
	if (!measure_line(label, label->text + start, draw_length, &metrics)) return false;
	TextLine *lines = realloc(label->lines, (size_t)(label->line_nums + 1) * sizeof(TextLine));
	if (!lines) return false;
	label->lines = lines;
	if (label->line_nums) label->text_height += label->line_spacing;
	lines[label->line_nums++] = (TextLine){
		.start_index = start,
		.length = length,
		.draw_length = draw_length,
		.width = (float)metrics.width,
		.y = label->text_height,
		.ascent = (float)metrics.ascent
	};
	label->text_height += (float)SDL_max(TTF_GetFontLineSkip(label->font), metrics.height);
	return true;
}

static bool reached_max_lines(const Label *label) {
	return label->max_lines > 0 && label->line_nums >= label->max_lines;
}

// 追加 plain 中 [start, end) 的一行，换算回原文的字节范围。
static bool add_plain_line(Label *label, const char *plain, size_t start, size_t end, OffsetMap *map) {
	size_t trailing = 0;
	while (trailing < end - start && is_whitespce_or_newline((Uint8)plain[end - trailing - 1])) trailing++;
	if (plain != label->text) {
		start = map_offset(map, start);
		end = map_offset(map, end);
	}
	return add_line(label, start, end - start, end - start - trailing); // 行尾空白在两边相同，可以直接扣除
}

// 占位的 emoji 只有固定的几档大小，比实际大小多出的宽度。
static int get_placeholder_excess(const FontSet *set) {
	return set ? SDL_max(0, TTF_GetFontAscent(set->fallbacks[1]) - set->emoji_height) : 0;
}

static int count_placeholders(const char *str, size_t length) {
	int count = 0;
	for (size_t i = 0; i + PLACEHOLDER_LENGTH <= length; i++)
		count += !SDL_memcmp(str + i, EMOJI_PLACEHOLDER, PLACEHOLDER_LENGTH);
	return count;
}

// 返回第一行的字节数，失败时返回 0。可用宽度要加上这一行里 emoji 多算的部分，
// 而这一行有几个 emoji 又取决于宽度，所以先按全部都在这一行来算，再逐步减少到两者一致。
static size_t find_first_line(TTF_Font *font, const char *str, size_t length, int wrap, int excess) {
	for (int emoji = count_placeholders(str, length);;) {
		TTF_Text *text = TTF_CreateText(NULL, font, str, length);
		if (!text) return 0;
		size_t end = 0;
		if (TTF_SetTextWrapWidth(text, wrap + emoji * excess) && TTF_UpdateText(text)) {
			TTF_SubString line;
			for (int i = 0; !end && i < text->num_lines && TTF_GetTextSubStringForLine(text, i, &line); i++)
				end = line.length ? (size_t)(line.offset + line.length) : 0;
		}
		TTF_DestroyText(text);
		int count = count_placeholders(str, end);
		if (count >= emoji) return end;
		emoji = count;
	}
}

// 为一段不含换行符的文字分行。base 为这一段在 plain 中的偏移。
static bool layout_paragraph(Label *label, const char *plain, size_t base, size_t length, int wrap, OffsetMap *map) {
	int excess = get_placeholder_excess(map->set);
	if (excess && count_placeholders(plain + base, length)) {
		while (length && !reached_max_lines(label)) {
			size_t bytes = find_first_line(label->font, plain + base, length, wrap, excess);
			if (!bytes || !add_plain_line(label, plain, base, base + bytes, map)) return false;
			base += bytes;
			length -= bytes;
		}
		return true;
	}

	TTF_Text *text = TTF_CreateText(NULL, label->font, plain + base, length);
	if (!text) return false;
	bool ok = TTF_SetTextWrapWidth(text, wrap) && TTF_UpdateText(text);
	for (int i = 0; ok && i < text->num_lines && !reached_max_lines(label); i++) {
		TTF_SubString line;
		ok = TTF_GetTextSubStringForLine(text, i, &line);
		// 极窄宽度下 SDL_ttf 可能返回一个没有消耗任何字节的空行。
		if (!ok || !line.length) continue;
		size_t start = base + (size_t)line.offset;
		ok = add_plain_line(label, plain, start, start + (size_t)line.length, map);
	}
	TTF_DestroyText(text);
	return ok;
}

// 用逻辑字号排版。SDL_ttf 提供 UTF-8 字节范围，渲染时逐行复用。
// SDL_ttf 会把换行符也算进行宽，刚好放得下的行会被多折一次，所以按换行符分段处理。
static Size layout_lines(Label *label, float width) {
	clear_lines(label);
	if (!label->text || !*label->text || !label->font) return (Size){0};
	char *plain = create_plain_text(label);
	if (!plain) return (Size){0};
	OffsetMap map = {
		.set = get_emoji_set(label), .text = label->text, .length = SDL_strlen(label->text)
	};
	int wrap = (int)SDL_clamp(width, 1.0f, (float)SDL_MAX_SINT32 / 2);

	size_t base = 0, total = SDL_strlen(plain);
	while (base < total && !reached_max_lines(label)) {
		const char *newline = SDL_strchr(plain + base, '\n');
		size_t length = newline ? (size_t)(newline - plain) - base : total - base;
		int previous = label->line_nums;
		if (length && !layout_paragraph(label, plain, base, length, wrap, &map)) break;
		if (newline) {
			// 换行符归入这一段的最后一行，空段落单独占一行。
			if (label->line_nums > previous) {
				label->lines[label->line_nums - 1].length++;
			} else {
				size_t start = plain == label->text ? base : map_offset(&map, base);
				if (!add_line(label, start, length + 1, 0)) break;
			}
		}
		base += length + (newline ? 1 : 0);
	}

	float max_width = 0;
	for (int i = 0; i < label->line_nums; i++) max_width = SDL_max(max_width, label->lines[i].width);
	if (plain != label->text) free(plain);
	return (Size){.width = max_width, .height = label->text_height};
}

// 只按显式换行符分行时，最长一行的宽度。
static float get_natural_width(Label *label) {
	if (!label->text || !*label->text || !label->font) return 0;
	char *plain = create_plain_text(label);
	if (!plain) return 0;
	OffsetMap map = {
		.set = get_emoji_set(label), .text = label->text, .length = SDL_strlen(label->text)
	};
	int excess = get_placeholder_excess(map.set), natural = 0;
	for (size_t base = 0, total = SDL_strlen(plain); base < total;) {
		const char *newline = SDL_strchr(plain + base, '\n');
		size_t length = newline ? (size_t)(newline - plain) - base : total - base;
		size_t start = plain == label->text ? base : map_offset(&map, base);
		size_t end = plain == label->text ? base + length : map_offset(&map, base + length);
		// 整段测量和分段累加可能相差一个像素，取较大值，保证按这个宽度排版时不会折行。
		int whole = 0, sum = 0;
		if (length && TTF_GetStringSize(label->font, plain + base, length, &whole, NULL) &&
		    get_text_width(label, label->text + start, end - start, &sum)) {
			whole -= excess * count_placeholders(plain + base, length);
			natural = SDL_max(natural, SDL_max(whole, sum));
		}
		base += length + (newline ? 1 : 0);
	}
	if (plain != label->text) free(plain);
	return (float)natural;
}

static Size fitting_size(View *view, float width, float height) {
	(void)height;
	Label *label = TO_VIEW(view, Label);
	if (width == FLT_MAX) return (Size){.width = get_natural_width(label)}; // 此时只需要宽度
	return layout_lines(label, width);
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

// 一行文字的绘制位置，单位均为物理像素。整数坐标让字形与像素对齐，避免笔画发虚。
typedef struct LinePlacement {
	int left, baseline;
	int width;         // 可用宽度，小于 natural_width 时收紧字距
	int natural_width;
	int offset;        // 当前这段文字在行内的起点
	float glyph_scale; // emoji 图像缩放到实际大小的比例，普通文字为 1
	int emoji_ascent;  // emoji 顶部到基线的距离，普通文字为 0，使用字体自身的数值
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
			corner.x = (float)(line->left + new_x);
			corner.y = (float)(line->baseline - ascent + (int)SDL_lroundf((float)y * k));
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
static TTF_Text *add_text(RenderList *list, TTF_TextEngine *engine, TTF_Font *font,
		const char *str, size_t length, int *width) {
	TTF_Text **lines = render_list_reserve(list->lines, list->line_count + 1,
		&list->line_capacity, sizeof(TTF_Text *));
	if (!lines) return NULL;
	list->lines = lines;
	TTF_Text *text = TTF_CreateText(engine, font, str, length);
	if (!text) return NULL;
	list->lines[list->line_count++] = text;
	return TTF_GetTextSize(text, width, NULL) ? text : NULL;
}

// Apple Color Emoji 的部分字形（如 🤝 🥹 👨‍👩‍👧）在较小的几档尺寸中使用 FreeType 不支持的格式，
// 解码后是空白。这时改用更大的一档，绘制时再缩小。
static bool add_emoji(Renderer *r, TTF_Font *emoji_font, float scale, const char *str, size_t length) {
	const float factors[] = {1.0f, 1.6f, 3.2f, 8.0f};
	for (size_t i = 0; i < SDL_arraysize(factors); i++) {
		TTF_Font *font = renderer_get_font(r, emoji_font, scale * factors[i]);
		if (!font) return false;
		int width;
		TTF_Text *text = add_text(&r->list, r->text_engine, font, str, length, &width);
		if (!text) return false;
		if (has_glyph_image(text)) return true;
		if (i + 1 < SDL_arraysize(factors)) TTF_DestroyText(r->list.lines[--r->list.line_count]);
	}
	return true;
}

static bool SDLCALL label_draw(const View *v, ViewDrawContext *ctx) {
	const Label *label = (const Label *)v;
	Renderer *r = ctx->renderer;
	float scale = ctx->scale;
	if (!label->text || !*label->text || !label->text_color.a) return true;
	if (!r->text_engine || !label->font) return SDL_SetError("Label needs a font and a GPU text engine");
	if (!label->line_nums) return true;
	RenderList *list = &r->list;
	TTF_Font *font = renderer_get_font(r, label->font, scale);
	if (!font) return false;
	const FontSet *set = get_emoji_set(label);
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
		if (!line.draw_length) continue;
		const char *str = label->text + line.start_index;

		// emoji 使用单独的字体，一行可能分成几段。先创建全部文字，得到整行宽度。
		Uint32 first_run = list->line_count;
		int pixel_width = 0;
		for (size_t offset = 0; offset < line.draw_length;) {
			bool is_emoji;
			int run_width = emoji_size;
			size_t run = next_run(set, str + offset, line.draw_length - offset, &is_emoji);
			if (is_emoji) {
				if (!add_emoji(r, set->fallbacks[1], scale, str + offset, run)) return false;
			} else if (!add_text(list, r->text_engine, font, str + offset, run, &run_width)) {
				return false;
			}
			pixel_width += run_width;
			offset += run;
		}

		// 高分屏下字距取整可能让整行多出几像素，收紧字距以免截掉最后一个字。
		int available = (int)(width * scale);
		bool tighten = line.width <= width && pixel_width > available;
		int line_width = tighten ? available : pixel_width;
		LinePlacement placement = {
			.left = (int)SDL_lroundf(left * scale + (width * scale - (float)line_width) * v->alignment_x),
			.baseline = (int)SDL_lroundf((start_y + line.y + line.ascent) * scale),
			.width = line_width, .natural_width = pixel_width,
			.scale = scale, .color = color, .clip = visible, .mask = ctx->mask
		};
		for (Uint32 j = first_run; j < list->line_count; j++) {
			TTF_Text *text = list->lines[j];
			TTF_Font *text_font = TTF_GetTextFont(text);
			bool is_emoji = set && !TTF_FontIsScalable(text_font);
			placement.glyph_scale = is_emoji ? (float)emoji_size / (float)TTF_GetFontAscent(text_font) : 1.0f;
			placement.emoji_ascent = is_emoji ? emoji_ascent : 0;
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
	return label;
}
static void deinit_view(View *view) {
	label_deinit(TO_VIEW(view, Label));
}

void label_deinit(Label *label) {
	if (label) clear_lines(label);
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
