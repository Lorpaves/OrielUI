#pragma once
#include "TextLayout.h"

// 在文字中查找，规则与 NSTextFinder 相同：不区分全角和半角，可以不区分大小写。位置以字节为单位。
typedef enum TextMatchType {
	TEXT_MATCH_CONTAINS,
	TEXT_MATCH_STARTS_WITH, // 在一个词的开头
	TEXT_MATCH_FULL_WORD
} TextMatchType;

// 匹配符，与 NSTextFinder 的“插入匹配符”相同，可以与普通的文字混在一起。用 text_search_get_token 得到放进 pattern 的文字。
typedef enum TextSearchToken {
	TEXT_SEARCH_ANY,        // 一个或更多的任何字符，尽量短，不包括换行
	TEXT_SEARCH_WORD,       // 连续的字母、汉字、数字和下划线，以下几种尽量长
	TEXT_SEARCH_WORD_BREAK, // 词的开头或末尾，不占位置
	TEXT_SEARCH_WHITE_SPACE,
	TEXT_SEARCH_DIGITS,
	TEXT_SEARCH_TAB,
	TEXT_SEARCH_PARAGRAPH_BREAK,
	TEXT_SEARCH_LINE_BREAK,
	TEXT_SEARCH_PAGE_BREAK,
	TEXT_SEARCH_EMAIL,
	TEXT_SEARCH_URL,
	TEXT_SEARCH_PHONE,      // 北美的电话号码，与系统相同
	TEXT_SEARCH_TOKEN_COUNT
} TextSearchToken;

typedef struct TextSearchOptions {
	bool matches_case; // 区分大小写
	TextMatchType match_type;
} TextSearchOptions;

// text 中的全部位置，从前到后，互相不重叠，用 SDL_free 释放。没有时返回 NULL，*count 为 0。pattern 为空时没有结果。
StringRange *text_search_find_all(const char *text, size_t length, const char *pattern, TextSearchOptions options, int *count);
const char *text_search_get_token(TextSearchToken token);
// matched 为按 pattern 找到的一处，返回 replacement 中的匹配符换成实际文字之后的内容，用 SDL_free 释放。制表符和换行为它们自己，
// 其他的换成 pattern 中同一种匹配符对应的文字，有几个时依次对应。
char *text_search_create_replacement(const char *matched, size_t length, const char *pattern, TextSearchOptions options, const char *replacement);
// ranges 从前到后排列，第一个开头不在 offset 之前的编号，没有时为 count。
int text_search_get_index(const StringRange *ranges, int count, size_t offset);
