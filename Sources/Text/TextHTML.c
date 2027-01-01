#include "TextFormats.h"
#include "TextImport.h"
#include <string.h>

#define BASE_SIZE 13.0f // 没有指定字号时，标题等相对于它
#define WEB_SIZE 16.0f  // CSS 中的 em 相对于浏览器默认的字号
enum { DEPTH_LIMIT = 200, RULE_LIMIT = 2000, NAME_SIZE = 32 };

// 继承的样式，以及只对当前元素有效的几项。
typedef struct HtmlStyle {
	TextStyle text;
	TextAlignment alignment;
	bool keeps_space, hidden;
	bool converts_space; // 不换行空格是由普通空格换来的，如 Apple-converted-space
	TextListMarker marker; // list-style-type
	// 以下不继承
	float margin_top, margin_bottom, margin_left, text_indent, width, border_width;
	bool width_is_fraction, has_border;
	SDL_Color block_background, border_color;
	TextVerticalAlignment vertical;
} HtmlStyle;

typedef struct HtmlElement {
	char name[NAME_SIZE];
	HtmlStyle style;
	bool is_list, is_ordered, has_marker; // has_marker 为 li 还没有写出标记
	int list_start;
} HtmlElement;

typedef struct CssRule {
	char tag[NAME_SIZE], class[64]; // 空的表示不限制
	const char *body;
	size_t length;
} CssRule;

// 一层表格读到哪里了。
typedef struct HtmlTable {
	int row, column, column_count;
	int covered[TEXT_TABLE_COLUMN_LIMIT]; // 上面的格子还占据几行
	float widths[TEXT_TABLE_COLUMN_LIMIT];
	bool has_border;
	float padding;
} HtmlTable;

typedef struct HtmlReader {
	TextImporter importer;
	HtmlElement stack[DEPTH_LIMIT];
	int depth;
	int ignored_depth; // 太深的元素不再记录
	CssRule *rules;
	int rule_count;
	bool pending_space;
	TextStyle space_style; // 合并之后的空格使用第一个空白的样式
	float previous_margin; // 上一段下面的边距，与这一段上面的合并
	HtmlTable tables[TEXT_TABLE_DEPTH_LIMIT];
	int table_depth; // 超过 TEXT_TABLE_DEPTH_LIMIT 的表格只保留文字
	char **strings; // 链接的地址，结束时释放
	int string_count;
} HtmlReader;

// MARK: ---字符---
static bool is_space(char c) {
	return c == ' ' || c == '\n' || c == '\r' || c == '\t' || c == '\f';
}

static bool equals(const char *a, size_t length, const char *b) {
	return SDL_strlen(b) == length && SDL_strncasecmp(a, b, length) == 0;
}

static size_t decode_entity(const char *p, const char *end, char out[8]) {
	static const struct { const char *name; Uint32 value; } names[] = {
		{"amp", '&'}, {"lt", '<'}, {"gt", '>'}, {"quot", '"'}, {"apos", '\''}, {"nbsp", 0xA0}, {"ndash", 0x2013}, {"mdash", 0x2014}, {"hellip", 0x2026}, {"copy", 0xA9}, {"reg", 0xAE},
		{"trade", 0x2122}, {"laquo", 0xAB}, {"raquo", 0xBB}, {"lsquo", 0x2018}, {"rsquo", 0x2019}, {"ldquo", 0x201C}, {"rdquo", 0x201D}, {"bull", 0x2022}, {"middot", 0xB7}, {"times", 0xD7},
		{"divide", 0xF7}, {"deg", 0xB0}, {"euro", 0x20AC}, {"pound", 0xA3}, {"yen", 0xA5}, {"cent", 0xA2}, {"sect", 0xA7}, {"para", 0xB6}, {"shy", 0xAD}, {"larr", 0x2190}, {"uarr", 0x2191},
		{"rarr", 0x2192}, {"darr", 0x2193}, {"ensp", 0x2002}, {"emsp", 0x2003}, {"thinsp", 0x2009}, {"zwj", 0x200D}, {"zwnj", 0x200C}, {"iexcl", 0xA1}, {"iquest", 0xBF}, {"plusmn", 0xB1},
		{"eacute", 0xE9}, {"egrave", 0xE8}, {"agrave", 0xE0}, {"ccedil", 0xE7}, {"ouml", 0xF6}, {"auml", 0xE4}, {"uuml", 0xFC}, {"szlig", 0xDF}, {"ntilde", 0xF1}
	};
	const char *stop = p + 1;
	while (stop < end && stop - p < 12 && *stop != ';' && !is_space(*stop) && *stop != '<' && *stop != '&') stop++;
	const size_t length = (size_t)(stop - p - 1);
	Uint32 value = 0;
	if (length > 1 && p[1] == '#') {
		const bool hex = p[2] == 'x' || p[2] == 'X';
		for (const char *c = p + (hex ? 3 : 2); c < stop; c++) {
			const int digit = *c >= '0' && *c <= '9' ? *c - '0' : hex && SDL_isxdigit((Uint8)*c) ? SDL_tolower((Uint8)*c) - 'a' + 10 : -1;
			if (digit < 0) return 0;
			value = value * (hex ? 16 : 10) + (Uint32)digit;
		}
	} else if (stop < end && *stop == ';') {
		for (size_t i = 0; i < SDL_arraysize(names) && !value; i++) {
			if (SDL_strlen(names[i].name) == length && SDL_strncmp(p + 1, names[i].name, length) == 0) value = names[i].value;
		}
	}
	if (!value || value > 0x10FFFF || (value >= 0xD800 && value <= 0xDFFF)) return 0;
	*SDL_UCS4ToUTF8(value, out) = 0;
	return (size_t)(stop - p) + (stop < end && *stop == ';');
}

// 复制并换掉其中的 &amp; 等。用 SDL_free 释放。
static char *decode(const char *string, size_t length) {
	char *result = SDL_malloc(length + 1), *out = result; // 换掉之后不会更长
	const char *end = string + length;
	while (result && string < end) {
		char letter[8];
		const size_t used = *string == '&' ? decode_entity(string, end, letter) : 0;
		if (used) {
			for (const char *c = letter; *c; c++) *out++ = *c;
			string += used;
		} else {
			*out++ = *string++;
		}
	}
	if (result) *out = 0;
	return result;
}

