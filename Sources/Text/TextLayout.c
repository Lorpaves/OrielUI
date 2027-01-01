#include "TextLayout.h"
#include "Bidi.h"
#include "Emoji.h"
#include "LineBreak.h"
#include "Platform/SystemText.h"
#include "Foundation/utils.h"
#include <float.h>
#include <string.h>

static const char TEXT_ELLIPSIS[] = "…", TEXT_HYPHEN[] = "-";
#define TAB_INTERVAL 28.0f // 与 NSParagraphStyle 默认的 tabStops 相同
enum { SEGMENT_COUNT = 8 };

// 不可再分的显示单位，一个字母、汉字或 emoji。
typedef struct TextUnit {
	Uint32 offset; // 在原文中的字节位置
	int x;         // 起点，从全文开头累计
	Sint16 ascent, below;
	Uint8 class;   // BreakClass
	Uint8 font;    // FontSet 中 extras 的编号，0 表示基础字体
	Uint8 level;   // 双向文字的层级，奇数为从右向左
	bool run_start : 1;     // 与前一个字的字体、方向或语言不同，需要分开排版
	bool word_start : 1;    // 泰文等没有空格的文字中，一个词的开头
	bool paragraph_rtl : 1; // 所在段落从右向左
	Uint16 style;           // 在 styles 中的编号
} TextUnit;
_Static_assert(sizeof(TextUnit) == 20, "TextUnit layout");

struct TextLayout {
	char *text; // 原文的副本，用来判断内容是否改变
	size_t length;
	TTF_Font *font;
	SDL_PropertiesID font_id;
	Uint32 font_generation;
	Uint32 version;       // 富文本的版本，普通文字为 0
	TextAttachmentSize (*measure_view)(const View *view);
	TextRunStyle *styles; // 至少一个，普通文字只有一个
	int style_count;
	TextUnit *units; // 共 count 个，末尾另有一个表示结束位置
	int count, capacity;
	TextSpan *places; // 每个字的精确范围，首次用到时计算
	Uint8 *placed;    // 哪些行已经计算，NULL 表示全部文字当作一行
	Uint8 *levels; // 测量时使用，每个字节对应的层级，全部从左向右时为 NULL
	bool approximate; // 部分位置只是估计
	int natural_width, min_width; // 负数表示尚未计算

	TextGaps *gaps; // 两端对齐时，每个字之前在这一行中有几处需要拉开。没有两端对齐的行时为 NULL

	TextLine *lines;
	int line_count, line_capacity;
	TextRun *runs;
	int run_capacity;
	float height;
	bool wrapped; // 以下条件不变时，分行结果可以直接使用
	TextWrapOptions options;
};

// MARK: ---Run---
const FontSet *text_get_emoji_set(const TTF_Font *font) {
	const FontSet *set = font_manager_find_set(font);
	return set && set->fallbacks[1] ? set : NULL;
}

static const TextRunStyle *get_style(const TextLayout *layout, int unit) {
	return &layout->styles[layout->units[unit].style];
}

// 没有设置的属性沿用 font。
static TTF_Font *resolve_font(TTF_Font *font, const TextStyle *style) {
	const Uint32 mask = TEXT_SIZE | TEXT_WEIGHT | TEXT_ITALIC | TEXT_MONOSPACED | TEXT_TRACKING;
	if (!(style->attributes & mask)) return font;
	const FontSet *set = font_manager_find_set(font);
	FontSpec spec = set ? set->spec : (FontSpec){.size = TTF_GetFontSize(font)};
	if (style->attributes & TEXT_SIZE && style->size > 0) spec.size = style->size;
	if (style->attributes & TEXT_WEIGHT) spec.weight = style->weight;
	if (style->attributes & TEXT_ITALIC) spec.italic = style->italic;
	if (style->attributes & TEXT_MONOSPACED) spec.monospaced = style->monospaced;
	if (style->attributes & TEXT_TRACKING) spec.tracking = style->tracking;
	return font_manager_get_styled_font(spec);
}

// 读取附件现在的大小，返回是否改变。
static bool resolve_attachment(const TextLayout *layout, TextRunStyle *style) {
	const TextAttachment *attachment = &style->run.attachment;
	TextAttachmentSize size = {attachment->width, attachment->height, attachment->width};
	if (attachment->view && layout->measure_view) size = layout->measure_view(attachment->view);
	if (style->width == size.width && style->height == size.height && style->min_width == size.min_width) return false;
	style->width = size.width;
	style->height = size.height;
	style->min_width = size.min_width;
	// 与一行文字的中间对齐，按钮中的文字与外面字号相同时，两者的基线正好一致。
	// 不能平分时偏下，更接近汉字和大写字母的中间。
	float middle = (float)TTF_GetFontAscent(style->font) - (float)TTF_GetFontLineSkip(style->font) / 2;
	style->ascent = attachment->alignment == TEXT_ATTACHMENT_CENTER ? SDL_floorf(middle + size.height / 2) : size.height;
	return true;
}

// runs 的 start 减去 origin 为在 layout 的文字中的位置。
static bool resolve_styles(TextLayout *layout, const TextStyleRun *runs, int count, size_t origin) {
	const TextStyleRun plain = {.start = origin};
	if (!count) runs = &plain;
	count = SDL_max(count, 1);
	if (count > SDL_MAX_UINT16) return SDL_SetError("Too many text styles");
	TextRunStyle *styles = SDL_realloc(layout->styles, (size_t)count * sizeof *styles);
	if (!styles) return false;
	layout->styles = styles;
	layout->style_count = count;
	for (int i = 0; i < count; i++) {
		TTF_Font *font = resolve_font(layout->font, &runs[i].style);
		if (!font) return false;
		FontSet *set = font_manager_find_set(font);
		float raise = runs[i].style.attributes & TEXT_BASELINE_OFFSET ? runs[i].style.baseline_offset : 0;
		styles[i] = (TextRunStyle){
			.run = runs[i], .end = i + 1 < count ? runs[i + 1].start - origin : layout->length,
			.font = font, .set = set, .raise = raise, .line_skip = text_run_is_attachment(&runs[i]) ? 0 : TTF_GetFontLineSkip(font)
		};
		styles[i].run.start = runs[i].start > origin ? runs[i].start - origin : 0;
		if (text_run_is_attachment(&runs[i])) resolve_attachment(layout, &styles[i]);
	}
	return true;
}

