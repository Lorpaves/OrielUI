#include "TextSearch.h"
#include "TextBoundary.h"

typedef struct SearchPattern {
	Uint32 *letters; // 已经统一大小写和全半角
	int count;
	bool folds_case;
} SearchPattern;

// 半角片假名 U+FF61–U+FF9F 对应的全角字符。
static const Uint16 katakana[] = {
	0x3002, 0x300C, 0x300D, 0x3001, 0x30FB, 0x30F2, 0x30A1, 0x30A3, 0x30A5, 0x30A7, 0x30A9, 0x30E3, 0x30E5, 0x30E7, 0x30C3, 0x30FC, 0x30A2, 0x30A4, 0x30A6, 0x30A8, 0x30AA, 0x30AB, 0x30AD, 0x30AF, 0x30B1, 0x30B3, 0x30B5, 0x30B7, 0x30B9, 0x30BB, 0x30BD, 0x30BF,
	0x30C1, 0x30C4, 0x30C6, 0x30C8, 0x30CA, 0x30CB, 0x30CC, 0x30CD, 0x30CE, 0x30CF, 0x30D2, 0x30D5, 0x30D8, 0x30DB, 0x30DE, 0x30DF, 0x30E0, 0x30E1, 0x30E2, 0x30E4, 0x30E6, 0x30E8, 0x30E9, 0x30EA, 0x30EB, 0x30EC, 0x30ED, 0x30EF, 0x30F3, 0x3099, 0x309A
};

static Uint32 fold_width(Uint32 c) {
	if (c == 0x3000) return ' ';
	if (c >= 0xFF01 && c <= 0xFF5E) return c - 0xFEE0;
	if (c >= 0xFF61 && c <= 0xFF9F) return katakana[c - 0xFF61];
	return c;
}

static Uint32 fold(Uint32 c, bool folds_case) {
	c = fold_width(c);
	return folds_case && c >= 'A' && c <= 'Z' ? c + 'a' - 'A' : c;
}

// 没有大小写的文字，不需要再比较。
static bool has_case(Uint32 c) {
	return c >= 0x80 && !(c >= 0x2E80 && c <= 0xA63F) && !(c >= 0xAC00 && c <= 0xFAFF);
}

// 两边都已经统一过，只有 ASCII 以外的字母还需要比较大小写。
static bool is_same(Uint32 a, Uint32 b, bool folds_case) {
	if (a == b) return true;
	if (!folds_case || (!has_case(a) && !has_case(b))) return false;
	char left[5] = {0}, right[5] = {0};
	SDL_UCS4ToUTF8(a, left);
	SDL_UCS4ToUTF8(b, right);
	return SDL_strcasecmp(left, right) == 0;
}

// 与前一个字符合成一个字，如重音符号、浊音符号和表情的变体。
static bool is_extending(Uint32 c) {
	return (c >= 0x300 && c <= 0x36F) || c == 0x3099 || c == 0x309A || (c >= 0x20D0 && c <= 0x20FF) || (c >= 0xFE00 && c <= 0xFE0F) || c == 0x200D || (c >= 0x1F3FB && c <= 0x1F3FF);
}

// MARK: ---匹配符---
enum { TOKEN_START = 0x10FF00, STEP_LIMIT = 20000, TOTAL_LIMIT = 50000000 }; // 使用不会出现在文字中的私用字符。从一个位置开始和全部最多尝试多少次，避免很长的一行卡住

const char *text_search_get_token(TextSearchToken token) {
	static char texts[TEXT_SEARCH_TOKEN_COUNT][5];
	if (!texts[token][0]) SDL_UCS4ToUTF8(TOKEN_START + (Uint32)token, texts[token]);
	return texts[token];
}

static bool is_token(Uint32 c) {
	return c >= TOKEN_START && c < TOKEN_START + TEXT_SEARCH_TOKEN_COUNT;
}

