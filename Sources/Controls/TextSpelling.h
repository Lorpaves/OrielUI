#pragma once
#include "Platform/SystemSpelling.h"
#include "Text/TextContentStorage.h"

// 一边输入一边检查拼写，由 TextView 使用。只检查看得见的段落，在后台进行，停止修改 0.3 秒之后开始，连续修改时最多隔 1 秒，与 NSTextCheckingController 相同。
typedef struct TextSpelling TextSpelling;

TextSpelling *text_spelling_create(void);
void text_spelling_destroy(TextSpelling *spelling);
void text_spelling_note_edit(TextSpelling *spelling, const TextContentStorage *storage, StringRange old_range, StringRange new_range);
// 返回拼错的词是否改变。caret 为光标的位置，没有时为 SIZE_MAX，正在输入的词离开之后才标出来。
bool text_spelling_update(TextSpelling *spelling, const TextContentStorage *storage, StringRange visible, size_t caret, Uint64 now, Uint64 *next);
const StringRange *text_spelling_get_words(const TextSpelling *spelling, int *count); // 从前到后
const StringRange *text_spelling_get_grammar(const TextSpelling *spelling, int *count); // 有语法问题的，没有打开时为空
void text_spelling_set_checks_grammar(TextSpelling *spelling, bool checks_grammar);
StringRange text_spelling_get_word_at(const TextSpelling *spelling, size_t offset);   // 没有时长度为 0
char **text_spelling_copy_guesses(const TextSpelling *spelling, const char *word, const char *language, int *count); // 都用 SDL_free 释放
int text_spelling_get_document(const TextSpelling *spelling); // 忽略的词记在系统的哪一份里
void text_spelling_ignore(TextSpelling *spelling, const char *word);
void text_spelling_learn(TextSpelling *spelling, const char *word); // 所有输入框重新检查

// 代替系统的拼写检查，NULL 为恢复。测试使用，在调用 request 的线程中立即返回结果。
typedef struct TextSpellingProvider {
	bool (*request)(const char *text, size_t length, const char *language, int document, bool grammar, SystemSpellingHandler done, void *context);
	char **(*copy_guesses)(const char *word, const char *language, int document, int *count);
	void (*ignore)(const char *word, int document);
	void (*learn)(const char *word);
} TextSpellingProvider;
void text_spelling_set_provider(const TextSpellingProvider *provider);
