#include "TextBoundary.h"
#include "LineBreak.h"
#include "Platform/SystemText.h"
#include "Foundation/utils.h"

typedef struct WordSearch {
	size_t offset;
	bool backward;
	TextWord word;
} WordSearch;

static void match_word(void *context, size_t start, size_t end) {
	WordSearch *search = context;
	bool matches = search->backward ? start < search->offset : end > search->offset && !search->word.found;
	if (matches) search->word = (TextWord){true, start, end};
}

static bool is_word_letter(Uint32 cp) {
	if (cp < 0x80) return SDL_isalnum((int)cp) || cp == '_';
	return cp >= 0xC0 && !is_cjk(cp) && !(cp >= 0x2000 && cp <= 0x2BFF); // 其他语言的字母，不包括标点和符号
}

TextWord text_find_word(const char *text, size_t length, size_t offset, bool backward) {
	WordSearch search = {.offset = offset, .backward = backward};
	if (system_text_find_words(text, length, TEXT_BOUNDARY_WORD, match_word, &search)) return search.word;
	// 没有系统词典时，连续的字母和数字为一个词，每个汉字单独为一个词。
	const char *p = text;
	size_t start = 0, left = length;
	bool in_word = false;
	while (left) {
		size_t at = (size_t)(p - text);
		Uint32 cp = SDL_StepUTF8(&p, &left);
		bool letter = is_word_letter(cp);
		// it's、3.14 中间的符号属于这个词。
		if (in_word && (cp == '\'' || cp == '.') && left) {
			const char *next = p;
			letter = is_word_letter(SDL_StepUTF8(&next, NULL));
		}
		if (in_word && !letter) match_word(&search, start, at);
		if (letter && !in_word) start = at;
		in_word = letter;
		if (is_cjk(cp) && line_break_get_class(cp) == BREAK_IDEOGRAPH) match_word(&search, at, (size_t)(p - text));
	}
	if (in_word) match_word(&search, start, length);
	return search.word;
}


TextWord text_find_sentence(const char *text, size_t length, size_t offset, bool backward) {
	WordSearch search = {.offset = offset, .backward = backward};
	if (system_text_find_words(text, length, TEXT_BOUNDARY_SENTENCE, match_word, &search)) return search.word;
	// 没有系统词典时，以句号、问号和感叹号结尾。
	size_t start = 0, left = length;
	bool ended = false;
	for (const char *p = text; left;) {
		const size_t at = (size_t)(p - text);
		const Uint32 cp = SDL_StepUTF8(&p, &left);
		const bool stop = cp == '.' || cp == '?' || cp == '!' || cp == 0x3002 || cp == 0xFF1F || cp == 0xFF01;
		if (ended && cp != ' ' && !stop) {
			match_word(&search, start, at);
			start = at;
			ended = false;
		}
		ended |= stop;
	}
	if (start < length) match_word(&search, start, length);
	return search.word;
}