// 与正则表达式的 \w 大致相同：ASCII 以外的都算，除了空白和标点。
static bool is_word_letter(Uint32 c) {
	if (c < 0x80) return SDL_isalnum((int)c) || c == '_';
	return !((c >= 0x80 && c <= 0xBF && c != 0xAA && c != 0xB5 && c != 0xBA) || c == 0xD7 || c == 0xF7 || (c >= 0x2000 && c <= 0x2BFF) || (c >= 0x3000 && c <= 0x3004) || (c >= 0x3008 && c <= 0x3020) || (c >= 0xFE30 && c <= 0xFE6F) ||
		(c >= 0xFF01 && c <= 0xFF0F) || (c >= 0xFF1A && c <= 0xFF20) || (c >= 0xFF3B && c <= 0xFF40) || (c >= 0xFF5B && c <= 0xFF65) || c == 0xFFFC || c >= 0x1F000);
}

static bool is_white_space(Uint32 c) {
	return (c >= 9 && c <= 13) || c == ' ' || c == 0x85 || c == 0xA0 || c == 0x1680 || (c >= 0x2000 && c <= 0x200A) || c == 0x2028 || c == 0x2029 || c == 0x202F || c == 0x205F || c == 0x3000;
}

static bool is_line_end(Uint32 c) {
	return c == '\n' || c == '\r' || c == 0x85 || c == 0x2028 || c == 0x2029;
}

static bool is_in_class(TextSearchToken token, Uint32 c) {
	return token == TEXT_SEARCH_DIGITS ? c >= '0' && c <= '9' : token == TEXT_SEARCH_WORD ? is_word_letter(c) : token == TEXT_SEARCH_WHITE_SPACE ? is_white_space(c) : token == TEXT_SEARCH_ANY && !is_line_end(c);
}

typedef struct Matcher {
	const SearchPattern *pattern;
	const char *start, *end; // 全部文字
	StringRange *captures;   // 不为 NULL 时记下每个匹配符对应的文字，全部文字就是找到的一处
	int steps, scanned;
} Matcher;

static Uint32 get_letter(const Matcher *matcher, const char *p) {
	size_t left = (size_t)(matcher->end - p);
	return left ? SDL_StepUTF8(&p, &left) : 0;
}

static const char *step(const Matcher *matcher, const char *p) {
	size_t left = (size_t)(matcher->end - p);
	SDL_StepUTF8(&p, &left);
	return p;
}

static Uint32 get_previous(const Matcher *matcher, const char *p) {
	return p > matcher->start ? SDL_StepBackUTF8(matcher->start, &p) : 0;
}

static bool is_break(const Matcher *matcher, const char *p) {
	if (matcher->captures && (p == matcher->start || p == matcher->end)) return true; // 看不到两边的文字，查找时已经判断过
	return is_word_letter(get_previous(matcher, p)) != (p < matcher->end && is_word_letter(get_letter(matcher, p)));
}

static const char *skip_letters(const char *p, const char *end, const char *others, size_t limit) {
	while (p < end && limit-- && *p && (SDL_isalnum((Uint8)*p) || SDL_strchr(others, *p)) && (Uint8)*p < 0x80) p++;
	return p;
}

static const char *match_email(const Matcher *matcher, const char *p) {
	const char *end = matcher->end, *at = is_break(matcher, p) ? skip_letters(p, end, "._%-", SIZE_MAX) : p;
	if (at == p || at == end || *at != '@') return NULL;
	const char *domain = skip_letters(at + 1, end, ".-", SIZE_MAX);
	for (const char *dot = domain - 1; dot > at + 1; dot--) { // 最后一个点之后至少两个字母
		const char *last = dot + 1;
		if (*dot != '.') continue;
		while (last < end && SDL_isalpha((Uint8)*last) && last - dot <= 63) last++;
		if (last - dot > 2 && is_break(matcher, last)) return last;
	}
	return NULL;
}