// MARK: ---CSS---
static bool parse_color(const char *value, size_t length, SDL_Color *color) {
	static const struct { const char *name; Uint32 value; } names[] = {
		{"black", 0x000000}, {"white", 0xFFFFFF}, {"red", 0xFF0000}, {"green", 0x008000}, {"blue", 0x0000FF}, {"yellow", 0xFFFF00}, {"gray", 0x808080}, {"grey", 0x808080}, {"silver", 0xC0C0C0},
		{"orange", 0xFFA500}, {"purple", 0x800080}, {"navy", 0x000080}, {"teal", 0x008080}, {"maroon", 0x800000}, {"olive", 0x808000}, {"lime", 0x00FF00}, {"aqua", 0x00FFFF}, {"cyan", 0x00FFFF},
		{"fuchsia", 0xFF00FF}, {"magenta", 0xFF00FF}, {"pink", 0xFFC0CB}, {"brown", 0xA52A2A}, {"gold", 0xFFD700}, {"crimson", 0xDC143C}, {"tomato", 0xFF6347}, {"lightgray", 0xD3D3D3}, {"darkgray", 0xA9A9A9}, {"windowtext", 0x000000}
	};
	char text[96];
	SDL_strlcpy(text, value, SDL_min(length + 1, sizeof text));
	if (*text == '#') {
		const size_t digits = strspn(text + 1, "0123456789abcdefABCDEF");
		const Uint32 number = (Uint32)SDL_strtoul(text + 1, NULL, 16);
		if (digits == 3 || digits == 4) {
			const int shift = digits == 4 ? 4 : 0;
			*color = (SDL_Color){(Uint8)((number >> (8 + shift) & 15) * 17), (Uint8)((number >> (4 + shift) & 15) * 17), (Uint8)((number >> shift & 15) * 17), digits == 4 ? (Uint8)((number & 15) * 17) : 255};
		} else if (digits == 6 || digits == 8) {
			const int shift = digits == 8 ? 8 : 0;
			*color = (SDL_Color){(Uint8)(number >> (16 + shift)), (Uint8)(number >> (8 + shift)), (Uint8)(number >> shift), digits == 8 ? (Uint8)number : 255};
		} else {
			return false;
		}
		return true;
	}
	if (SDL_strncasecmp(text, "rgb", 3) == 0 || SDL_strncasecmp(text, "color(srgb ", 11) == 0) {
		const bool fraction = *text == 'c' || *text == 'C';
		float parts[4] = {0, 0, 0, 1};
		char *p = SDL_strchr(text, '(') ? SDL_strchr(text, '(') + (fraction ? 6 : 1) : text + length;
		for (int i = 0; i < 4 && *p; i++) {
			while (*p && !SDL_isdigit((Uint8)*p) && *p != '.' && *p != '-') p++;
			if (!*p) break;
			char *next;
			parts[i] = (float)SDL_strtod(p, &next);
			if (*next == '%') parts[i] *= i < 3 && !fraction ? 2.55f : 0.01f;
			else if (fraction && i < 3) parts[i] *= 255;
			if (next == p) break;
			p = next;
		}
		if (fraction) for (int i = 0; i < 3; i++) parts[i] = SDL_min(parts[i], 255);
		*color = (SDL_Color){(Uint8)SDL_clamp(parts[0] + 0.5f, 0, 255), (Uint8)SDL_clamp(parts[1] + 0.5f, 0, 255), (Uint8)SDL_clamp(parts[2] + 0.5f, 0, 255), (Uint8)SDL_clamp(parts[3] * 255 + 0.5f, 0, 255)};
		return true;
	}
	if (SDL_strcasecmp(text, "transparent") == 0) {
		*color = (SDL_Color){0};
		return true;
	}
	for (size_t i = 0; i < SDL_arraysize(names); i++) {
		if (SDL_strcasecmp(text, names[i].name) != 0) continue;
		*color = (SDL_Color){(Uint8)(names[i].value >> 16), (Uint8)(names[i].value >> 8), (Uint8)names[i].value, 255};
		return true;
	}
	return false;
}

// 长度换算为点，px 和 pt 相同，与系统的 HTML 导入一致。不认识时返回 fallback。
static float parse_length(const char *value, float size, float fallback, bool *is_fraction) {
	char *unit;
	const float number = (float)SDL_strtod(value, &unit);
	if (is_fraction) *is_fraction = *unit == '%';
	if (unit == value) return fallback;
	if (*unit == '%') return is_fraction ? number / 100 : number / 100 * size;
	if (SDL_strncasecmp(unit, "em", 2) == 0) return number * size;
	if (SDL_strncasecmp(unit, "rem", 3) == 0) return number * 16;
	if (SDL_strncasecmp(unit, "in", 2) == 0) return number * 72;
	if (SDL_strncasecmp(unit, "cm", 2) == 0) return number * 72 / 2.54f;
	return number;
}

static float parse_font_size(const char *value, float parent) {
	static const struct { const char *name; float size; } names[] = {{"xx-small", 9}, {"x-small", 10}, {"small", 13}, {"medium", 16}, {"large", 18}, {"x-large", 24}, {"xx-large", 32}};
	for (size_t i = 0; i < SDL_arraysize(names); i++) {
		if (SDL_strcasecmp(value, names[i].name) == 0) return names[i].size;
	}
	if (SDL_strcasecmp(value, "smaller") == 0) return parent * 0.83f;
	if (SDL_strcasecmp(value, "larger") == 0) return parent * 1.2f;
	return parse_length(value, parent, 0, NULL);
}

static void set_weight(TextStyle *style, const char *value) {
	const int number = SDL_atoi(value);
	style->weight = SDL_strcasecmp(value, "bold") == 0 || SDL_strcasecmp(value, "bolder") == 0 || number >= 600 ? FONT_WEIGHT_BOLD : number && number <= 300 ? FONT_WEIGHT_LIGHT : FONT_WEIGHT_REGULAR;
	style->attributes |= TEXT_WEIGHT;
	if (style->weight == FONT_WEIGHT_REGULAR) style->attributes &= ~(Uint32)TEXT_WEIGHT;
}

static void set_family(TextStyle *style, const char *value) {
	char first[64]; // 只看第一种，后面的是备选
	SDL_strlcpy(first, value, SDL_min(strcspn(value, ",") + 1, sizeof first));
	style->monospaced = text_font_is_monospaced(first);
	if (style->monospaced) style->attributes |= TEXT_MONOSPACED;
	else style->attributes &= ~(Uint32)TEXT_MONOSPACED;
}

static void set_size(TextStyle *style, float size) {
	if (size <= 0) return;
	style->attributes |= TEXT_SIZE;
	style->size = SDL_clamp(size, 1, 500);
}

static float get_size(const TextStyle *style) {
	return style->attributes & TEXT_SIZE ? style->size : BASE_SIZE;
}

static void set_color(TextStyle *style, SDL_Color color) {
	style->color = color;
	if (color.a && !text_color_is_default(color)) style->attributes |= TEXT_COLOR;
	else style->attributes &= ~(Uint32)TEXT_COLOR;
}

static void set_background(HtmlStyle *style, SDL_Color color) {
	const bool visible = color.a && !(color.r > 0xFA && color.g > 0xFA && color.b > 0xFA); // 白色的背景通常来自网页本身
	style->block_background = visible ? color : (SDL_Color){0};
	style->text.background = color;
	if (visible) style->text.attributes |= TEXT_BACKGROUND;
	else if (color.a) style->text.attributes &= ~(Uint32)TEXT_BACKGROUND;
}

static void set_lines(TextStyle *style, const char *value) {
	if (SDL_strcasestr(value, "underline")) style->attributes |= TEXT_UNDERLINE, style->underline = SDL_strcasestr(value, "double") ? TEXT_LINE_DOUBLE : TEXT_LINE_SINGLE;
	if (SDL_strcasestr(value, "line-through")) style->attributes |= TEXT_STRIKETHROUGH, style->strikethrough = TEXT_LINE_SINGLE;
	if (SDL_strncasecmp(value, "none", 4) == 0) style->attributes &= ~(Uint32)(TEXT_UNDERLINE | TEXT_STRIKETHROUGH);
}

static TextAlignment parse_alignment(const char *value, TextAlignment fallback) {
	if (SDL_strcasecmp(value, "center") == 0) return TEXT_ALIGN_CENTER;
	if (SDL_strcasecmp(value, "right") == 0 || SDL_strcasecmp(value, "end") == 0) return TEXT_ALIGN_RIGHT;
	if (SDL_strcasecmp(value, "justify") == 0) return TEXT_ALIGN_JUSTIFIED;
	if (SDL_strcasecmp(value, "left") == 0 || SDL_strcasecmp(value, "start") == 0) return TEXT_ALIGN_NATURAL;
	return fallback;
}

static TextListMarker parse_marker(const char *value, TextListMarker fallback) {
	static const struct { const char *name; TextListMarker marker; } names[] = {
		{"disc", TEXT_LIST_DISC}, {"circle", TEXT_LIST_CIRCLE}, {"square", TEXT_LIST_SQUARE}, {"decimal", TEXT_LIST_DECIMAL}, {"lower-alpha", TEXT_LIST_LOWER_ALPHA}, {"lower-latin", TEXT_LIST_LOWER_ALPHA},
		{"upper-alpha", TEXT_LIST_UPPER_ALPHA}, {"upper-latin", TEXT_LIST_UPPER_ALPHA}, {"lower-roman", TEXT_LIST_LOWER_ROMAN}, {"upper-roman", TEXT_LIST_UPPER_ROMAN}, {"none", TEXT_LIST_NONE}
	};
	static const struct { char type; TextListMarker marker; } types[] = {{'1', TEXT_LIST_DECIMAL}, {'a', TEXT_LIST_LOWER_ALPHA}, {'A', TEXT_LIST_UPPER_ALPHA}, {'i', TEXT_LIST_LOWER_ROMAN}, {'I', TEXT_LIST_UPPER_ROMAN}};
	for (size_t i = 0; i < SDL_arraysize(types) && *value && !value[1]; i++) if (types[i].type == *value) return types[i].marker;
	for (size_t i = 0; i < SDL_arraysize(names); i++) if (SDL_strcasecmp(value, names[i].name) == 0) return names[i].marker;
	return SDL_strstr(value, "⁃") ? TEXT_LIST_HYPHEN : fallback;
}

