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

float label_get_min_width(Label *label) {

	if (label == NULL) { return 0; }
	const char *text = label->text;
	if (text == NULL || label->font == NULL) {
		return 0;
	}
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
			int h = 0;
			// in what case current_len will be 0:
			// 	- start from text 
			// 	- meet cjk character.
			//  so if it's not cjk word.
			if (current_len > 0) {
				/// for example: 'abc def'
				if (TTF_GetStringSize(label->font, text + start_index, current_len, &w, &h)) {
					// printf("\nCurrent word: '%.*s', ", (int)current_len, text + start_index);
					max_width = maxf(w, max_width);
				}
				// for example: 'a你'  
				if (is_cp_cjk) {
					// printf("CJK: %d, ", is_cp_cjk);
					// need caculate current cjk word width
					if (TTF_GetStringSize(label->font, text + start_index+current_len, len, &w, &h)) {
						// printf("JCK word: '%.*s'\t", (int)len, text + start_index + current_len);
						max_width = maxf(w, max_width);
					}
				}
				
			} else if (is_cp_cjk) {
				// else if it is a cjk word.
				// '你好''
				if (TTF_GetStringSize(label->font, text + start_index, len, &w, &h)) {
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
		int w, h;
		if (TTF_GetStringSize(label->font, text+start_index, current_len, &w, &h)) {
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

// 用逻辑字号排版。SDL_ttf 提供 UTF-8 字节范围，渲染时逐行复用。
static Size layout_lines(Label *label, float width) {
	clear_lines(label);
	if (!label->text || !*label->text || !label->font) return (Size){0};

	TTF_Text *text = TTF_CreateText(NULL, label->font, label->text, 0);
	if (!text) return (Size){0};
	int wrap = (int)SDL_clamp(width, 1.0f, (float)SDL_MAX_SINT32 / 2);
	int w = 0;
	if (!TTF_SetTextWrapWidth(text, wrap) || !TTF_GetTextSize(text, &w, NULL))
		goto done;

	label->lines = calloc(text->num_lines, sizeof(TextLine));
	if (!label->lines) goto done;
	int line_skip = TTF_GetFontLineSkip(label->font);
	for (int i = 0; i < text->num_lines; i++) {
		TTF_SubString line;
		if (!TTF_GetTextSubStringForLine(text, i, &line)) break;
		// 极窄宽度下 SDL_ttf 可能返回一个没有消耗任何字节的空行。
		if (!line.length) continue;
		const char *str = label->text + line.offset;
		// 一行刚好填满时，SDL_ttf 有时会把紧跟的换行符单独列为一行。
		// 让它归入前一行，保留连续换行产生的真正空行。
		if (label->line_nums && line.offset > 0 && (*str == '\n' || *str == '\r') &&
		    str[-1] != '\n' && str[-1] != '\r') {
			label->lines[label->line_nums - 1].length += (size_t)line.length;
			continue;
		}
		size_t length = (size_t)line.length;
		while (length && is_whitespce_or_newline((Uint8)str[length - 1])) length--;
		// 备用字体的笔画可能超出主字体行距，按实际字形高度留空间。
		int line_w = 0, line_h = 0;
		if (length && !TTF_GetStringSize(label->font, str, length, &line_w, &line_h)) break;
		if (label->line_nums) label->text_height += label->line_spacing;
		label->lines[label->line_nums++] = (TextLine){
			.start_index = (size_t)line.offset,
			.length = (size_t)line.length,
			.draw_length = length,
			.width = (float)line_w,
			.y = label->text_height
		};
		label->text_height += SDL_max(line_skip, line_h);
		if (label->max_lines > 0 && label->line_nums >= label->max_lines) break;
	}

done:
	TTF_DestroyText(text);
	return (Size){.width = (float)w, .height = label->text_height};
}

static Size fitting_size(View *view, float width, float height) {
	(void)height;
	Label *label = TO_VIEW(view, Label);
	if (width != FLT_MAX) return layout_lines(label, width);

	// 测量自然宽度时只按显式换行符分行。
	int w, h;
	if (label->font && label->text && *label->text &&
	    TTF_GetStringSizeWrapped(label->font, label->text, 0, 0, &w, &h))
		return (Size){.width = (float)w, .height = (float)h};
	return (Size){0};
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

// 将 SDL_ttf 索引展开成三角形顶点，保留原始 UV。xy 的 Y 轴向上，View 的 Y 轴向下。
static bool append_glyphs(RenderList *list, const TTF_GPUAtlasDrawSequence *seq,
		float x, float y, SDL_FPoint units, SDL_FColor color, SDL_Rect clip) {
	if (!seq->num_indices) return true;
	if (seq->image_type == TTF_IMAGE_COLOR)
		color.r = color.g = color.b = 1.0f;
	else if (seq->image_type != TTF_IMAGE_ALPHA)
		return SDL_SetError("Unsupported glyph type: %d", seq->image_type);

	Uint32 first = list->vertex_count;
	Uint32 count = (Uint32)seq->num_indices;
	if (count > UINT32_MAX / sizeof(TextVertex) - first)
		return SDL_SetError("Text vertex buffer too large");
	TextVertex *vertices = render_list_reserve(list->vertices, first + count,
		&list->vertex_capacity, sizeof(TextVertex));
	if (!vertices) return false;
	list->vertices = vertices;
	for (Uint32 i = 0; i < count; i++) {
		int j = seq->indices[i];
		vertices[first + i] = (TextVertex){
			.pos = {x + seq->xy[j].x * units.x, y - seq->xy[j].y * units.y},
			.uv = seq->uv[j],
			.color = color
		};
	}
	list->vertex_count += count;
	return render_list_append(list, (DrawCommand){
		.kind = DRAW_TEXT, .first = first, .count = count,
		.atlas = seq->atlas_texture, .clip = clip
	});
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
	SDL_Color c = label->text_color;
	SDL_FColor color = {c.r / 255.f, c.g / 255.f, c.b / 255.f,
		c.a / 255.f * SDL_clamp(v->opacity, 0.f, 1.f)};
	float left = v->x + v->padding.left;
	float top = v->y + v->padding.top;
	float width = v->width - v->padding.left - v->padding.right;
	float height = v->height - v->padding.top - v->padding.bottom;
	if (width <= 0 || height <= 0) return true;
	SDL_Rect clip = {
		.x = (int)SDL_floorf(left * scale),
		.y = (int)SDL_floorf(top * scale)
	};
	clip.w = (int)SDL_ceilf((left + width) * scale) - clip.x;
	clip.h = (int)SDL_ceilf((top + height) * scale) - clip.y;
	float start_y = top + (height - label->text_height) * v->alignment_y;
	size_t bytes = SDL_strlen(label->text);
	for (int i = 0; i < label->line_nums; i++) {
		TextLine line = label->lines[i];
		if (line.start_index > bytes || line.length > bytes - line.start_index)
			return SDL_SetError("Label text changed, call view_layout before view_draw");
		if (!line.draw_length) continue;
		const char *str = label->text + line.start_index;

		TTF_Text **lines = render_list_reserve(list->lines, list->line_count + 1,
			&list->line_capacity, sizeof(TTF_Text *));
		if (!lines) return false;
		list->lines = lines;
		TTF_Text *text = TTF_CreateText(r->text_engine, font, str, line.draw_length);
		if (!text) return false;
		list->lines[list->line_count++] = text;
		int pixel_width;
		if (!TTF_GetTextSize(text, &pixel_width, NULL)) return false;

		// 高分屏下字距取整可能让整行多出几像素，避免截掉最后一个字。
		SDL_FPoint units = {1.f / scale, 1.f / scale};
		if (line.width <= width && pixel_width > width * scale)
			units.x = width / pixel_width;
		float x = left + (width - pixel_width * units.x) * v->alignment_x;
		x = SDL_roundf(x * scale) / scale;
		float y = SDL_roundf((start_y + line.y) * scale) / scale;
		SDL_ClearError();
		TTF_GPUAtlasDrawSequence *seq = TTF_GetGPUTextDrawData(text);
		if (!seq && *SDL_GetError()) return false; // 纯空格也可能没有可绘制的字形
		for (; seq; seq = seq->next) {
			if (!append_glyphs(list, seq, x, y, units, color, clip)) return false;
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

void label_init(Label *label, char *text) {
	*label = (Label){.text = text, .text_color = {0, 0, 0, 255}};
	view_init(&label->base);
	if (font_manager_init()) label->font = font_manager->base_font;
	label->base.deinit = deinit_view;
	label->base.draw_content = label_draw;
	label->base.get_min_width = view_get_min_width;
	label->base.type = VIEW_TYPE_LABEL;
	label->base.sizing_rule_horizontal = SIZING_RULE_FIT;
	label->base.sizing_rule_vertical = SIZING_RULE_FIT;
	label->base.fitting_size = fitting_size;
}
