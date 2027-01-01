#pragma once
#include <SDL3/SDL.h>

// 系统的拼写检查：macOS 为 NSSpellChecker，Windows 为 ISpellChecker，Linux 使用安装的 Enchant，没有时不检查。由 TextSpelling.c 使用。
// language 为 BCP 47 的语言，如 "en-GB"，NULL 为自动判断。位置以字节为单位。
typedef struct SystemSpellingRange {
	size_t start, length;
	bool is_grammar; // 语法问题，否则为拼写
} SystemSpellingRange;

typedef void (*SystemSpellingHandler)(void *context, const SystemSpellingRange *ranges, int count);

// 忽略的词只在同一份文稿中有效，学习的词保存在系统的词典中，所有应用都有效。
int system_spelling_open_document(void);
void system_spelling_close_document(int document);
// 在后台检查，完成之后调用一次 done，可能在其他线程。返回 false 时不支持，不会调用 done。
// grammar 为真时也检查语法，只有 macOS 支持。
bool system_spelling_request(const char *text, size_t length, const char *language, int document, bool grammar, SystemSpellingHandler done, void *context);
// 从 from 开始的第一个拼错的词，到末尾之后回到开头。没有时返回 false。只有 macOS 支持，由系统的右键菜单使用。
bool system_spelling_find_next(const char *text, size_t length, size_t from, int document, SystemSpellingRange *word);
// 建议的写法，最可能的在前面。每一个和整个数组都用 SDL_free 释放，没有时返回 NULL。
char **system_spelling_copy_guesses(const char *word, const char *language, int document, int *count);
void system_spelling_ignore(const char *word, int document);
void system_spelling_learn(const char *word);