// font: italic bold 13.0px/1.5 'Helvetica Neue', serif
static void apply_font(HtmlStyle *style, char *value) {
	char *rest = value;
	while (*rest) {
		while (is_space(*rest)) rest++;
		const size_t length = strcspn(rest, " \t\n");
		if (!length) break;
		const bool is_size = (SDL_isdigit((Uint8)*rest) || *rest == '.') && !(length == 3 && strspn(rest, "0123456789") == 3);
		char word[64];
		SDL_strlcpy(word, rest, SDL_min(length + 1, sizeof word));
		rest += length;
		if (is_size) {
			set_size(&style->text, parse_font_size(word, get_size(&style->text)));
			while (is_space(*rest)) rest++;
			if (*rest) set_family(&style->text, rest);
			return;
		}
		if (SDL_strcasecmp(word, "italic") == 0 || SDL_strcasecmp(word, "oblique") == 0) style->text.attributes |= TEXT_ITALIC, style->text.italic = true;
		else if (SDL_strcasecmp(word, "bold") == 0 || SDL_atoi(word)) set_weight(&style->text, word);
	}
}

static void apply_border(HtmlStyle *style, const char *value) {
	style->has_border = !SDL_strcasestr(value, "none") && !SDL_strcasestr(value, "hidden") && SDL_strncmp(value, "0", 1) != 0;
	style->border_width = style->has_border ? SDL_clamp(parse_length(value, BASE_SIZE, 1, NULL), 0.5f, 20) : 0;
	for (const char *p = value; *p;) { // 颜色在后面，rgb() 中可以有空格
		while (is_space(*p)) p++;
		size_t length = 0;
		for (int inside = 0; p[length] && (inside || !is_space(p[length])); length++) inside += p[length] == '(' ? 1 : p[length] == ')' ? -1 : 0;
		if (parse_color(p, length, &style->border_color)) break;
		p += length;
	}
}

static void apply_margin(HtmlStyle *style, const char *value, float size) {
	float parts[4];
	int count = 0;
	for (const char *p = value; *p && count < 4;) {
		while (is_space(*p)) p++;
		if (!*p) break;
		parts[count++] = parse_length(p, size, 0, NULL);
		p += strcspn(p, " \t\n");
	}
	if (!count) return;
	style->margin_top = parts[0];
	style->margin_bottom = count > 2 ? parts[2] : parts[0];
	style->margin_left = count > 3 ? parts[3] : count > 1 ? parts[1] : parts[0];
}

static void apply_declaration(HtmlStyle *style, const char *name, size_t name_length, char *value, float parent_size) {
	#define IS(text) equals(name, name_length, text)
	char *important = SDL_strchr(value, '!');
	if (important) *important = 0;
	for (size_t end = SDL_strlen(value); end && is_space(value[end - 1]);) value[--end] = 0;
	TextStyle *text = &style->text;
	const float size = get_size(text);
	SDL_Color color;
	if (!*value || SDL_strcasecmp(value, "inherit") == 0) return;
	if (IS("color")) {
		if (parse_color(value, SDL_strlen(value), &color)) set_color(text, color);
	} else if (IS("background-color") || IS("background")) {
		if (parse_color(value, IS("background") ? strcspn(value, *value == 'r' ? ")" : " ") + 1 : SDL_strlen(value), &color)) set_background(style, color);
	} else if (IS("font-weight")) set_weight(text, value);
	else if (IS("font-style")) {
		text->italic = SDL_strcasecmp(value, "normal") != 0;
		if (text->italic) text->attributes |= TEXT_ITALIC;
		else text->attributes &= ~(Uint32)TEXT_ITALIC;
	} else if (IS("font-size")) set_size(text, parse_font_size(value, parent_size));
	else if (IS("font-family")) set_family(text, value);
	else if (IS("font")) apply_font(style, value);
	else if (IS("text-decoration") || IS("text-decoration-line")) set_lines(text, value);
	else if (IS("vertical-align")) {
		if (SDL_strcasecmp(value, "super") == 0 || SDL_strcasecmp(value, "sub") == 0) text->attributes |= TEXT_BASELINE_OFFSET, text->baseline_offset = *value == 's' && value[2] == 'p' ? size * 0.35f : size * -0.15f;
		style->vertical = SDL_strcasecmp(value, "middle") == 0 ? TEXT_VERTICAL_MIDDLE : SDL_strcasecmp(value, "bottom") == 0 ? TEXT_VERTICAL_BOTTOM : TEXT_VERTICAL_TOP;
	} else if (IS("text-align")) style->alignment = parse_alignment(value, style->alignment);
	else if (IS("white-space") || IS("white-space-collapse")) style->keeps_space = SDL_strncasecmp(value, "pre", 3) == 0 || SDL_strncasecmp(value, "break-spaces", 12) == 0;
	else if (IS("display")) style->hidden |= SDL_strcasecmp(value, "none") == 0;
	else if (IS("list-style-type") || IS("list-style")) style->marker = parse_marker(value, style->marker);
	else if (IS("margin")) apply_margin(style, value, size);
	else if (IS("margin-top")) style->margin_top = parse_length(value, size, 0, NULL);
	else if (IS("margin-bottom")) style->margin_bottom = parse_length(value, size, 0, NULL);
	else if (IS("margin-left")) style->margin_left = parse_length(value, size, 0, NULL);
	else if (IS("text-indent")) style->text_indent = parse_length(value, size, 0, NULL);
	else if (IS("width")) style->width = parse_length(value, size, 0, &style->width_is_fraction);
	else if (IS("border") || IS("border-top") || IS("border-bottom")) apply_border(style, value);
	else if (IS("border-style")) style->has_border = SDL_strncasecmp(value, "none", 4) != 0;
	else if (IS("border-width")) style->border_width = SDL_clamp(parse_length(value, size, 1, NULL), 0, 20);
	else if (IS("border-color")) parse_color(value, *value == 'r' ? strcspn(value, ")") + 1 : strcspn(value, " "), &style->border_color);
	#undef IS
}

static void apply_css(HtmlStyle *style, const char *css, size_t length, float parent_size) {
	const char *end = css + length;
	while (css < end) {
		while (css < end && (is_space(*css) || *css == ';')) css++;
		const char *name = css;
		while (css < end && *css != ':' && *css != ';') css++;
		if (css == end || *css == ';') continue;
		size_t name_length = (size_t)(css - name);
		while (name_length && is_space(name[name_length - 1])) name_length--;
		for (css++; css < end && is_space(*css);) css++;
		const char *value = css;
		char quote = 0;
		for (int inside = 0; css < end && (*css != ';' || quote || inside > 0); css++) { // url(data:…;…) 中有分号
			if (quote) quote = *css == quote ? 0 : quote;
			else if (*css == '"' || *css == '\'') quote = *css;
			else inside += *css == '(' ? 1 : *css == ')' ? -1 : 0;
		}
		char copy[256];
		SDL_strlcpy(copy, value, SDL_min((size_t)(css - value) + 1, sizeof copy));
		apply_declaration(style, name, name_length, copy, parent_size);
	}
}

