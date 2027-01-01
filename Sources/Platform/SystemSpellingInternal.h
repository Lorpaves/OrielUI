#pragma once
#include "SystemSpelling.h"

// 由 SystemSpelling_windows.c 和 SystemSpelling_linux.c 实现。除了 system_spelling_is_available 之外，都可能在其他线程调用。
bool system_spelling_is_available(void);
SystemSpellingRange *system_spelling_find(const char *text, size_t length, const char *language, int *count); // 用 SDL_free 释放
char **system_spelling_suggest(const char *word, const char *language, int *count);