static const char *match_url(const Matcher *matcher, const char *p) {
	const char *end = matcher->end, *colon = p < end && SDL_isalpha((Uint8)*p) ? skip_letters(p + 1, end, "+.-", 120) : p;
	if (colon < p + 2 || colon + 2 >= end || *colon != ':' || !(SDL_isalnum((Uint8)colon[1]) || colon[1] == '/')) return NULL;
	const char *last = skip_letters(colon + 2, end, "$_.+!*,;/?:@&~=-%", 333);
	if (last == colon + 2) return NULL;
	return last + 1 < end && *last == '#' && SDL_isalnum((Uint8)last[1]) ? skip_letters(last + 1, end, "$_.+!*,;/?:@&~=%-", 1001) : last;
}

static const char *skip_gap(const char *p, const char *end, bool mark) {
	while (p < end && SDL_isspace((Uint8)*p)) p++;
	if (mark && p < end && (*p == '-' || *p == '.')) p = skip_gap(p + 1, end, false);
	return p;
}

// 三位数字，第一位为 2–9，不是 911 这样的。
static const char *match_area(const char *p, const char *end) {
	if (end - p < 3 || *p < '2' || *p > '9' || !SDL_isdigit((Uint8)p[1]) || !SDL_isdigit((Uint8)p[2])) return NULL;
	return p[1] == '1' && p[2] == '1' ? NULL : p + 3;
}

static const char *match_digits(const char *p, const char *end, int count) {
	for (; count; count--, p++) if (p >= end || !SDL_isdigit((Uint8)*p)) return NULL;
	return p;
}

static const char *match_phone(const Matcher *matcher, const char *start) {
	const char *end = matcher->end, *places[3] = {start, start, NULL};
	int count = 1;
	const char *p = start + (start < end && *start == '+');
	if (p < end && *p == '1') places[count++] = skip_gap(p + 1, end, true);
	// 依次试有国家代码和区号、只有区号，以及都没有的。
	for (int with_area = 1; with_area >= 0; with_area--) {
		for (int i = count - 1; i >= 0; i--) {
			p = places[i];
			if (with_area) {
				const bool closed = p < end && *p == '(';
				if (closed) p = skip_gap(p + 1, end, false);
				p = match_area(p, end);
				if (p && closed) {
					p = skip_gap(p, end, false);
					p = p < end && *p == ')' ? p + 1 : NULL;
				}
				if (!p) continue;
				p = skip_gap(p, end, true);
			} else if (i) {
				continue; // 国家代码后面必须有区号
			}
			p = match_area(p, end);
			p = p ? match_digits(skip_gap(p, end, true), end, 4) : NULL;
			if (p) return p;
		}
	}
	return NULL;
}

static bool create_pattern(SearchPattern *pattern, const char *text, bool folds_case) {
	*pattern = (SearchPattern){.letters = SDL_malloc(SDL_max(SDL_strlen(text), 1) * sizeof *pattern->letters), .folds_case = folds_case};
	for (const char *p = text; pattern->letters && *p;) pattern->letters[pattern->count++] = fold(SDL_StepUTF8(&p, NULL), folds_case);
	if (pattern->count) return true;
	SDL_free(pattern->letters);
	return false;
}

static const char *match_from(Matcher *matcher, int index, const char *p);

static const char *finish_token(Matcher *matcher, int index, const char *from, const char *to) {
	const char *end = to ? match_from(matcher, index + 1, to) : NULL;
	if (end && matcher->captures) matcher->captures[index] = (StringRange){(size_t)(from - matcher->start), (size_t)(to - from)};
	return end;
}