// 只支持 标签、.类 和 标签.类，用逗号分隔，足够用于文字处理程序写出的内容。
static void add_rules(HtmlReader *reader, const char *css, size_t length) {
	const char *end = css + length;
	while (css < end) {
		const char *open = css;
		while (open < end && *open != '{') open++;
		if (open == end) return;
		const char *body = open + 1, *close = body;
		for (int depth = 1; close < end; close++) {
			depth += *close == '{' ? 1 : *close == '}' ? -1 : 0;
			if (!depth) break;
		}
		for (const char *p = css; p < open;) {
			while (p < open && (is_space(*p) || *p == ',')) p++;
			if (open - p > 4 && SDL_strncmp(p, "<!--", 4) == 0) {
				p += 4;
				continue;
			}
			if (open - p > 2 && p[0] == '/' && p[1] == '*') {
				while (p + 1 < open && !(p[0] == '*' && p[1] == '/')) p++;
				p += 2;
				continue;
			}
			const char *start = p;
			while (p < open && *p != ',') p++;
			size_t size = (size_t)(p - start);
			while (size && is_space(start[size - 1])) size--;
			if (!size || *start == '@' || reader->rule_count == RULE_LIMIT) continue;
			CssRule rule = {.body = body, .length = (size_t)(close - body)};
			const char *dot = memchr(start, '.', size);
			const size_t tag_length = dot ? (size_t)(dot - start) : size;
			bool simple = true;
			for (size_t i = 0; i < size; i++) simple &= (Uint8)start[i] >= 0x80 || SDL_isalnum((Uint8)start[i]) || start[i] == '-' || start[i] == '_' || start + i == dot;
			if (!simple || tag_length >= sizeof rule.tag || (dot && size - tag_length - 1 >= sizeof rule.class)) continue;
			SDL_memcpy(rule.tag, start, tag_length);
			if (dot) SDL_memcpy(rule.class, dot + 1, size - tag_length - 1);
			CssRule *rules = SDL_realloc(reader->rules, (size_t)(reader->rule_count + 1) * sizeof *rules);
			if (!rules) return;
			reader->rules = rules;
			rules[reader->rule_count++] = rule;
		}
		css = close + 1;
	}
}

// MARK: ---标签---
// [p, end) 为标签名之后的部分。返回属性的值，没有时返回 NULL，用 SDL_free 释放。
static char *copy_attribute(const char *p, const char *end, const char *wanted) {
	while (p < end) {
		while (p < end && (is_space(*p) || *p == '/')) p++;
		const char *name = p;
		while (p < end && *p != '=' && !is_space(*p) && *p != '/') p++;
		const size_t name_length = (size_t)(p - name);
		if (!name_length && p < end && *p != '=') p++;
		while (p < end && is_space(*p)) p++;
		const char *value = p;
		size_t length = 0;
		if (p < end && *p == '=') {
			for (p++; p < end && is_space(*p);) p++;
			const char quote = p < end && (*p == '"' || *p == '\'') ? *p++ : 0;
			value = p;
			while (p < end && (quote ? *p != quote : !is_space(*p))) p++;
			length = (size_t)(p - value);
			if (quote && p < end) p++;
		}
		if (name_length && equals(name, name_length, wanted)) return decode(value, length);
	}
	return NULL;
}

static bool is_any(const char *name, const char *const *names) {
	for (; *names; names++) if (SDL_strcmp(name, *names) == 0) return true;
	return false;
}

static const char *const block_names[] = {
	"p", "div", "h1", "h2", "h3", "h4", "h5", "h6", "ul", "ol", "li", "blockquote", "pre", "section", "article", "header", "footer", "main", "nav", "aside", "address", "figure", "figcaption", "dl", "dt", "dd",
	"form", "fieldset", "center", "details", "summary", "hr", "table", "tr", "body", "html", NULL
};
static const char *const void_names[] = {"br", "img", "hr", "meta", "link", "input", "col", "wbr", "base", "source", "area", "embed", "param", "track", NULL};
static const char *const hidden_names[] = {"script", "style", "head", "title", "template", "noscript", "textarea", "select", "svg", "math", "object", "iframe", "button", NULL};

static HtmlElement *get_top(HtmlReader *reader) {
	return &reader->stack[reader->depth];
}

// 段落的样式由最里面的元素决定，列表的级别为外面有几层。
static void update_paragraph(HtmlReader *reader) {
	const HtmlStyle *style = &get_top(reader)->style;
	ParagraphStyle *paragraph = &reader->importer.paragraph;
	*paragraph = (ParagraphStyle){.alignment = style->alignment};
	int level = -1, item = 0;
	float left = 0;
	for (int i = 1; i <= reader->depth; i++) {
		const HtmlElement *element = &reader->stack[i];
		level += element->is_list;
		if (SDL_strcmp(element->name, "li") == 0) item = i;
		if (!element->is_list && item != i) left += element->style.margin_left;
	}
	HtmlElement *list = NULL;
	for (int i = item; i > 0 && !list; i--) if (reader->stack[i].is_list) list = &reader->stack[i];
	if (item && level >= 0) {
		const TextListMarker marker = reader->stack[item].style.marker;
		if (reader->stack[item].has_marker && marker) {
			paragraph->list_marker = marker;
			paragraph->list_level = level;
			paragraph->list_start = list ? list->list_start : 0;
			reader->stack[item].has_marker = false;
		} else { // 同一项的后面几段
			paragraph->indent = paragraph->first_line_indent = 36.0f * (float)(level + 1);
		}
		return;
	}
	paragraph->indent = SDL_max(left, 0);
	paragraph->first_line_indent = SDL_max(left + style->text_indent, 0);
}

static void finish_block(HtmlReader *reader) {
	reader->pending_space = false;
	if (text_importer_is_empty(&reader->importer)) return;
	text_importer_end_paragraph(&reader->importer, get_top(reader)->style.text);
}

// 开始写出一段的内容之前，确定它的样式和上面的边距。
static void begin_content(HtmlReader *reader) {
	if (!text_importer_is_empty(&reader->importer)) return;
	update_paragraph(reader);
	float top = 0, bottom = 0;
	for (int i = reader->depth; i > 0; i--) { // 最近的段落
		const HtmlElement *element = &reader->stack[i];
		if (!is_any(element->name, block_names) || SDL_strcmp(element->name, "li") == 0) continue;
		top = element->style.margin_top;
		bottom = element->style.margin_bottom;
		break;
	}
	const bool first = attributed_text_get_length(reader->importer.target) == 0;
	reader->importer.paragraph.spacing_before = first ? 0 : SDL_max(top - reader->previous_margin, 0);
	reader->importer.paragraph.spacing = SDL_max(bottom, 0);
	reader->previous_margin = SDL_max(bottom, 0);
}

static TextStyle get_text_style(HtmlReader *reader) {
	TextStyle style = get_top(reader)->style.text;
	// 很浅的文字来自深色的网页，没有背景时看不清，不保留颜色。
	if (style.attributes & TEXT_COLOR && !(style.attributes & TEXT_BACKGROUND) && style.color.r > 0xD0 && style.color.g > 0xD0 && style.color.b > 0xD0) style.attributes &= ~(Uint32)TEXT_COLOR;
	return style;
}

// 正在读取的一层表格，不在表格中或者太深时返回 NULL。
static HtmlTable *get_table(HtmlReader *reader) {
	return reader->table_depth && reader->table_depth <= TEXT_TABLE_DEPTH_LIMIT ? &reader->tables[reader->table_depth - 1] : NULL;
}

// 在表格的标签之间，不在格子里。
static bool is_between_cells(const HtmlReader *reader) {
	for (int i = reader->depth; i > 0; i--) {
		const char *name = reader->stack[i].name;
		if (SDL_strcmp(name, "td") == 0 || SDL_strcmp(name, "th") == 0 || SDL_strcmp(name, "caption") == 0) return false;
		if (SDL_strcmp(name, "table") == 0) return true;
	}
	return false;
}