// str 开头应当显示为 emoji 时，返回它的字节数，否则返回 0。
static size_t emoji_at(const FontSet *set, const char *str, size_t length) {
	Uint8 lead = (Uint8)*str;
	// 绝大多数文字到此为止。可能是 emoji 的只有 U+2000 之后的符号、© ® 和 1️⃣ 这样的按键。
	if (!set || (lead < 0xE2 && lead != 0xC2 && !(lead >= '0' && lead <= '9') && lead != '#' && lead != '*')) return 0;
	size_t emoji = emoji_length(str, length);
	const char *p = str;
	if (!emoji && lead < 0xE2) return 0;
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

// MARK: ---Measure---
static bool add_unit(TextLayout *layout, TextUnit unit) {
	if (layout->count == layout->capacity) {
		int capacity = layout->capacity ? layout->capacity * 2 : 32;
		TextUnit *units = SDL_realloc(layout->units, (size_t)capacity * sizeof(TextUnit));
		if (!units) return false;
		layout->units = units;
		layout->capacity = capacity;
	}
	layout->units[layout->count++] = unit;
	return true;
}

// MARK: ---Font Run---
enum { SCRIPT_COMMON = 0x5A797979, SCRIPT_INHERITED = 0x5A696E68 }; // Zyyy、Zinh

// 没有宽度的控制符，不影响字体的选择。
static bool is_ignorable(Uint32 cp) {
	return cp == 0x034F || cp == 0x061C || (cp >= 0x200B && cp <= 0x200F) || (cp >= 0x202A && cp <= 0x202E) ||
		(cp >= 0x2060 && cp <= 0x206F) || (cp >= 0xFE00 && cp <= 0xFE0F) || cp == 0xFEFF || (cp >= 0xE0100 && cp <= 0xE01EF);
}

// 选择显示 cp 的字体。current 为前一个字使用的，仍然适用时保持不变，script 为它的语言。
static int select_font(FontSet *set, Uint32 cp, int current, Uint32 *script) {
	// 绝大多数文字到此为止。
	if (!set || cp < 0x250 || (cp >= 0x3000 && cp <= 0x30FF) || (cp >= 0x4E00 && cp <= 0x9FFF)) return 0;
	if (is_ignorable(cp)) return current;
	bool in_base = font_has_text_glyph(set, cp);
	if (in_base && !current) return 0;
	Uint32 own = TTF_GetGlyphScript(cp);
	// 附加符号必须与前面的字母在一起。
	if (current && TTF_FontHasGlyph(set->extras[current - 1], cp) &&
	    (own == SCRIPT_INHERITED || (!in_base && (own == *script || own == SCRIPT_COMMON)))) return current;
	if (in_base) return 0;
	*script = own;
	return font_set_find_extra(set, cp);
}

static Uint8 get_level(const TextLayout *layout, size_t offset) {
	return layout->levels ? layout->levels[offset] & 0x7F : 0;
}

static bool is_tab(const TextLayout *layout, int unit) {
	return unit < layout->count && layout->text[layout->units[unit].offset] == '\t';
}

static void clear_places(TextLayout *layout) {
	SDL_free(layout->places);
	SDL_free(layout->placed);
	layout->places = NULL;
	layout->placed = NULL;
}

static int find_unit(const TextLayout *layout, size_t offset);

static bool is_space(BreakClass class) {
	return class == BREAK_SPACE || class == BREAK_GLUE;
}

// 从 offset 开始，字体、语言和方向都相同的一段文字，返回字节数。
// SDL_ttf 从右向左排版时会丢掉两端的空格，因此这时空格单独成段。
static size_t next_font_run(const TextLayout *layout, FontSet *set, size_t offset, size_t length, int *font) {
	const char *start = layout->text + offset, *p = start;
	Uint32 script = 0;
	Uint8 level = get_level(layout, offset);
	bool space = false;
	while (length) {
		const char *at = p;
		Uint32 previous = script, cp = SDL_StepUTF8(&p, &length);
		int selected = select_font(set, cp, at == start ? 0 : *font, &script);
		bool next_space = level % 2 && is_space(line_break_get_class(cp));
		if (at == start) {
			*font = selected;
			space = next_space;
		} else if (selected != *font || (selected && script != previous) || next_space != space ||
			get_level(layout, (size_t)(at - layout->text)) != level) {
			return (size_t)(at - start);
		}
	}
	return (size_t)(p - start);
}

// 含有从右向左的文字时，计算每个字的层级。
static bool resolve_levels(TextLayout *layout) {
	const char *p = layout->text;
	size_t left = layout->length;
	bool needed = false;
	while (left && !needed) needed = bidi_is_right_to_left(SDL_StepUTF8(&p, &left));
	if (!needed) return true;

	layout->levels = SDL_calloc(layout->length + 1, 1);
	Uint32 *codepoints = SDL_malloc(layout->length * sizeof(Uint32));
	Uint8 *levels = SDL_malloc(layout->length);
	bool ok = layout->levels && codepoints && levels;
	for (size_t start = 0; ok && start < layout->length;) {
		size_t length = strcspn(layout->text + start, "\n");
		int count = 0;
		p = layout->text + start;
		for (left = length; left;) codepoints[count++] = SDL_StepUTF8(&p, &left);
		int base = bidi_get_levels(codepoints, count, levels);
		ok = base >= 0;
		p = layout->text + start;
		left = length;
		for (int i = 0; ok && i < count; i++) {
			const char *at = p;
			SDL_StepUTF8(&p, &left);
			// 最高位记录段落的方向。
			SDL_memset(layout->levels + (at - layout->text), levels[i] | (base ? 0x80 : 0), (size_t)(p - at));
		}
		start += length + 1;
	}
	SDL_free(codepoints);
	SDL_free(levels);
	return ok;
}

// 泰文、老挝文、高棉文和缅甸文不用空格分隔单词，由系统按词典断开。
static bool needs_dictionary(Uint32 cp) {
	return (cp >= 0x0E00 && cp <= 0x0EFF) || (cp >= 0x1000 && cp <= 0x109F) || (cp >= 0x1780 && cp <= 0x17FF);
}

typedef struct WordMarker {
	TextLayout *layout;
	Uint32 offset;
	int index;
} WordMarker;

static void mark_word(void *context, size_t offset, size_t end) {
	(void)end;
	WordMarker *marker = context;
	TextLayout *layout = marker->layout;
	Uint32 position = marker->offset + (Uint32)offset;
	while (marker->index < layout->count && layout->units[marker->index].offset < position) marker->index++;
	if (offset && marker->index < layout->count && layout->units[marker->index].offset == position)
		layout->units[marker->index].word_start = true;
}

// MARK: ---Measure Run---
static TTF_Font *get_run_font(const TextRunStyle *style, int font) {
	return font ? style->set->extras[font - 1] : style->font;
}

// 空格没有左右之分，统一从左向右。
static TTF_Direction get_direction(Uint8 level, BreakClass first) {
	return level % 2 && !is_space(first) ? TTF_DIRECTION_RTL : TTF_DIRECTION_LTR;
}

// 测量一段字体和方向都相同的文字，*x 移到这段文字的末尾。
static bool measure_run(TextLayout *layout, int style, size_t offset, size_t length, int run_font, int *x) {
	const TextRunStyle *run_style = &layout->styles[style];
	const FontSet *set = run_style->set;
	TTF_Font *font = get_run_font(run_style, run_font);
	Uint8 level = get_level(layout, offset);
	const char *str = layout->text + offset;
	TTF_Direction direction = get_direction(level, line_break_get_class(SDL_StepUTF8(&str, NULL)));
	bool right_to_left = direction == TTF_DIRECTION_RTL;
	TTF_Text *text = TTF_CreateText(NULL, font, layout->text + offset, length);
	int width;
	if (!text || (layout->levels && !TTF_SetTextDirection(text, direction)) ||
	    !TTF_GetTextSize(text, &width, NULL)) {
		if (text) TTF_DestroyText(text);
		return false;
	}
	const TTF_TextData *data = text->internal;
	int first = layout->count, start = *x, pen = start;
	Sint16 ascent = (Sint16)TTF_GetFontAscent(run_style->font), below = (Sint16)-TTF_GetFontDescent(run_style->font);
	BreakClass previous = BREAK_NONE;
	bool ok = true, dictionary = false;
	for (int i = 0; ok && i < data->num_clusters; i++) {
		const TTF_SubString *cluster = &data->clusters[i];
		if (!cluster->length) continue;
		const char *p = layout->text + offset + cluster->offset;
		Uint32 cp = SDL_StepUTF8(&p, NULL);
		BreakClass class = line_break_get_class(cp);
		dictionary |= needs_dictionary(cp);

		// 位置从这段文字的开头算起，从右向左时开头在右边。
		int advance = cluster->rect.w;
		int position = start + (right_to_left ? width - cluster->rect.x - advance : cluster->rect.x);
		// SDL_ttf 给出的是笔画的左边缘，换算到书写位置。单词内部很少断开，不需要精确。
		if (class == BREAK_SOFT_HYPHEN) { // 不占宽度
			position = pen;
			advance = 0;
		} else if (class != BREAK_TEXT || previous != BREAK_TEXT) {
			int left = 0, right = 0;
			if (TTF_GetGlyphMetrics(font, cp, &left, &right, NULL, NULL, &advance)) position -= right_to_left ? advance - right : left;
			// 末尾的空格给出的是前一个字的笔画右边缘，漏掉了全角标点右侧的空白。
			if (previous == BREAK_SPACE) position = pen;
			else if (class == BREAK_SPACE && previous != BREAK_TEXT) position = SDL_max(position, pen);
		}
		if (layout->count > first && position < layout->units[layout->count - 1].x) {
			layout->approximate = true;
			position = pen;
		}
		position = SDL_max(position, start);
		pen = position + advance;
		previous = class;
		ok = add_unit(layout, (TextUnit){
			.offset = (Uint32)(offset + (size_t)cluster->offset), .x = position,
			.ascent = ascent, .below = below, .class = (Uint8)class,
			.font = (Uint8)run_font, .level = level, .run_start = layout->count == first,
			.paragraph_rtl = layout->levels && layout->levels[offset] & 0x80, .style = (Uint16)style
		});
	}
	if (ok && dictionary) {
		WordMarker marker = {.layout = layout, .offset = (Uint32)offset, .index = first};
		system_text_find_words(layout->text + offset, length, TEXT_BOUNDARY_LINE, mark_word, &marker);
	}

	// 混排时每个字可能来自不同的字体，记录各自需要的高度。
	int index = first, shift = text_get_shift(text);
	for (int i = 0; ok && i < data->num_ops; i++) {
		if (data->ops[i].cmd != TTF_DRAW_COMMAND_COPY) continue;
		const TTF_CopyOperation *glyph = &data->ops[i].copy;
		Uint32 position = (Uint32)(offset + (size_t)glyph->text_offset);
		if (index >= layout->count || layout->units[index].offset > position) index = first;
		while (index + 1 < layout->count && layout->units[index + 1].offset <= position) index++;
		if (index >= layout->count) break;
		// 与系统一致，中文不增加行高。
		if (set && glyph->glyph_font == set->fallbacks[0]) continue;
		TextUnit *unit = &layout->units[index];
		int glyph_ascent = TTF_GetFontAscent(glyph->glyph_font);
		// 个别字形会超出字体标称的高度，按实际笔画留空间。只超出 1 像素时（如 ệ 下面的点）不增加行高。
		int glyph_below = -TTF_GetFontDescent(glyph->glyph_font), ink = glyph->dst.y - shift + glyph->dst.h - glyph_ascent;
		if (ink > glyph_below + 1) glyph_below = ink;
		unit->ascent = (Sint16)SDL_max(unit->ascent, glyph_ascent);
		unit->below = (Sint16)SDL_max(unit->below, glyph_below);
	}
	TTF_DestroyText(text);
	*x = start + width;
	return ok;
}

static void set_attachment_height(TextUnit *unit, const TextRunStyle *style) {
	unit->ascent = (Sint16)SDL_ceilf(style->ascent);
	unit->below = (Sint16)SDL_ceilf(style->height - style->ascent);
}

// 测量使用同一种样式的一段文字。
static bool measure_style(TextLayout *layout, int index, size_t offset, int *x) {
	const TextRunStyle *style = &layout->styles[index];
	FontSet *set = style->set;
	const FontSet *emoji_set = set && set->fallbacks[1] ? set : NULL;
	Sint16 ascent = (Sint16)TTF_GetFontAscent(style->font), below = (Sint16)-TTF_GetFontDescent(style->font);
	while (offset < style->end) {
		const char *str = layout->text + offset;
		TextUnit unit = {
			.offset = (Uint32)offset, .x = *x, .ascent = ascent, .below = below, .run_start = true, .style = (Uint16)index,
			.level = get_level(layout, offset), .paragraph_rtl = layout->levels && layout->levels[offset] & 0x80
		};
		if (text_run_is_attachment(&style->run)) {
			// 附件像一个字。
			unit.class = BREAK_EMOJI;
			set_attachment_height(&unit, style);
			if (!add_unit(layout, unit)) return false;
			*x += (int)SDL_ceilf(style->width);
			return true;
		}
		// \r 和 \n 不占宽度，单独处理。
		if (*str == '\n' || *str == '\r') {
			unit.class = *str == '\n' ? BREAK_NEWLINE : BREAK_SPACE;
			unit.level = 0;
			if (!add_unit(layout, unit)) return false;
			offset++;
			continue;
		}
		if (*str == '\t') { // 宽度由 place_tabs 决定
			unit.class = BREAK_SPACE;
			if (!add_unit(layout, unit)) return false;
			offset++;
			continue;
		}
		bool is_emoji;
		size_t run = next_run(emoji_set, str, SDL_min(strcspn(str, "\r\n\t"), style->end - offset), &is_emoji);
		if (is_emoji) {
			unit.class = BREAK_EMOJI;
			unit.ascent = (Sint16)SDL_max(ascent, set->emoji_height - set->emoji_below);
			unit.below = (Sint16)SDL_max(below, set->emoji_below);
			if (!add_unit(layout, unit)) return false;
			*x += set->emoji_height;
			offset += run;
			continue;
		}
		for (size_t end = offset + run; offset < end;) {
			int font;
			size_t part = next_font_run(layout, set, offset, end - offset, &font);
			if (!measure_run(layout, index, offset, part, font, x)) return false;
			offset += part;
		}
	}
	return true;
}

// 段落的样式以第一个字为准。
static const ParagraphStyle *get_paragraph(const TextLayout *layout, int unit) {
	return &get_style(layout, SDL_min(unit, SDL_max(0, layout->count - 1)))->run.paragraph;
}

// x 之后的第一个制表位，following 为到下一个制表符之前的宽度。
static float find_tab(const ParagraphStyle *paragraph, float x, float following) {
	for (int i = 0; i < paragraph->tab_count; i++) {
		const TextTab *tab = &paragraph->tabs[i];
		const float part = tab->alignment == TEXT_ALIGN_RIGHT ? following : tab->alignment == TEXT_ALIGN_CENTER ? following / 2 : 0;
		if (tab->location > x) return SDL_max(tab->location - part, x);
	}
	const float interval = paragraph->tab_interval > 0 ? paragraph->tab_interval : TAB_INTERVAL;
	return (SDL_floorf(x / interval) + 1) * interval;
}

// 测量之后，把制表符后面的文字移到制表位，从段落的左边算起。
static void place_tabs(TextLayout *layout) {
	int shift = 0, start = 0; // start 为段落的第一个字
	for (int i = 0; i <= layout->count; i++) {
		TextUnit *unit = &layout->units[i];
		unit->x += shift;
		if (i == layout->count) break;
		if (unit->class == BREAK_NEWLINE) start = i + 1;
		if (!is_tab(layout, i)) continue;
		int next = i + 1;
		while (next < layout->count && !is_tab(layout, next) && layout->units[next].class != BREAK_NEWLINE) next++;
		const ParagraphStyle *paragraph = get_paragraph(layout, start);
		const float indent = paragraph->first_line_indent, following = (float)(layout->units[next].x - layout->units[i + 1].x);
		const float x = (float)(unit->x - layout->units[start].x) + indent;
		shift += (int)SDL_ceilf(find_tab(paragraph, x, following) - x);
	}
}

static bool measure_text(TextLayout *layout) {
	int x = 0;
	size_t offset = 0;
	if (!resolve_levels(layout)) return false;
	for (int i = 0; i < layout->style_count; i++) {
		int first = layout->count, raise = (int)SDL_lroundf(layout->styles[i].raise);
		if (!measure_style(layout, i, offset, &x)) return false;
		for (int j = first; raise && j < layout->count; j++) {
			layout->units[j].ascent = (Sint16)(layout->units[j].ascent + raise);
			layout->units[j].below = (Sint16)(layout->units[j].below - raise);
		}
		offset = layout->styles[i].end;
	}
	// 末尾的单位只表示结束位置，不计入 count。
	if (!add_unit(layout, (TextUnit){.offset = (Uint32)layout->length, .x = x, .class = BREAK_NONE, .run_start = true})) return false;
	layout->count--;
	place_tabs(layout);
	return true;
}

static void update_natural_width(TextLayout *layout) {
	layout->natural_width = 0;
	int start = 0;
	for (int i = 0; i <= layout->count; i++) {
		if (i < layout->count && layout->units[i].class != BREAK_NEWLINE) continue;
		const ParagraphStyle *paragraph = get_paragraph(layout, start);
		int indent = (int)SDL_ceilf(SDL_max(paragraph->first_line_indent, 0) + SDL_max(paragraph->tail_indent, 0));
		layout->natural_width = SDL_max(layout->natural_width, layout->units[i].x - layout->units[start].x + indent);
		start = i + 1 < layout->count ? i + 1 : i;
	}
}

// 视图附件的大小改变后，只需要移动后面的文字。
bool text_layout_update_attachments(TextLayout *layout) {
	bool changed = false;
	for (int i = 0; i < layout->style_count; i++) {
		if (text_run_is_attachment(&layout->styles[i].run)) changed |= resolve_attachment(layout, &layout->styles[i]);
	}
	if (!changed) return false;
	int shift = 0;
	for (int i = 0; i <= layout->count; i++) {
		TextUnit *unit = &layout->units[i];
		const TextRunStyle *style = get_style(layout, i);
		int width = i < layout->count ? unit[1].x - unit->x : 0;
		unit->x += shift;
		if (i == layout->count || !text_run_is_attachment(&style->run)) continue;
		shift += (int)SDL_ceilf(style->width) - width;
		int raise = (int)SDL_lroundf(style->raise);
		set_attachment_height(unit, style);
		unit->ascent = (Sint16)(unit->ascent + raise);
		unit->below = (Sint16)(unit->below - raise);
	}
	clear_places(layout);
	layout->wrapped = false;
	layout->min_width = -1;
	update_natural_width(layout);
	return true;
}

static TextLayout *measure(TextLayout *layout, const char *text, size_t length, const TextStyleRun *runs, int count, size_t origin, TTF_Font *font,
	TextAttachmentSize (*measure_view)(const View *view)) {
	if (!layout) layout = SDL_calloc(1, sizeof *layout);
	if (!layout) return NULL;
	clear_places(layout);
	SDL_free(layout->text);
	layout->text = SDL_malloc(length + 1);
	if (layout->text) {
		SDL_memcpy(layout->text, text, length);
		layout->text[length] = 0;
	}
	layout->length = length;
	layout->font = font;
	layout->font_id = TTF_GetFontProperties(font);
	layout->font_generation = TTF_GetFontGeneration(font);
	layout->measure_view = measure_view;
	layout->version = 0;
	layout->count = 0;
	SDL_free(layout->gaps); // 与 units 一样长
	layout->gaps = NULL;
	layout->approximate = layout->wrapped = false;
	layout->natural_width = layout->min_width = -1;
	const bool measured = layout->text && length <= SDL_MAX_SINT32 && resolve_styles(layout, runs, count, origin) && measure_text(layout);
	SDL_free(layout->levels);
	layout->levels = NULL;
	if (!measured) {
		text_layout_destroy(layout);
		return NULL;
	}
	update_natural_width(layout);
	return layout;
}

TextLayout *text_layout_measure_runs(TextLayout *layout, const char *text, size_t length, const TextStyleRun *runs, int count, size_t origin, TTF_Font *font,
	TextAttachmentSize (*measure_view)(const View *view)) {
	return measure(layout, text, length, runs, count, origin, font, measure_view);
}

TextLayout *text_layout_measure(TextLayout *layout, const char *text, const AttributedText *attributed, TTF_Font *font,
	TextAttachmentSize (*measure_view)(const View *view)) {
	SDL_PropertiesID font_id = TTF_GetFontProperties(font);
	Uint32 generation = TTF_GetFontGeneration(font), version = attributed ? attributed_text_get_version(attributed) : 0;
	if (attributed) text = attributed_text_get_string(attributed);
	if (layout && layout->font == font && layout->font_id == font_id && layout->font_generation == generation &&
	    layout->version == version && SDL_strcmp(layout->text, text) == 0) {
		layout->measure_view = measure_view;
		text_layout_update_attachments(layout);
		return layout;
	}
	int count = 0;
	const TextStyleRun *runs = attributed ? attributed_text_get_runs(attributed, &count) : NULL;
	layout = measure(layout, text, SDL_strlen(text), runs, count, 0, font, measure_view);
	if (layout) layout->version = version;
	return layout;
}

void text_layout_destroy(TextLayout *layout) {
	if (!layout) return;
	SDL_free(layout->text);
	SDL_free(layout->styles);
	SDL_free(layout->units);
	SDL_free(layout->gaps);
	clear_places(layout);
	SDL_free(layout->lines);
	SDL_free(layout->runs);
	SDL_free(layout->levels);
	SDL_free(layout);
}

float text_layout_get_natural_width(const TextLayout *layout) {
	return (float)layout->natural_width;
}

// 从 start 开始、可以一起排版的一段在哪里结束。
static int find_run_end(const TextLayout *layout, int start, int end) {
	int i = start + 1;
	while (i < end && !layout->units[i].run_start) i++;
	return SDL_min(i, end);
}

// [start, end) 单独显示时的精确宽度。
static int measure_exact(const TextLayout *layout, int start, int end) {
	const TextUnit *units = layout->units;
	int total = 0;
	for (int next; start < end; start = next) {
		next = find_run_end(layout, start, end);
		int width = units[next].x - units[start].x;
		if (units[start].class != BREAK_EMOJI && !is_tab(layout, start)) {
			TTF_GetStringSize(get_run_font(get_style(layout, start), units[start].font), layout->text + units[start].offset,
				units[next].offset - units[start].offset, &width, NULL);
		}
		total += width;
	}
	return total;
}

float text_layout_get_min_width(TextLayout *layout) {
	if (layout->min_width >= 0) return (float)layout->min_width;
	// 以空白和汉字为界。先按位置找出最宽的词，只精确测量它们，位置的误差不超过几个像素。
	int widest = 0, exact = 0;
	for (int pass = 0; pass < 2; pass++) {
		for (int i = 0; i < layout->count;) {
			const TextUnit *unit = &layout->units[i];
			if (unit->class == BREAK_SPACE || unit->class == BREAK_NEWLINE) {
				i++;
				continue;
			}
			const TextRunStyle *style = get_style(layout, i);
			if (text_run_is_attachment(&style->run)) {
				if (pass) exact = SDL_max(exact, (int)SDL_ceilf(style->min_width));
				i++;
				continue;
			}
			const char *p = layout->text + unit->offset;
			int start = i++;
			if (!is_cjk(SDL_StepUTF8(&p, NULL))) {
				for (; i < layout->count; i++) {
					const TextUnit *next = &layout->units[i];
					p = layout->text + next->offset;
					if (next->class == BREAK_SPACE || next->class == BREAK_NEWLINE || next->word_start || is_cjk(SDL_StepUTF8(&p, NULL)) ||
						text_run_is_attachment(&get_style(layout, i)->run)) break;
				}
			}
			int width = layout->units[i].x - unit->x;
			if (pass == 0) widest = SDL_max(widest, width);
			else if (exact == 0 || layout->approximate || width > SDL_max(widest - 4, exact))
				exact = SDL_max(exact, measure_exact(layout, start, i));
		}
	}
	layout->min_width = exact;
	return (float)exact;
}

// MARK: ---Wrap---
static TextLine *add_line(TextLayout *layout) {
	if (layout->line_count == layout->line_capacity) {
		int capacity = layout->line_capacity ? layout->line_capacity * 2 : 4;
		TextLine *lines = SDL_realloc(layout->lines, (size_t)capacity * sizeof(TextLine));
		if (!lines) return NULL;
		layout->lines = lines;
		layout->line_capacity = capacity;
	}
	return &layout->lines[layout->line_count++];
}

static bool is_blank(const TextUnit *unit) {
	return unit->class == BREAK_SPACE || unit->class == BREAK_NEWLINE;
}

static float get_hyphen_width(const TextLayout *layout, int unit) {
	int width = 0;
	TTF_GetStringSize(get_style(layout, unit)->font, TEXT_HYPHEN, 0, &width, NULL);
	return (float)width;
}

// 不断字时这一行在 candidate 结束，放不下的字为 last。返回单词中可以断开的位置，不需要断开时返回 0。
static int find_hyphen(const TextLayout *layout, int start, int candidate, int last, float width, float factor) {
	const TextUnit *units = layout->units;
	int first = candidate, end;
	// 与系统相同，行尾的空格也算在内。
	if (factor <= 0 || (float)(units[candidate].x - units[start].x) >= width * factor) return 0;
	while (first < last && units[first].class != BREAK_TEXT) first++; // 前面的引号等
	for (end = first; end < layout->count && units[end].class == BREAK_TEXT;) end++;
	int limit = SDL_min(last, end - 1);
	const float hyphen = get_hyphen_width(layout, first);
	while (limit > first && (float)(units[limit].x - units[start].x) + hyphen > width) limit--;
	const Uint32 origin = units[first].offset;
	const TextStyle *style = &get_style(layout, first)->run.style;
	const char *language = style->attributes & TEXT_LANGUAGE ? style->language : NULL;
	for (size_t before = units[limit].offset - origin + 1; limit > first;) {
		const size_t found = system_text_find_hyphen(layout->text + origin, units[end].offset - origin, before, language);
		if (!found) break;
		while (limit > first && units[limit].offset - origin > found) limit--;
		if (units[limit].offset - origin == found) return limit;
		before = found; // 在连字的中间，继续向前
	}
	return 0;
}

// 从 start 开始的一行在哪里结束，包括行尾的空白和换行符。hyphen 为是否需要在末尾加上连字符。
static int find_line_end(const TextLayout *layout, int start, float width, const TextWrapOptions *options, bool *hyphen) {
	const TextUnit *units = layout->units;
	const TextLineBreakMode mode = options->break_mode;
	int candidate = start;
	*hyphen = false;
	for (int i = start; i < layout->count; i++) {
		if (units[i].class == BREAK_NEWLINE) return i + 1;
		if (mode == TEXT_BREAK_NONE) continue;
		const bool refused = options->should_break && !options->should_break(options->context, units[i].offset);
		if (mode == TEXT_BREAK_CHARACTER && !refused) candidate = i;
		if (i > start && !refused && (units[i].word_start || line_break_allowed(i - 1 > start ? units[i - 2].class : BREAK_NONE,
				units[i - 1].class, units[i].class)) &&
				(units[i - 1].class != BREAK_SOFT_HYPHEN || (float)(units[i].x - units[start].x) + get_hyphen_width(layout, i - 1) <= width)) candidate = i;
		// 行尾的空白不占宽度。
		if (units[i].class == BREAK_SPACE || (float)(units[i + 1].x - units[start].x) <= width) continue;
		const float own = get_paragraph(layout, start)->hyphenation_factor;
		const int middle = mode == TEXT_BREAK_WORD ? find_hyphen(layout, start, candidate, i, width, own != 0 ? own : options->hyphenation_factor) : 0;
		*hyphen = middle > start || (candidate > start && units[candidate - 1].class == BREAK_SOFT_HYPHEN);
		if (middle > start) return middle;
		if (candidate > start) return candidate;
		// 一个词比整行还宽，只能从中间断开，仍尽量不让标点出现在行首、左括号出现在行尾。
		for (int k = i; k > start; k--) {
			BreakClass previous = units[k - 1].class, next = units[k].class;
			if (next != BREAK_CLOSE && next != BREAK_ASCII_CLOSE && next != BREAK_SPACE &&
			    previous != BREAK_OPEN && previous != BREAK_ASCII_OPEN) return k;
		}
		return SDL_max(i, start + 1);
	}
	return layout->count;
}

// 最后一行放不下全部内容时，尽量填满，为省略号留出位置。
static int find_ellipsis_end(TextLayout *layout, int start, float width, int *ellipsis_width) {
	*ellipsis_width = 0;
	TTF_GetStringSize(get_style(layout, start)->font, TEXT_ELLIPSIS, 0, ellipsis_width, NULL);
	int end = start;
	while (end < layout->count && layout->units[end].class != BREAK_NEWLINE &&
	       (float)(layout->units[end + 1].x - layout->units[start].x + *ellipsis_width) <= width) end++;
	return end;
}

static bool wraps_equally(const TextWrapOptions *a, const TextWrapOptions *b) {
	return a->width == b->width && a->max_lines == b->max_lines && a->line_spacing == b->line_spacing && a->break_mode == b->break_mode &&
		a->indent == b->indent && a->hyphenation_factor == b->hyphenation_factor && a->get_segments == b->get_segments && a->should_break == b->should_break && a->version == b->version;
}

// 一行的高度，以及文字上面增加了多少。
static float adjust_height(const ParagraphStyle *paragraph, float height, float *extra) {
	const float natural = height;
	if (paragraph->line_height_multiple > 0) height *= paragraph->line_height_multiple;
	if (paragraph->min_line_height > 0) height = SDL_max(height, paragraph->min_line_height);
	if (paragraph->max_line_height > 0) height = SDL_min(height, paragraph->max_line_height);
	height = SDL_ceilf(height);
	*extra = height - natural;
	return height;
}

// 同一排的几段文字基线对齐，返回这一排的高度。
static float finish_row(TextLayout *layout, int first, float height) {
	float ascent = 0, below = 0;
	for (int i = first; i < layout->line_count; i++) ascent = SDL_max(ascent, layout->lines[i].ascent);
	for (int i = first; i < layout->line_count; i++) {
		below = SDL_max(below, layout->lines[i].height - layout->lines[i].ascent);
		layout->lines[i].ascent = ascent;
	}
	height = SDL_max(height, ascent + below);
	for (int i = first; i < layout->line_count; i++) layout->lines[i].height = height;
	return height;
}

// 两端对齐的规则，由 NSTextLayoutManager 得到：空格先拉开到半个字号，不够时再拉开单词中的每两个字，
// 最多为字号的 37 / 128，剩下的仍然由空格补足。没有空格时全部由字拉开。
#define SPACE_EXPANSION 0.5f
#define LETTER_EXPANSION (37 / 128.0f)

TextExpansion text_line_get_expansion(const TextLine *line, float slack, float size) {
	const float spaces = (float)line->gaps.spaces, letters = (float)line->gaps.letters;
	slack = SDL_max(slack, 0);
	if (!line->gaps.spaces) return (TextExpansion){.letter = letters > 0 ? slack / letters : 0};
	if (slack <= spaces * size * SPACE_EXPANSION || letters <= 0) return (TextExpansion){.space = slack / spaces};
	const float letter = SDL_min((slack - spaces * size * SPACE_EXPANSION) / (letters + spaces / 2), size * LETTER_EXPANSION);
	return (TextExpansion){.space = (slack - letters * letter) / spaces, .letter = letter};
}

// 标出 [start, end) 中需要拉开的位置，有制表符时只处理最后一个之后的。
static TextGaps mark_gaps(TextLayout *layout, int start, int end) {
	const TextUnit *units = layout->units;
	TextGaps gaps = {0};
	if (!layout->gaps) layout->gaps = SDL_calloc((size_t)layout->count + 1, sizeof *layout->gaps);
	if (!layout->gaps) return gaps;
	int first = start;
	for (int i = start; i < end; i++) if (is_tab(layout, i)) first = i + 1;
	for (int i = start; i < end; i++) {
		if (i > first && is_space(units[i - 1].class)) gaps.spaces++;
		else if (i > first && !is_space(units[i].class)) gaps.letters++;
		layout->gaps[i] = gaps;
	}
	return gaps;
}

TextGaps text_layout_get_gaps(const TextLayout *layout, size_t offset) {
	const int unit = find_unit(layout, offset);
	return layout->gaps && unit < layout->count ? layout->gaps[unit] : (TextGaps){0};
}

static TextGaps subtract_gaps(TextGaps a, TextGaps b) {
	return (TextGaps){a.spaces - b.spaces, a.letters - b.letters};
}

const TextLine *text_layout_wrap_with(TextLayout *layout, const TextWrapOptions *options, int *count, float *height) {
	if (layout->wrapped && wraps_equally(&layout->options, options)) {
		*count = layout->line_count;
		*height = layout->height;
		return layout->line_count ? layout->lines : NULL;
	}
	const TextUnit *units = layout->units;
	const int max_lines = options->max_lines;
	layout->wrapped = true;
	layout->options = *options;
	layout->line_count = 0;
	layout->height = 0;
	if (layout->placed) clear_places(layout);

	// 有环绕的区域时，一排可能分成几段，segment 为正在使用的一段。
	TextSpan segments[SEGMENT_COUNT] = {{0, options->width}};
	int segment_count = 1, segment = 0, row = 0;
	float y = 0, row_height = 0;
	for (int start = 0; start < layout->count && (max_lines <= 0 || layout->line_count < max_lines);) {
		const bool paragraph_start = start == 0 || units[start - 1].class == BREAK_NEWLINE, first = layout->line_count == row;
		const ParagraphStyle *paragraph = get_paragraph(layout, start);
		if (first) {
			if (row) {
				y += paragraph->line_spacing > 0 ? paragraph->line_spacing : options->line_spacing;
				if (paragraph_start) y += get_paragraph(layout, start - 1)->spacing;
			}
			float extra;
			const float line_height = adjust_height(paragraph, (float)get_style(layout, start)->line_skip, &extra);
			for (int tries = 0; options->get_segments && tries < 10000; tries++, y += SDL_max(line_height, 1)) { // 放不下时继续向下
				segment_count = options->get_segments(options->context, y, line_height, segments, SEGMENT_COUNT);
				if (segment_count > 0) break;
			}
			segment = 0;
			row_height = 0;
		}
		// 从右向左时先用右边的一段，列表的缩进也在右边。段落自己的缩进不分方向，与 NSParagraphStyle 相同。
		const bool right_to_left = units[start].paragraph_rtl;
		const TextSpan *area = &segments[right_to_left ? segment_count - 1 - segment : segment];
		const float own = segment ? 0 : paragraph_start ? paragraph->first_line_indent : paragraph->indent, leading = segment ? 0 : options->indent;
		const float left = area->left + own + (right_to_left ? 0 : leading), tail = options->width - area->right + paragraph->tail_indent + (right_to_left ? leading : 0);
		const float available = SDL_max(0, options->width - left - tail);
		bool hyphen;
		int end = find_line_end(layout, start, available, options, &hyphen), mark_width = 0; // 末尾的省略号或连字符
		// 窄的一段中放不下一个词时，不从中间断开，换到下一段。
		if (segment + 1 < segment_count && (float)(units[end].x - units[start].x) > available && !is_blank(&units[end - 1])) {
			segment++;
			continue;
		}
		bool ellipsis = false;
		if (max_lines > 0 && layout->line_count == max_lines - 1) {
			for (int i = end; i < layout->count && !ellipsis; i++) ellipsis = !is_blank(&units[i]);
			if (ellipsis) end = find_ellipsis_end(layout, start, available, &mark_width);
		}
		if (ellipsis) hyphen = false;
		else if (hyphen) mark_width = (int)get_hyphen_width(layout, end - 1);
		int draw_end = end;
		while (draw_end > start && is_blank(&units[draw_end - 1])) draw_end--;

		// 行高由这一行最高的内容决定。空行使用换行符的样式。
		int ascent = 0, below = 0, line_skip = 0;
		for (int i = start; i < SDL_max(draw_end, start + 1); i++) {
			ascent = SDL_max(ascent, units[i].ascent);
			below = SDL_max(below, units[i].below);
			if (i == start || units[i].style != units[i - 1].style) line_skip = SDL_max(line_skip, get_style(layout, i)->line_skip);
		}
		TextLine *line = add_line(layout);
		if (!line) break;
		float extra;
		const float line_height = adjust_height(paragraph, (float)SDL_max(line_skip, ascent + below), &extra);
		*line = (TextLine){
			.start_index = units[start].offset,
			.length = units[end].offset - units[start].offset,
			.draw_length = units[draw_end].offset - units[start].offset,
			.width = (float)(units[draw_end].x - units[start].x + mark_width),
			.y = y, .height = line_height, .ascent = (float)ascent + extra, .ellipsis = ellipsis, .hyphen = hyphen,
			.indent = left, .tail_indent = tail, .alignment = paragraph->alignment, .right_to_left = right_to_left
		};
		row_height = SDL_max(row_height, line_height);
		const bool ended = units[end - (end > start)].class == BREAK_NEWLINE;
		line->natural_width = line->width;
		if (paragraph->alignment == TEXT_ALIGN_JUSTIFIED && !ended && !ellipsis && end < layout->count && line->width < available) {
			line->gaps = mark_gaps(layout, start, draw_end);
			line->gap_size = TTF_GetFontSize(get_style(layout, start)->font);
			for (int i = draw_end; layout->gaps && i < end; i++) layout->gaps[i] = line->gaps; // 行尾的空白
			if (text_line_is_expanded(line)) line->width = available;
		}
		start = end;
		if (++segment < segment_count && !ended && !ellipsis && start < layout->count) continue;
		y += finish_row(layout, row, row_height);
		row = layout->line_count;
		layout->height = y;
		if (ellipsis) break;
	}
	if (row < layout->line_count) layout->height = y + finish_row(layout, row, row_height);
	*count = layout->line_count;
	*height = layout->height;
	return layout->line_count ? layout->lines : NULL;
}

float text_layout_get_empty_height(TTF_Font *font, const TextStyle *style, const ParagraphStyle *paragraph, float *ascent) {
	float extra;
	TTF_Font *resolved = resolve_font(font, style);
	if (resolved) font = resolved;
	const float height = adjust_height(paragraph, (float)TTF_GetFontLineSkip(font), &extra);
	*ascent = (float)TTF_GetFontAscent(font) + extra;
	return height;
}

const TextLine *text_layout_wrap(TextLayout *layout, float width, int max_lines, float line_spacing, int *count, float *height) {
	return text_layout_wrap_with(layout, &(TextWrapOptions){.width = width, .max_lines = max_lines, .line_spacing = line_spacing}, count, height);
}

// MARK: ---Display Order---
static bool add_run(TextLayout *layout, int *count, TextRun run) {
	if (*count == layout->run_capacity) {
		int capacity = layout->run_capacity ? layout->run_capacity * 2 : 8;
		TextRun *runs = SDL_realloc(layout->runs, (size_t)capacity * sizeof(TextRun));
		if (!runs) return false;
		layout->runs = runs;
		layout->run_capacity = capacity;
	}
	layout->runs[(*count)++] = run;
	return true;
}

// 从最高的层级开始，依次把层级不低于它的连续各段反转（UAX #9 的 L2）。
static void reorder_runs(TextRun *runs, int count) {
	int highest = 0;
	for (int i = 0; i < count; i++) highest = SDL_max(highest, runs[i].level);
	for (int level = highest; level > 0; level--) {
		for (int i = 0; i < count; i++) {
			if (runs[i].level < level) continue;
			int end = i;
			while (end < count && runs[end].level >= level) end++;
			for (int a = i, b = end - 1; a < b; a++, b--) {
				TextRun run = runs[a];
				runs[a] = runs[b];
				runs[b] = run;
			}
			i = end;
		}
	}
}

bool text_layout_matches(const TextLayout *layout, const AttributedText *attributed) {
	return layout->version == (attributed ? attributed_text_get_version(attributed) : 0);
}

TextRun *text_layout_get_runs(TextLayout *layout, const TextLine *line, int *count) {
	const TextUnit *units = layout->units;
	int start = 0, end = layout->count;
	while (start < end) {
		int middle = (start + end) / 2;
		if (units[middle].offset < line->start_index) start = middle + 1;
		else end = middle;
	}
	end = start;
	while (end < layout->count && units[end].offset < line->start_index + line->draw_length) end++;

	*count = 0;
	bool paragraph_rtl = units[start].paragraph_rtl, has_levels = paragraph_rtl;
	for (int i = start; i < end; i++) has_levels |= units[i].level > 0;
	for (int i = start, next; i < end; i = next) {
		next = find_run_end(layout, i, end);
		const TextRunStyle *style = get_style(layout, i);
		bool is_attachment = text_run_is_attachment(&style->run), is_emoji = units[i].class == BREAK_EMOJI && !is_attachment;
		TextRun run = {
			.text = layout->text + units[i].offset, .length = units[next].offset - units[i].offset,
			.font = is_emoji ? style->set->fallbacks[1] : get_run_font(style, units[i].font),
			.is_emoji = is_emoji, .is_attachment = is_attachment, .is_tab = is_tab(layout, i), .level = units[i].level, .style = style, .width = units[next].x - units[i].x
		};
		if (has_levels) run.direction = get_direction(run.level, units[i].class);
		if (text_line_is_expanded(line)) run.gaps = subtract_gaps(next < end ? layout->gaps[next] : line->gaps, layout->gaps[i]);
		if (!add_run(layout, count, run)) return NULL;
	}
	const TextRunStyle *last = get_style(layout, end > start ? end - 1 : start);
	if ((line->ellipsis || line->hyphen) && !add_run(layout, count, (TextRun){
		.text = line->ellipsis ? TEXT_ELLIPSIS : TEXT_HYPHEN, .length = line->ellipsis ? sizeof TEXT_ELLIPSIS - 1 : sizeof TEXT_HYPHEN - 1, .font = last->font, .level = paragraph_rtl, .style = last,
		.width = (int)line->natural_width - (units[end].x - units[start].x)
	})) return NULL;
	if (has_levels) reorder_runs(layout->runs, *count);
	return layout->runs;
}

// MARK: ---Caret---
// 第一个位置不小于 offset 的字。
static int find_unit(const TextLayout *layout, size_t offset) {
	int start = 0, end = layout->count;
	while (start < end) {
		int middle = (start + end) / 2;
		if (layout->units[middle].offset < offset) start = middle + 1;
		else end = middle;
	}
	return start;
}

// 计算 [first, end) 这一段中每个字的范围，从 x 开始。返回这一段的宽度。
static float place_run(TextLayout *layout, const TextRun *run, int first, int end, float x) {
	FontSet *set = get_style(layout, first)->set;
	const TextUnit *units = layout->units;
	TextSpan *places = layout->places;
	if (run->is_emoji) {
		places[first] = (TextSpan){x, x + (float)set->emoji_height};
		return (float)set->emoji_height;
	}
	if (run->is_tab || run->is_attachment) {
		places[first] = (TextSpan){x, x + (float)run->width};
		return (float)run->width;
	}
	// 直接测量只能得到整数，放大后再测量。
	TTF_Font *precise = set ? font_set_get_precise(set, units[first].font) : NULL;
	float scale = precise ? 1.0f / FONT_PRECISION : 1;
	TTF_Font *font = precise ? precise : run->font;
	TTF_Text *text = TTF_CreateText(NULL, font, run->text, run->length);
	int size = 0;
	if (text && run->direction != TTF_DIRECTION_INVALID) TTF_SetTextDirection(text, run->direction);
	if (text) TTF_GetTextSize(text, &size, NULL);
	float width = (float)size * scale;
	bool right_to_left = run->level % 2;
	for (int i = first; i < end; i++) places[i] = (TextSpan){x, x + width};

	int unit = first;
	const SDL_Rect *previous = NULL;
	for (int i = 0; text && i < text->internal->num_clusters; i++) {
		const TTF_SubString *cluster = &text->internal->clusters[i];
		Uint32 offset = units[first].offset + (Uint32)cluster->offset;
		if (!cluster->length) continue;
		while (unit < end && units[unit].offset < offset) unit++;
		if (unit == end) break;
		if (unit > first && units[unit].offset == offset && previous) {
			// SDL_ttf 给出的是笔画的范围。从左向右时减去笔画左侧的留白，得到书写位置。
			// 阿拉伯文的字母连在一起，形状随位置变化，取两个字笔画之间的中点。
			float edge;
			if (right_to_left) {
				edge = (float)(previous->x + cluster->rect.x + cluster->rect.w) / 2;
			} else {
				const char *p = layout->text + offset;
				int left = 0;
				TTF_GetGlyphMetrics(font, SDL_StepUTF8(&p, NULL), &left, NULL, NULL, NULL, NULL);
				edge = (float)(cluster->rect.w ? cluster->rect.x - left : cluster->rect.x);
			}
			edge = x + edge * scale;
			TextSpan *before = &places[unit - 1], *place = &places[unit];
			edge = SDL_clamp(edge, before->left, before->right);
			if (right_to_left) before->left = place->right = edge;
			else before->right = place->left = edge;
		}
		previous = &cluster->rect;
	}
	if (text) TTF_DestroyText(text);
	return width;
}

// 两端对齐时把每个字移到拉开之后的位置，拉开的部分两边的字各占一半。
static void expand_places(TextLayout *layout, const TextRun *runs, int count, TextExpansion expansion) {
	float shift = 0;
	for (int i = 0; i < count; i++) {
		const size_t offset = (size_t)(runs[i].text - layout->text);
		const int first = find_unit(layout, offset), end = find_unit(layout, offset + runs[i].length);
		const float total = text_expansion_get_distance(expansion, runs[i].gaps);
		for (int k = first; k < end; k++) {
			const bool right_to_left = layout->units[k].level % 2;
			const float own = text_expansion_get_distance(expansion, subtract_gaps(layout->gaps[k], layout->gaps[first]));
			const float previous = k > first ? text_expansion_get_distance(expansion, subtract_gaps(layout->gaps[k - 1], layout->gaps[first])) : 0;
			const float next = k + 1 < end ? text_expansion_get_distance(expansion, subtract_gaps(layout->gaps[k + 1], layout->gaps[first])) : total;
			// 一段的第一个字之前拉开的部分，由前一段的最后一个字留出。
			const float moved = shift + (right_to_left ? total - own : own), opened = (own - previous) / 2, closed = (next - own) / 2;
			layout->places[k].left += moved - (right_to_left ? closed : opened);
			layout->places[k].right += moved + (right_to_left ? opened : closed);
		}
		shift += total;
	}
}

// mark_width 为行尾连字符的宽度，它不在 line 中。
static void place_runs(TextLayout *layout, const TextLine *line, float mark_width) {
	int count;
	const TextRun *runs = text_layout_get_runs(layout, line, &count);
	float x = 0, measured = 0, blank = 0; // 制表符之后从测量时的位置继续，上下几行才能对齐
	for (int i = 0; runs && i < count; i++) {
		size_t offset = (size_t)(runs[i].text - layout->text);
		int first = find_unit(layout, offset), end = find_unit(layout, offset + runs[i].length);
		measured += (float)runs[i].width;
		if (first >= end) continue;
		float width = place_run(layout, &runs[i], first, end, x);
		if (runs[i].is_tab) {
			layout->places[first].right = SDL_max(measured, x + 1);
			width = layout->places[first].right - x;
		}
		x += width;
	}
	if (!runs || !text_line_is_expanded(line)) return;
	// 行尾的空白不算在内。
	for (int i = find_unit(layout, line->start_index + line->length) - 1; i >= 0 && layout->units[i].offset >= line->start_index && is_blank(&layout->units[i]); i--) {
		blank += layout->places[i].right - layout->places[i].left;
	}
	expand_places(layout, runs, count, text_line_get_expansion(line, line->width - mark_width - (x - blank), line->gap_size));
}

static bool place_units(TextLayout *layout) {
	if (layout->places && !layout->placed) return true;
	clear_places(layout);
	layout->places = SDL_calloc((size_t)layout->count + 1, sizeof(TextSpan));
	if (!layout->places) return false;
	place_runs(layout, &(TextLine){.length = layout->length, .draw_length = layout->length}, 0);
	return true;
}

// 只计算用到的行。包括行尾的空白，光标可以停在那里。
static bool place_line(TextLayout *layout, int index) {
	if (index < 0 || index >= layout->line_count) return false;
	if (!layout->placed) {
		clear_places(layout);
		layout->places = SDL_calloc((size_t)layout->count + 1, sizeof(TextSpan));
		layout->placed = SDL_calloc((size_t)layout->line_count, 1);
		if (!layout->places || !layout->placed) {
			clear_places(layout);
			return false;
		}
	}
	if (layout->placed[index]) return true;
	layout->placed[index] = true;
	TextLine line = layout->lines[index];
	line.draw_length = line.length;
	const float mark_width = line.hyphen ? get_hyphen_width(layout, find_unit(layout, line.start_index + line.length) - 1) : 0;
	line.ellipsis = line.hyphen = false;
	place_runs(layout, &line, mark_width);
	return true;
}

// 字的开头和结尾在哪一边，取决于文字的方向。
static float get_edge(const TextLayout *layout, int unit, bool end) {
	bool right = end != (layout->units[unit].level % 2 == 1);
	return right ? layout->places[unit].right : layout->places[unit].left;
}

float text_layout_get_width(TextLayout *layout) {
	float width = 0;
	if (!place_units(layout)) return text_layout_get_natural_width(layout);
	for (int i = 0; i < layout->count; i++) width = SDL_max(width, layout->places[i].right);
	return width;
}

float text_layout_get_x(TextLayout *layout, size_t offset) {
	if (!layout->count || !place_units(layout)) return 0;
	int unit = find_unit(layout, offset);
	return unit < layout->count ? get_edge(layout, unit, false) : get_edge(layout, unit - 1, true);
}

// [first, end) 中离 x 最近的光标位置。
static size_t find_offset(const TextLayout *layout, int first, int end, float x) {
	int best = first;
	float best_distance = FLT_MAX;
	for (int i = first; i < end; i++) {
		TextSpan place = layout->places[i];
		float distance = x < place.left ? place.left - x : x > place.right ? x - place.right : 0;
		if (distance >= best_distance) continue;
		best = i;
		best_distance = distance;
	}
	TextSpan place = layout->places[best];
	bool right_half = x > (place.left + place.right) / 2, right_to_left = layout->units[best].level % 2;
	return layout->units[right_half != right_to_left ? best + 1 : best].offset;
}

size_t text_layout_get_offset(TextLayout *layout, float x) {
	return layout->count && place_units(layout) ? find_offset(layout, 0, layout->count, x) : 0;
}

size_t text_layout_step(const TextLayout *layout, size_t offset, bool backward) {
	int unit = find_unit(layout, offset);
	if (backward) return unit ? layout->units[unit - 1].offset : 0;
	if (unit < layout->count && layout->units[unit].offset == offset) unit++;
	return layout->units[unit].offset;
}

static int collect_spans(const TextLayout *layout, int first, int last, TextSpan *spans, int max) {
	int count = 0;
	for (int i = first; i < last; i++) {
		TextSpan place = layout->places[i];
		TextSpan *span = count ? &spans[count - 1] : NULL;
		if (span && place.left <= span->right && place.right >= span->left) {
			span->left = SDL_min(span->left, place.left);
			span->right = SDL_max(span->right, place.right);
		} else if (count < max) {
			spans[count++] = place;
		}
	}
	return count;
}

int text_layout_get_spans(TextLayout *layout, size_t start, size_t end, TextSpan *spans, int max) {
	return place_units(layout) ? collect_spans(layout, find_unit(layout, start), find_unit(layout, end), spans, max) : 0;
}

// MARK: ---Caret in Lines---
const char *text_layout_get_text(const TextLayout *layout) {
	return layout->text;
}

int text_layout_get_line_index(const TextLayout *layout, size_t offset, bool upstream) {
	int start = 0, end = layout->line_count - 1; // 最后一个开头不在 offset 之后的行
	while (start < end) {
		int middle = (start + end + 1) / 2;
		if (layout->lines[middle].start_index <= offset) start = middle;
		else end = middle - 1;
	}
	return upstream && start > 0 && layout->lines[start].start_index == offset ? start - 1 : start;
}

// 这一行的字，不包括换行符。
static void get_line_units(const TextLayout *layout, int line, int *first, int *end) {
	const TextLine *found = &layout->lines[line];
	*first = find_unit(layout, found->start_index);
	*end = find_unit(layout, found->start_index + found->length);
	if (*end > *first && layout->units[*end - 1].class == BREAK_NEWLINE) --*end;
}

bool text_layout_starts_right_to_left(const TextLayout *layout) {
	return layout->count && layout->units[0].paragraph_rtl;
}

bool text_layout_is_right_to_left(const TextLayout *layout, size_t offset) {
	const int unit = SDL_min(find_unit(layout, offset), layout->count - 1);
	return unit >= 0 && layout->units[unit].level % 2;
}

float text_layout_get_line_x(TextLayout *layout, int line, size_t offset) {
	int first, end;
	if (!place_line(layout, line)) return 0;
	get_line_units(layout, line, &first, &end);
	if (first == end) return 0;
	const int unit = SDL_clamp(find_unit(layout, offset), first, end);
	return unit < end ? get_edge(layout, unit, false) : get_edge(layout, unit - 1, true);
}

size_t text_layout_get_line_offset(TextLayout *layout, int line, float x) {
	int first, end;
	if (!place_line(layout, line)) return 0;
	get_line_units(layout, line, &first, &end);
	return first < end ? find_offset(layout, first, end, x) : layout->units[first].offset;
}

int text_layout_get_line_spans(TextLayout *layout, int line, size_t start, size_t end, TextSpan *spans, int max) {
	int first, last;
	if (!place_line(layout, line)) return 0;
	get_line_units(layout, line, &first, &last);
	return collect_spans(layout, SDL_max(first, find_unit(layout, start)), SDL_min(last, find_unit(layout, end)), spans, max);
}
