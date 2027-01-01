#pragma once
#include <SDL3/SDL.h>

// 词和句子的边界，用于移动光标和选择。
typedef struct TextWord {
	bool found;
	size_t start, end;
} TextWord;

// 向后查找时为第一个在 offset 之后结束的词，向前查找时为最后一个在 offset 之前开始的词。不包括空格和标点。
TextWord text_find_word(const char *text, size_t length, size_t offset, bool backward);
// 与上面相同，单位为句子，包括后面的空格。
TextWord text_find_sentence(const char *text, size_t length, size_t offset, bool backward);