static const char *match_token(Matcher *matcher, int index, const char *p) {
	const TextSearchToken token = (TextSearchToken)(matcher->pattern->letters[index] - TOKEN_START);
	const Uint32 c = get_letter(matcher, p);
	switch (token) {
		case TEXT_SEARCH_WORD_BREAK: return is_break(matcher, p) ? finish_token(matcher, index, p, p) : NULL;
		case TEXT_SEARCH_TAB: return finish_token(matcher, index, p, c == '\t' ? p + 1 : NULL);
		case TEXT_SEARCH_PAGE_BREAK: return finish_token(matcher, index, p, c == '\f' ? p + 1 : NULL);
		case TEXT_SEARCH_PARAGRAPH_BREAK: return finish_token(matcher, index, p, c == '\n' || c == '\r' || c == 0x2029 ? step(matcher, p) : NULL);
		case TEXT_SEARCH_LINE_BREAK: return finish_token(matcher, index, p, is_line_end(c) ? step(matcher, p) : NULL);
		case TEXT_SEARCH_EMAIL: return finish_token(matcher, index, p, match_email(matcher, p));
		case TEXT_SEARCH_URL: return finish_token(matcher, index, p, match_url(matcher, p));
		case TEXT_SEARCH_PHONE: return finish_token(matcher, index, p, match_phone(matcher, p));
		case TEXT_SEARCH_ANY:
			for (const char *to = p; to < matcher->end && !is_line_end(get_letter(matcher, to)) && matcher->steps++ < STEP_LIMIT;) { // 从最短的开始
				to = step(matcher, to);
				const char *end = finish_token(matcher, index, p, to);
				if (end) return end;
			}
			return NULL;
		default: break;
	}
	const char *to = p;
	while (to < matcher->end) { // 从最长的开始
		if (!is_in_class(token, get_letter(matcher, to))) break;
		to = step(matcher, to);
		matcher->scanned++;
	}
	while (to > p && matcher->steps++ < STEP_LIMIT) {
		const char *end = finish_token(matcher, index, p, to);
		if (end) return end;
		SDL_StepBackUTF8(p, &to);
	}
	return NULL;
}

// 从第 index 个字开始比较，返回末尾，不同时返回 NULL。
static const char *match_from(Matcher *matcher, int index, const char *p) {
	const SearchPattern *pattern = matcher->pattern;
	for (; index < pattern->count; index++) {
		if (is_token(pattern->letters[index])) return match_token(matcher, index, p);
		size_t left = (size_t)(matcher->end - p);
		if (!left || !is_same(fold(SDL_StepUTF8(&p, &left), pattern->folds_case), pattern->letters[index], pattern->folds_case)) return NULL;
	}
	size_t left = (size_t)(matcher->end - p);
	const char *next = p;
	return left && !is_token(pattern->letters[pattern->count - 1]) && is_extending(SDL_StepUTF8(&next, &left)) ? NULL : p;
}

// 从 p 开始是否相同，返回有多少个字节，不同时返回 0。
static size_t match_at(const SearchPattern *pattern, const char *text, const char *p, const char *end, int *steps) {
	Matcher matcher = {.pattern = pattern, .start = text, .end = end};
	const char *last = match_from(&matcher, 0, p);
	*steps = matcher.steps + matcher.scanned;
	return last ? (size_t)(last - p) : 0;
}

static bool append(char **text, size_t *length, const char *added, size_t count) {
	char *grown = SDL_realloc(*text, *length + count + 1);
	if (!grown) return false;
	SDL_memcpy(grown + *length, added, count);
	*text = grown;
	*length += count;
	grown[*length] = 0;
	return true;
}

char *text_search_create_replacement(const char *matched, size_t length, const char *string, TextSearchOptions options, const char *replacement) {
	SearchPattern pattern;
	if (!create_pattern(&pattern, string, !options.matches_case)) return SDL_strdup(replacement);
	StringRange *captures = SDL_calloc((size_t)pattern.count, sizeof *captures);
	Matcher matcher = {.pattern = &pattern, .start = matched, .end = matched + length, .captures = captures};
	if (captures) match_from(&matcher, 0, matched);
	char *result = NULL;
	size_t size = 0;
	int used[TEXT_SEARCH_TOKEN_COUNT] = {0}; // 每一种已经用到第几个
	bool ok = captures && append(&result, &size, "", 0);
	for (const char *p = replacement; ok && *p;) {
		const char *start = p;
		const Uint32 c = SDL_StepUTF8(&p, NULL);
		if (!is_token(c)) {
			ok = append(&result, &size, start, (size_t)(p - start));
			continue;
		}
		const TextSearchToken token = (TextSearchToken)(c - TOKEN_START);
		const char *plain = token == TEXT_SEARCH_TAB ? "\t" : token == TEXT_SEARCH_PARAGRAPH_BREAK || token == TEXT_SEARCH_LINE_BREAK ? "\n" : token == TEXT_SEARCH_PAGE_BREAK ? "\f" : NULL;
		if (plain) {
			ok = append(&result, &size, plain, 1);
			continue;
		}
		int index = 0, skipped = used[token]++;
		while (index < pattern.count && (pattern.letters[index] != c || skipped--)) index++;
		if (index < pattern.count) ok = append(&result, &size, matched + captures[index].start, captures[index].length);
	}
	SDL_free(captures);
	SDL_free(pattern.letters);
	if (ok) return result;
	SDL_free(result);
	return NULL;
}