static void add_text(HtmlReader *reader, const char *string, size_t length) {
	HtmlElement *top = get_top(reader);
	if (top->style.hidden) return;
	char *text = decode(string, length);
	if (!text) return;
	if (is_between_cells(reader)) { // 只有空白
		SDL_free(text);
		return;
	}
	const TextStyle style = get_text_style(reader);
	for (char *p = text; top->style.converts_space && *p;) {
		if (p[0] == '\xC2' && p[1] == '\xA0') {
			*p = ' ';
			SDL_memmove(p + 1, p + 2, SDL_strlen(p + 2) + 1);
		}
		p++;
	}
	if (top->style.keeps_space) {
		for (char *p = text; *p;) {
			if (*p == '\r') {
				p++;
				continue;
			}
			const size_t line = strcspn(p, "\r\n");
			if (line) {
				begin_content(reader);
				text_importer_add(&reader->importer, p, line, style);
			} else {
				if (text_importer_is_empty(&reader->importer)) begin_content(reader);
				text_importer_end_paragraph(&reader->importer, get_top(reader)->style.text);
				p++;
			}
			p += line;
		}
		SDL_free(text);
		return;
	}
	char *out = text; // 连续的空白合并为一个空格，段落的开头和结尾没有空格
	for (const char *p = text; *p; p++) {
		if (is_space(*p)) {
			if (!reader->pending_space) reader->space_style = style;
			reader->pending_space = true;
			continue;
		}
		if (reader->pending_space) {
			if (out > text) *out++ = ' ';
			else if (!text_importer_is_empty(&reader->importer)) text_importer_add(&reader->importer, " ", 1, reader->space_style);
			reader->pending_space = false;
		}
		*out++ = *p;
	}
	if (out > text) {
		begin_content(reader);
		text_importer_add(&reader->importer, text, (size_t)(out - text), style);
	}
	SDL_free(text);
}

static size_t decode_base64(const char *string, Uint8 *out) {
	size_t length = 0;
	Uint32 value = 0;
	int bits = 0;
	for (; *string && *string != '='; string++) {
		const char c = *string;
		const int digit = c >= 'A' && c <= 'Z' ? c - 'A' : c >= 'a' && c <= 'z' ? c - 'a' + 26 : c >= '0' && c <= '9' ? c - '0' + 52 : c == '+' || c == '-' ? 62 : c == '/' || c == '_' ? 63 : -1;
		if (digit < 0) continue;
		value = value << 6 | (Uint32)digit;
		bits += 6;
		if (bits < 8) continue;
		bits -= 8;
		out[length++] = (Uint8)(value >> bits);
	}
	return length;
}

// 只有包含在内容中的图片，其他的显示替代文字。
static void add_image(HtmlReader *reader, const char *p, const char *end) {
	char *source = copy_attribute(p, end, "src"), *alternative = copy_attribute(p, end, "alt"), *width = copy_attribute(p, end, "width"), *height = copy_attribute(p, end, "height");
	char *data = source && SDL_strncasecmp(source, "data:", 5) == 0 ? SDL_strstr(source, ";base64,") : NULL;
	const size_t before = attributed_text_get_length(reader->importer.target);
	if (data) {
		Uint8 *bytes = SDL_malloc(SDL_strlen(data));
		const size_t size = bytes ? decode_base64(data + 8, bytes) : 0;
		begin_content(reader);
		text_importer_add_image(&reader->importer, bytes, size, width ? (float)SDL_atof(width) : 0, height ? (float)SDL_atof(height) : 0, get_text_style(reader));
		SDL_free(bytes);
	}
	if (attributed_text_get_length(reader->importer.target) == before && alternative && *alternative) {
		begin_content(reader);
		text_importer_add(&reader->importer, alternative, SDL_strlen(alternative), get_text_style(reader));
	}
	SDL_free(source);
	SDL_free(alternative);
	SDL_free(width);
	SDL_free(height);
}

// MARK: ---表格---
static int read_number(const char *p, const char *end, const char *name, int fallback, int limit) {
	char *value = copy_attribute(p, end, name);
	const int number = value ? SDL_atoi(value) : fallback;
	SDL_free(value);
	return SDL_clamp(number, 1, limit);
}

static void begin_table(HtmlReader *reader, const char *p, const char *end) {
	finish_block(reader);
	if (++reader->table_depth > TEXT_TABLE_DEPTH_LIMIT) return;
	char *border = copy_attribute(p, end, "border"), *padding = copy_attribute(p, end, "cellpadding");
	text_importer_begin_table(&reader->importer);
	*get_table(reader) = (HtmlTable){
		.row = -1, .has_border = (border && SDL_atoi(border) > 0) || get_top(reader)->style.has_border, .padding = padding ? SDL_clamp((float)SDL_atof(padding), 0, 40) : 4
	};
	SDL_free(border);
	SDL_free(padding);
}

static void begin_row(HtmlReader *reader) {
	HtmlTable *table = get_table(reader);
	if (!table) return;
	text_importer_end_cell(&reader->importer);
	if (table->row >= 0) for (int i = 0; i < TEXT_TABLE_COLUMN_LIMIT; i++) table->covered[i] -= table->covered[i] > 0;
	table->row++;
	table->column = 0;
}

static void begin_cell(HtmlReader *reader, const char *p, const char *end) {
	HtmlTable *table = get_table(reader);
	if (!table) return;
	if (table->row < 0) begin_row(reader);
	text_importer_end_cell(&reader->importer);
	while (table->column < TEXT_TABLE_COLUMN_LIMIT && table->covered[table->column]) table->column++;
	if (table->column >= TEXT_TABLE_COLUMN_LIMIT) return;
	const int column_span = read_number(p, end, "colspan", 1, TEXT_TABLE_COLUMN_LIMIT - table->column), row_span = read_number(p, end, "rowspan", 1, TEXT_TABLE_SPAN_LIMIT);
	HtmlStyle *style = &get_top(reader)->style;
	const bool has_border = style->has_border || table->has_border;
	const TextTableCellStyle plain = text_table_default_style();
	const TextTableCellStyle cell = {
		.background = style->block_background, .border_color = style->border_color.a ? style->border_color : plain.border_color, .padding = table->padding > 0 ? table->padding : 4,
		.border_width = has_border ? (style->border_width > 0 ? style->border_width : 1) : 0, .alignment = style->vertical
	};
	style->text.attributes &= ~(Uint32)TEXT_BACKGROUND; // 由格子显示
	if (!table->row && column_span == 1) table->widths[table->column] = style->width;
	text_importer_begin_cell(&reader->importer, table->row, table->column, row_span, column_span, cell);
	for (int i = 0; i < column_span; i++) table->covered[table->column + i] = row_span;
	table->column += column_span;
	table->column_count = SDL_max(table->column_count, table->column);
	reader->previous_margin = 0;
	reader->pending_space = false;
}

static void end_table(HtmlReader *reader) {
	HtmlTable *table = get_table(reader);
	if (reader->table_depth) reader->table_depth--;
	if (!table) return;
	float total = 0;
	bool known = table->column_count > 0;
	for (int i = 0; i < table->column_count; i++) total += table->widths[i], known &= table->widths[i] > 0;
	for (int i = 0; known && i < table->column_count; i++) table->widths[i] /= total;
	reader->pending_space = false;
	text_importer_end_table(&reader->importer, known ? table->widths : NULL, table->column_count);
	reader->previous_margin = 0;
}

// 可以有段落的地方，不在表格的标签之间。
static bool accepts_blocks(HtmlReader *reader) {
	return !get_table(reader) || text_importer_has_open_cell(&reader->importer);
}

static const char *keep_string(HtmlReader *reader, const char *string) {
	char **strings = SDL_realloc(reader->strings, (size_t)(reader->string_count + 1) * sizeof *strings);
	if (!strings) return "";
	reader->strings = strings;
	strings[reader->string_count] = SDL_strdup(string);
	return strings[reader->string_count] ? strings[reader->string_count++] : "";
}

