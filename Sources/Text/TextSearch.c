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

static bool create_pattern(SearchPattern *pattern, const char *text, bool folds_case) {
	*pattern = (SearchPattern){.letters = SDL_malloc(SDL_max(SDL_strlen(text), 1) * sizeof *pattern->letters), .folds_case = folds_case};
	for (const char *p = text; pattern->letters && *p;) pattern->letters[pattern->count++] = fold(SDL_StepUTF8(&p, NULL), folds_case);
	if (pattern->count) return true;
	SDL_free(pattern->letters);
	return false;
}

// 从 p 开始是否相同，返回有多少个字节，不同时返回 0。
static size_t match_at(const SearchPattern *pattern, const char *p, const char *end) {
	const char *start = p;
	for (int i = 0; i < pattern->count; i++) {
		size_t left = (size_t)(end - p);
		if (!left || !is_same(fold(SDL_StepUTF8(&p, &left), pattern->folds_case), pattern->letters[i], pattern->folds_case)) return 0;
	}
	size_t left = (size_t)(end - p);
	const char *next = p;
	return left && is_extending(SDL_StepUTF8(&next, &left)) ? 0 : (size_t)(p - start);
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
	for (const char *p = text; p < end;) {
		const Uint8 c = (Uint8)*p;
		// 大部分位置只需要比较第一个字节。
		const bool candidate = c >= 0x80 || (pattern.folds_case && c >= 'A' && c <= 'Z' ? c + 'a' - 'A' : c) == first;
		const size_t size = candidate ? match_at(&pattern, p, end) : 0;
		const StringRange range = {(size_t)(p - text), size};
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