// 只在所在的一段中分词。
static bool is_word_edge(const char *text, size_t length, size_t offset, bool at_end) {
	size_t start = offset, end = offset;
	while (start && text[start - 1] != '\n') start--;
	while (end < length && text[end] != '\n') end++;
	const TextWord word = text_find_word(text + start, end - start, offset - start, at_end);
	return word.found && (at_end ? word.end : word.start) == offset - start;
}

static bool fits(const char *text, size_t length, StringRange range, TextMatchType type) {
	if (type == TEXT_MATCH_CONTAINS) return true;
	return is_word_edge(text, length, range.start, false) && (type == TEXT_MATCH_STARTS_WITH || is_word_edge(text, length, range.start + range.length, true));
}

StringRange *text_search_find_all(const char *text, size_t length, const char *string, TextSearchOptions options, int *count) {
	SearchPattern pattern;
	StringRange *ranges = NULL;
	int capacity = 0;
	*count = 0;
	if (!create_pattern(&pattern, string, !options.matches_case)) return NULL;
	const Uint32 first = pattern.letters[0];
	const char *const end = text + length;
	int total = 0;
	for (const char *p = text; p < end && total < TOTAL_LIMIT;) {
		const Uint8 c = (Uint8)*p;
		// 大部分位置只需要比较第一个字节。
		const bool candidate = c >= 0x80 || is_token(first) || (pattern.folds_case && c >= 'A' && c <= 'Z' ? c + 'a' - 'A' : c) == first;
		int steps = 0;
		const size_t size = candidate ? match_at(&pattern, text, p, end, &steps) : 0;
		total += steps;
		const StringRange range = {(size_t)(p - text), size};
		if (!size && steps) { // 以一串字开头时，从这一串后面的位置开始也不会有。“任何字符”只看了前面的一部分
			const TextSearchToken token = is_token(first) ? (TextSearchToken)(first - TOKEN_START) : TEXT_SEARCH_TOKEN_COUNT;
			const int limit = token == TEXT_SEARCH_ANY ? STEP_LIMIT : SDL_MAX_SINT32;
			const char *next = p;
			for (int i = 0; i < limit && next < end; i++) {
				const char *letter = next;
				size_t left = (size_t)(end - next);
				if (!is_in_class(token, SDL_StepUTF8(&next, &left))) {
					next = letter;
					break;
				}
			}
			if (next > p) {
				p = next;
				continue;
			}
		}
		if (!size || !fits(text, length, range, options.match_type)) {
			for (p++; p < end && ((Uint8)*p & 0xC0) == 0x80;) p++;
			continue;
		}
		if (*count == capacity) {
			capacity = SDL_max(64, capacity * 2);
			StringRange *grown = SDL_realloc(ranges, (size_t)capacity * sizeof *grown);
			if (!grown) break;
			ranges = grown;
		}
		ranges[(*count)++] = range;
		p += size;
	}
	SDL_free(pattern.letters);
	return ranges;
}

int text_search_get_index(const StringRange *ranges, int count, size_t offset) {
	int start = 0, end = count;
	while (start < end) {
		const int middle = (start + end) / 2;
		if (ranges[middle].start < offset) start = middle + 1;
		else end = middle;
	}
	return start;
}