// MARK: ---元素---
// 与浏览器默认的样式相同。
static void apply_defaults(HtmlElement *element) {
	const char *name = element->name;
	TextStyle *text = &element->style.text;
	const float size = get_size(text);
	static const char *const bold[] = {"b", "strong", "th", "h1", "h2", "h3", "h4", "h5", "h6", "dt", NULL}, *const italic[] = {"i", "em", "cite", "dfn", "var", "address", NULL};
	static const char *const mono[] = {"code", "tt", "kbd", "samp", "pre", NULL}, *const underlined[] = {"u", "ins", NULL}, *const struck[] = {"s", "strike", "del", NULL};
	static const float heads[] = {2, 1.5f, 1.17f, 1, 0.83f, 0.67f};
	if (is_any(name, bold)) text->attributes |= TEXT_WEIGHT, text->weight = FONT_WEIGHT_BOLD;
	if (is_any(name, italic)) text->attributes |= TEXT_ITALIC, text->italic = true;
	if (is_any(name, mono)) text->attributes |= TEXT_MONOSPACED, text->monospaced = true;
	if (is_any(name, underlined)) set_lines(text, "underline");
	if (is_any(name, struck)) set_lines(text, "line-through");
	if (name[0] == 'h' && name[1] >= '1' && name[1] <= '6' && !name[2]) {
		set_size(text, size * heads[name[1] - '1']);
		element->style.margin_top = element->style.margin_bottom = get_size(text) * 0.67f;
	}
	if (SDL_strcmp(name, "p") == 0 || SDL_strcmp(name, "blockquote") == 0) element->style.margin_top = element->style.margin_bottom = size;
	if (SDL_strcmp(name, "blockquote") == 0 || SDL_strcmp(name, "dd") == 0) element->style.margin_left = 40;
	if (SDL_strcmp(name, "pre") == 0) element->style.keeps_space = true;
	if (SDL_strcmp(name, "center") == 0 || SDL_strcmp(name, "th") == 0) element->style.alignment = TEXT_ALIGN_CENTER;
	if (SDL_strcmp(name, "td") == 0 || SDL_strcmp(name, "th") == 0) element->style.vertical = TEXT_VERTICAL_MIDDLE;
	if (SDL_strcmp(name, "small") == 0) set_size(text, size * 0.83f);
	if (SDL_strcmp(name, "big") == 0) set_size(text, size * 1.2f);
	if (SDL_strcmp(name, "mark") == 0) set_background(&element->style, (SDL_Color){255, 255, 0, 255});
	if (SDL_strcmp(name, "sup") == 0 || SDL_strcmp(name, "sub") == 0) {
		text->attributes |= TEXT_BASELINE_OFFSET;
		text->baseline_offset = name[2] == 'p' ? size * 0.35f : size * -0.15f;
		set_size(text, size * 0.75f);
	}
	element->is_ordered = SDL_strcmp(name, "ol") == 0;
	element->is_list = element->is_ordered || SDL_strcmp(name, "ul") == 0;
	element->has_marker = SDL_strcmp(name, "li") == 0;
}

static void apply_rules(const HtmlReader *reader, HtmlElement *element, const char *class, float parent_size) {
	for (int i = 0; i < reader->rule_count; i++) {
		const CssRule *rule = &reader->rules[i];
		if (*rule->tag && SDL_strcasecmp(rule->tag, element->name) != 0) continue;
		bool matches = !*rule->class;
		for (const char *p = class; p && *p && !matches;) { // 一个元素可以有几个类
			while (is_space(*p)) p++;
			const size_t length = strcspn(p, " \t\n\r");
			matches = length && SDL_strlen(rule->class) == length && SDL_strncmp(p, rule->class, length) == 0;
			p += length;
		}
		if (matches) apply_css(&element->style, rule->body, rule->length, parent_size);
	}
}

static void end_element(HtmlReader *reader, const char *name) {
	int index = reader->depth;
	while (index > 0 && SDL_strcmp(reader->stack[index].name, name) != 0) {
		// 里面没有结束的标签不能越过格子。
		if (SDL_strcmp(reader->stack[index].name, "table") == 0) return;
		index--;
	}
	if (!index) return;
	const bool is_cell = SDL_strcmp(name, "td") == 0 || SDL_strcmp(name, "th") == 0;
	const bool in_table = get_table(reader);
	if (is_any(name, block_names) && !(in_table && (SDL_strcmp(name, "table") == 0 || SDL_strcmp(name, "tr") == 0))) finish_block(reader);
	else if (is_cell && reader->table_depth && !in_table) add_text(reader, " ", 1);
	if (is_cell && in_table) text_importer_end_cell(&reader->importer);
	if (SDL_strcmp(name, "table") == 0) end_table(reader);
	reader->depth = index - 1;
	if (is_cell && in_table) reader->pending_space = false;
}

static void begin_element(HtmlReader *reader, const char *name, const char *p, const char *end) {
	// 省略了结束标签时，由下一个同样的标签结束。
	if (SDL_strcmp(name, "li") == 0) {
		for (int i = reader->depth; i > 0 && !reader->stack[i].is_list; i--) {
			if (SDL_strcmp(reader->stack[i].name, "li") != 0) continue;
			end_element(reader, "li");
			break;
		}
	} else if (is_any(name, block_names) && SDL_strcmp(get_top(reader)->name, "p") == 0) {
		end_element(reader, "p");
	}
	if (SDL_strcmp(name, "td") == 0 || SDL_strcmp(name, "th") == 0 || SDL_strcmp(name, "tr") == 0) {
		for (int i = reader->depth; i > 0 && SDL_strcmp(reader->stack[i].name, "table") != 0; i--) {
			if (SDL_strcmp(reader->stack[i].name, "td") != 0 && SDL_strcmp(reader->stack[i].name, "th") != 0) continue;
			end_element(reader, reader->stack[i].name);
			break;
		}
		if (SDL_strcmp(name, "tr") == 0 && SDL_strcmp(get_top(reader)->name, "tr") == 0) end_element(reader, "tr");
	}
	if (is_any(name, block_names) && accepts_blocks(reader)) finish_block(reader);
	if (SDL_strcmp(name, "br") == 0) {
		char *class = copy_attribute(p, end, "class");
		const bool ignored = class && SDL_strcmp(class, "Apple-interchange-newline") == 0; // Chrome 加在最后，不是内容
		SDL_free(class);
		if (ignored || get_top(reader)->style.hidden) return;
		begin_content(reader);
		text_importer_end_paragraph(&reader->importer, get_top(reader)->style.text);
		reader->pending_space = false;
		return;
	}
	if (SDL_strcmp(name, "img") == 0) {
		if (!get_top(reader)->style.hidden) add_image(reader, p, end);
		return;
	}
	if (is_any(name, void_names)) return;
	if (reader->depth + 1 == DEPTH_LIMIT) {
		reader->ignored_depth++;
		return;
	}
	const HtmlStyle *parent = &get_top(reader)->style;
	const float parent_size = parent->text.attributes & TEXT_SIZE ? parent->text.size : WEB_SIZE;
	HtmlElement element = {.style = {.text = parent->text, .alignment = parent->alignment, .keeps_space = parent->keeps_space, .converts_space = parent->converts_space, .hidden = parent->hidden, .marker = parent->marker}};
	SDL_strlcpy(element.name, name, sizeof element.name);
	element.style.hidden |= is_any(name, hidden_names);
	apply_defaults(&element);
	if (element.is_list) {
		static const TextListMarker markers[] = {TEXT_LIST_DISC, TEXT_LIST_CIRCLE, TEXT_LIST_SQUARE};
		int level = 0;
		for (int i = 1; i <= reader->depth; i++) level += reader->stack[i].is_list;
		element.style.marker = element.is_ordered ? TEXT_LIST_DECIMAL : markers[SDL_min(level, 2)];
		char *start = copy_attribute(p, end, "start"), *type = copy_attribute(p, end, "type");
		if (start) element.list_start = SDL_max(SDL_atoi(start), 0);
		if (type) element.style.marker = parse_marker(type, element.style.marker);
		SDL_free(start);
		SDL_free(type);
	}
	static const struct { const char *name, *property; } attributes[] = {{"align", "text-align"}, {"valign", "vertical-align"}, {"bgcolor", "background-color"}, {"color", "color"}, {"width", "width"}, {"face", "font-family"}};
	for (size_t i = 0; i < SDL_arraysize(attributes); i++) {
		char *value = copy_attribute(p, end, attributes[i].name);
		if (value) apply_declaration(&element.style, attributes[i].property, SDL_strlen(attributes[i].property), value, parent_size);
		SDL_free(value);
	}
	char *class = copy_attribute(p, end, "class"), *css = copy_attribute(p, end, "style"), *link = SDL_strcmp(name, "a") == 0 ? copy_attribute(p, end, "href") : NULL;
	apply_rules(reader, &element, class, parent_size);
	if (class && SDL_strstr(class, "Apple-converted-space")) element.style.converts_space = element.style.keeps_space = true;
	if (css) apply_css(&element.style, css, SDL_strlen(css), parent_size);
	if (link && *link && *link != '#' && SDL_strncasecmp(link, "javascript:", 11) != 0) { // 颜色和下划线使用链接默认的
		element.style.text.attributes = (element.style.text.attributes | TEXT_LINK) & ~(Uint32)(TEXT_COLOR | TEXT_UNDERLINE);
		element.style.text.link = link;
	}
	if (SDL_strcmp(name, "table") == 0) element.style.alignment = TEXT_ALIGN_NATURAL; // 表格不继承外面的对齐
	reader->stack[++reader->depth] = element;
	// 样式中的地址只在复制之前有效，放进 importer 的文字中保存一份。
	if (element.style.text.attributes & TEXT_LINK && link) get_top(reader)->style.text.link = keep_string(reader, link);
	if (SDL_strcmp(name, "table") == 0) begin_table(reader, p, end);
	else if (SDL_strcmp(name, "tr") == 0) begin_row(reader);
	else if (SDL_strcmp(name, "td") == 0 || SDL_strcmp(name, "th") == 0) begin_cell(reader, p, end);
	SDL_free(class);
	SDL_free(css);
	SDL_free(link);
}

