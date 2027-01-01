#pragma once
#include "TextLayout.h"

// 在文字中查找，规则与 NSTextFinder 相同：不区分全角和半角，可以不区分大小写。位置以字节为单位。
typedef enum TextMatchType {
	TEXT_MATCH_CONTAINS,
	TEXT_MATCH_STARTS_WITH, // 在一个词的开头
	TEXT_MATCH_FULL_WORD
} TextMatchType;

typedef struct TextSearchOptions {
	bool matches_case; // 区分大小写
	TextMatchType match_type;
} TextSearchOptions;

// text 中的全部位置，从前到后，互相不重叠，用 SDL_free 释放。没有时返回 NULL，*count 为 0。pattern 为空时没有结果。
StringRange *text_search_find_all(const char *text, size_t length, const char *pattern, TextSearchOptions options, int *count);
// ranges 从前到后排列，第一个开头不在 offset 之前的编号，没有时为 count。
int text_search_get_index(const StringRange *ranges, int count, size_t offset);