static void free_reader(HtmlReader *reader) {
	for (int i = 0; i < reader->string_count; i++) SDL_free(reader->strings[i]);
	SDL_free(reader->strings);
	SDL_free(reader->rules);
	SDL_free(reader);
}

// 从标签名之后找到 >，属性的引号中可以有 >。
static const char *find_tag_end(const char *p, const char *end) {
	char quote = 0;
	for (; p < end; p++) {
		if (quote) quote = *p == quote ? 0 : quote;
		else if (*p == '"' || *p == '\'') quote = *p;
		else if (*p == '>') return p;
	}
	return end;
}

static const char *find_text(const char *p, const char *end, const char *wanted) {
	const size_t length = SDL_strlen(wanted);
	for (; p + length <= end; p++) if (SDL_strncasecmp(p, wanted, length) == 0) return p;
	return end;
}

AttributedText *attributed_text_create_html(const char *html, size_t length) {
	HtmlReader *reader = SDL_calloc(1, sizeof *reader);
	const char *p = html, *end = html + length;
	if (!reader || !text_importer_init(&reader->importer)) {
		SDL_free(reader);
		return NULL;
	}
	reader->stack[0].style.marker = TEXT_LIST_DISC;
	while (p < end) {
		const bool closes = end - p > 2 && p[0] == '<' && p[1] == '/';
		const char *name_start = p + (closes ? 2 : 1);
		if (*p != '<' || name_start >= end || (!SDL_isalpha((Uint8)*name_start) && *name_start != '!' && *name_start != '?')) {
			const char *stop = memchr(p + 1, '<', (size_t)(end - p - 1));
			add_text(reader, p, (size_t)((stop ? stop : end) - p));
			p = stop ? stop : end;
			continue;
		}
		if (end - p > 4 && SDL_strncmp(p, "<!--", 4) == 0) {
			p = find_text(p + 4, end, "-->");
			p = SDL_min(p + 3, end);
			continue;
		}
		const char *tag_end = find_tag_end(name_start, end);
		char name[NAME_SIZE];
		size_t count = 0;
		while (name_start + count < tag_end && count + 1 < sizeof name && (SDL_isalnum((Uint8)name_start[count]) || name_start[count] == ':' || name_start[count] == '-')) count++;
		for (size_t i = 0; i < count; i++) name[i] = (char)SDL_tolower((Uint8)name_start[i]);
		name[count] = 0;
		p = SDL_min(tag_end + 1, end);
		if (!count) continue; // <!DOCTYPE>、<?xml?>
		if (closes) {
			if (reader->ignored_depth) reader->ignored_depth--;
			else if (SDL_strcmp(name, "br") != 0) end_element(reader, name);
			continue;
		}
		if (SDL_strcmp(name, "style") == 0 || SDL_strcmp(name, "script") == 0) { // 里面不是标签
			char closing[NAME_SIZE + 2];
			SDL_snprintf(closing, sizeof closing, "</%s", name);
			const char *stop = find_text(p, end, closing);
			if (name[1] == 't') add_rules(reader, p, (size_t)(stop - p));
			p = stop < end ? SDL_min(find_tag_end(stop, end) + 1, end) : end;
			continue;
		}
		begin_element(reader, name, name_start + count, tag_end);
		if (tag_end > name_start && tag_end[-1] == '/' && SDL_strchr(name, ':')) end_element(reader, name); // Word 的 <o:p/>
	}
	while (reader->table_depth) end_table(reader);
	finish_block(reader);
	AttributedText *text = text_importer_finish(&reader->importer);
	free_reader(reader);
	return text;
}

// MARK: ---写出---
typedef struct HtmlWriter {
	TextBuffer buffer;
	const AttributedText *text;
	TextListMarker lists[16]; // 打开的列表
	int list_count;
	const TextTableCell *cell; // 正在写出的
} HtmlWriter;

// after_space 为前面是空格或者一段的开头，at_end 为后面是一段的末尾，这些地方的空格需要保留。
static void add_escaped(TextBuffer *buffer, const char *string, size_t length, bool after_space, bool at_end) {
	for (size_t i = 0; i < length; i++) {
		const char c = string[i];
		if (c == '&') text_buffer_print(buffer, "&amp;");
		else if (c == '<') text_buffer_print(buffer, "&lt;");
		else if (c == '>') text_buffer_print(buffer, "&gt;");
		else if (c == '"') text_buffer_print(buffer, "&quot;");
		else if (c == '\t') text_buffer_print(buffer, "<span style=\"white-space:pre\">\t</span>");
		else if (c == ' ' && (after_space || (at_end && i + 1 == length))) text_buffer_print(buffer, "&nbsp;");
		else text_buffer_add(buffer, &c, 1);
		after_space = c == ' ';
	}
}

static void print_color(TextBuffer *buffer, const char *property, SDL_Color color) {
	if (color.a == 255) text_buffer_print(buffer, "%s:#%02x%02x%02x;", property, color.r, color.g, color.b);
	else text_buffer_print(buffer, "%s:rgba(%d,%d,%d,%.3g);", property, color.r, color.g, color.b, (double)color.a / 255);
}

static void write_base64(TextBuffer *buffer, const Uint8 *data, size_t size) {
	static const char digits[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
	for (size_t i = 0; i < size; i += 3) {
		const Uint32 value = (Uint32)data[i] << 16 | (i + 1 < size ? (Uint32)data[i + 1] << 8 : 0) | (i + 2 < size ? data[i + 2] : 0);
		const char letters[4] = {digits[value >> 18], digits[value >> 12 & 63], i + 1 < size ? digits[value >> 6 & 63] : '=', i + 2 < size ? digits[value & 63] : '='};
		text_buffer_add(buffer, letters, 4);
	}
}

static void write_run(HtmlWriter *writer, const TextStyleRun *run, size_t start, size_t length) {
	TextBuffer *buffer = &writer->buffer;
	const TextStyle *style = &run->style;
	const Uint32 set = style->attributes;
	if (run->attachment.view) return;
	const bool has_link = text_style_is_link(style);
	if (has_link) {
		text_buffer_print(buffer, "<a href=\"");
		add_escaped(buffer, style->link, SDL_strlen(style->link), false, false);
		text_buffer_print(buffer, "\">");
	}
	if (run->attachment.image) {
		size_t size = 0;
		Uint8 *data = text_export_png(run->attachment.image, &size);
		if (data) {
			text_buffer_print(buffer, "<img width=\"%g\" height=\"%g\" src=\"data:image/png;base64,", (double)run->attachment.width, (double)run->attachment.height);
			write_base64(buffer, data, size);
			text_buffer_print(buffer, "\">");
		}
		SDL_free(data);
	} else {
		TextBuffer css = {0};
		if (set & TEXT_SIZE) text_buffer_print(&css, "font-size:%gpx;", (double)style->size);
		if (set & TEXT_WEIGHT) text_buffer_print(&css, "font-weight:%s;", style->weight == FONT_WEIGHT_BOLD ? "bold" : style->weight == FONT_WEIGHT_LIGHT ? "300" : "normal");
		if (set & TEXT_ITALIC) text_buffer_print(&css, "font-style:%s;", style->italic ? "italic" : "normal");
		if (set & TEXT_MONOSPACED && style->monospaced) text_buffer_print(&css, "font-family:Menlo,Consolas,monospace;");
		if (set & TEXT_COLOR) print_color(&css, "color", style->color);
		if (set & TEXT_BACKGROUND) print_color(&css, "background-color", style->background);
		const bool underlined = set & TEXT_UNDERLINE && style->underline, struck = set & TEXT_STRIKETHROUGH && style->strikethrough;
		if (underlined || struck) text_buffer_print(&css, "text-decoration:%s%s%s;", underlined ? "underline" : "", underlined && struck ? " " : "", struck ? "line-through" : "");
		if (set & TEXT_BASELINE_OFFSET && style->baseline_offset != 0) text_buffer_print(&css, "vertical-align:%s;", style->baseline_offset > 0 ? "super" : "sub");
		if (css.length) text_buffer_print(buffer, "<span style=\"%s\">", css.data);
		const char *string = attributed_text_get_string(writer->text) + start, next = string[length];
		add_escaped(buffer, string, length, !start || string[-1] == ' ' || string[-1] == '\n', !next || next == '\n');
		if (css.length) text_buffer_print(buffer, "</span>");
		SDL_free(css.data);
	}
	if (has_link) text_buffer_print(buffer, "</a>");
}

static void write_runs(HtmlWriter *writer, size_t start, size_t length) {
	int count;
	const TextStyleRun *runs = attributed_text_get_runs(writer->text, &count);
	const size_t end = start + length;
	if (!length) text_buffer_print(&writer->buffer, "<br>");
	for (int i = 0; i < count && runs[i].start < end; i++) {
		const size_t stop = i + 1 < count ? runs[i + 1].start : attributed_text_get_length(writer->text);
		if (stop > start) write_run(writer, &runs[i], SDL_max(runs[i].start, start), SDL_min(stop, end) - SDL_max(runs[i].start, start));
	}
}

static void set_lists(HtmlWriter *writer, TextListMarker marker, int level, int number) {
	static const char *const names[] = {"none", "disc", "circle", "square", "'⁃ '", "decimal", "lower-alpha", "upper-alpha", "lower-roman", "upper-roman"};
	const int count = marker ? SDL_min(level + 1, (int)SDL_arraysize(writer->lists)) : 0;
	while (writer->list_count > count || (count && writer->list_count == count && writer->lists[count - 1] != marker)) {
		text_buffer_print(&writer->buffer, writer->lists[--writer->list_count] >= TEXT_LIST_DECIMAL ? "</ol>" : "</ul>");
	}
	while (writer->list_count < count) {
		const bool last = writer->list_count + 1 == count, ordered = marker >= TEXT_LIST_DECIMAL;
		text_buffer_print(&writer->buffer, "<%s style=\"list-style-type:%s\"", ordered ? "ol" : "ul", names[marker]);
		if (last && ordered && number > 1) text_buffer_print(&writer->buffer, " start=\"%d\"", number);
		text_buffer_print(&writer->buffer, ">");
		writer->lists[writer->list_count++] = marker;
	}
}

static void open_cell(HtmlWriter *writer, const TextTableCell *cell) {
	static const char *const alignments[] = {"top", "middle", "bottom"};
	TextBuffer *buffer = &writer->buffer;
	text_buffer_print(buffer, "<td");
	if (cell->row_span > 1) text_buffer_print(buffer, " rowspan=\"%d\"", cell->row_span);
	if (cell->column_span > 1) text_buffer_print(buffer, " colspan=\"%d\"", cell->column_span);
	text_buffer_print(buffer, " style=\"padding:%gpx;vertical-align:%s;", (double)cell->style.padding, alignments[cell->style.alignment]);
	if (cell->style.border_width > 0) {
		text_buffer_print(buffer, "border:%gpx solid #%02x%02x%02x;", (double)cell->style.border_width, cell->style.border_color.r, cell->style.border_color.g, cell->style.border_color.b);
	}
	bool is_fraction;
	const float width = text_table_get_column_width(cell->table, cell->column, &is_fraction);
	if (width > 0 && cell->column_span == 1) text_buffer_print(buffer, is_fraction ? "width:%g%%;" : "width:%gpx;", (double)(is_fraction ? width * 100 : width));
	if (cell->style.background.a) print_color(buffer, "background-color", cell->style.background);
	text_buffer_print(buffer, "\">");
	writer->cell = cell;
}

// 结束不再需要的格子和表格，打开 cell 所在的每一层。
static void set_cell(HtmlWriter *writer, const TextTableCell *cell) {
	TextBuffer *buffer = &writer->buffer;
	while (writer->cell && !text_table_cell_contains(writer->cell, cell)) {
		const TextTableCell *previous = writer->cell, *next = text_table_cell_get_ancestor(cell, previous->table);
		text_buffer_print(buffer, "</td>");
		if (!next || next->row != previous->row) text_buffer_print(buffer, "</tr>");
		if (next) {
			if (next->row != previous->row) text_buffer_print(buffer, "<tr>");
			open_cell(writer, next);
			continue;
		}
		text_buffer_print(buffer, "</table>");
		writer->cell = text_table_get_container(previous->table);
	}
	while (writer->cell != cell) {
		const TextTableCell *next = cell;
		while (text_table_get_container(next->table) != writer->cell) next = text_table_get_container(next->table);
		text_buffer_print(buffer, "<table cellspacing=\"0\" style=\"border-collapse:%s;width:100%%\"><tr>", text_table_collapses_borders(next->table) ? "collapse" : "separate");
		open_cell(writer, next);
	}
}

char *attributed_text_copy_html(const AttributedText *text, size_t *length) {
	static const char *const alignments[] = {[TEXT_ALIGN_NATURAL] = NULL, [TEXT_ALIGN_LEFT] = "left", [TEXT_ALIGN_CENTER] = "center", [TEXT_ALIGN_RIGHT] = "right", [TEXT_ALIGN_JUSTIFIED] = "justify"};
	HtmlWriter writer = {.text = text};
	TextExporter exporter = {.text = text};
	ExportedParagraph paragraph;
	text_buffer_print(&writer.buffer, "<meta charset=\"utf-8\">");
	while (text_exporter_next(&exporter, &paragraph)) {
		const ParagraphStyle *style = &paragraph.style;
		const bool inline_only = !paragraph.start && paragraph.last && !style->cell && !style->list_marker; // 只有一段中的几个字
		if (style->cell != writer.cell) set_lists(&writer, TEXT_LIST_NONE, 0, 0); // 列表不能跨过格子
		set_cell(&writer, style->cell);
		set_lists(&writer, style->list_marker, style->list_level, paragraph.number);
		if (inline_only) {
			if (paragraph.length) write_runs(&writer, paragraph.start, paragraph.length);
			continue;
		}
		text_buffer_print(&writer.buffer, style->list_marker ? "<li style=\"" : "<p style=\"margin:%gpx 0 %gpx %gpx;", (double)style->spacing_before, (double)style->spacing, (double)style->indent);
		if (style->first_line_indent != style->indent && !style->list_marker) text_buffer_print(&writer.buffer, "text-indent:%gpx;", (double)(style->first_line_indent - style->indent));
		if (alignments[style->alignment]) text_buffer_print(&writer.buffer, "text-align:%s;", alignments[style->alignment]);
		text_buffer_print(&writer.buffer, "\">");
		write_runs(&writer, paragraph.start, paragraph.length);
		text_buffer_print(&writer.buffer, style->list_marker ? "</li>" : "</p>");
	}
	set_lists(&writer, TEXT_LIST_NONE, 0, 0);
	set_cell(&writer, NULL);
	return text_buffer_finish(&writer.buffer, length);
}
