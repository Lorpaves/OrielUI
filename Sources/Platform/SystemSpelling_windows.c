// Windows 8 开始提供的拼写检查。
#define COBJMACROS
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0602 // 有的编译器以 Windows 7 为准，头文件中没有拼写检查
#endif
#include "SystemSpellingInternal.h"
#include <windows.h>
#include <spellcheck.h>

static const GUID factory_class = {0x7AB36653, 0x1796, 0x484B, {0xBD, 0xFA, 0xE7, 0x4F, 0x1D, 0xB7, 0xC1, 0xDC}};
static const GUID factory_interface = {0x8E018A9D, 0x2415, 0x4677, {0xBF, 0x08, 0x79, 0x4E, 0xA6, 0x1F, 0x94, 0xBB}};

static WCHAR *create_wide(const char *text, size_t length) {
	const int count = MultiByteToWideChar(CP_UTF8, 0, text, (int)length, NULL, 0);
	WCHAR *wide = SDL_malloc(((size_t)count + 1) * sizeof *wide);
	if (!wide) return NULL;
	MultiByteToWideChar(CP_UTF8, 0, text, (int)length, wide, count);
	wide[count] = 0;
	return wide;
}

static char *create_utf8(const WCHAR *wide) {
	const int count = WideCharToMultiByte(CP_UTF8, 0, wide, -1, NULL, 0, NULL, NULL);
	char *text = SDL_malloc((size_t)SDL_max(count, 1));
	if (!text) return NULL;
	text[0] = 0;
	WideCharToMultiByte(CP_UTF8, 0, wide, -1, text, count, NULL, NULL);
	return text;
}

// 没有安装系统语言的词典时使用英语。中文等语言没有拼写检查，里面的英文单词仍然检查。
static ISpellChecker *create_checker(const char *language) {
	ISpellCheckerFactory *factory = NULL;
	ISpellChecker *checker = NULL;
	CoInitializeEx(NULL, COINIT_MULTITHREADED); // 主线程已经初始化为别的方式时返回失败，不影响使用
	if (FAILED(CoCreateInstance(&factory_class, NULL, CLSCTX_INPROC_SERVER, &factory_interface, (void **)&factory))) return NULL;
	WCHAR names[2][LOCALE_NAME_MAX_LENGTH] = {{0}, L"en-US"};
	if (language) MultiByteToWideChar(CP_UTF8, 0, language, -1, names[0], LOCALE_NAME_MAX_LENGTH);
	else GetUserDefaultLocaleName(names[0], LOCALE_NAME_MAX_LENGTH);
	for (int i = 0; i < 2 && !checker; i++) {
		BOOL supported = FALSE;
		if (SUCCEEDED(ISpellCheckerFactory_IsSupported(factory, names[i], &supported)) && supported) ISpellCheckerFactory_CreateSpellChecker(factory, names[i], &checker);
	}
	ISpellCheckerFactory_Release(factory);
	return checker;
}

bool system_spelling_is_available(void) {
	static int available = -1;
	if (available < 0) {
		ISpellChecker *checker = create_checker(NULL);
		available = checker != NULL;
		if (checker) ISpellChecker_Release(checker);
	}
	return available;
}

SystemSpellingRange *system_spelling_find(const char *text, size_t length, const char *language, int *count) {
	ISpellChecker *checker = create_checker(language);
	WCHAR *wide = checker ? create_wide(text, length) : NULL;
	IEnumSpellingError *errors = NULL;
	ISpellingError *error = NULL;
	SystemSpellingRange *ranges = NULL;
	ULONG at = 0; // 前面的已经换算过
	size_t bytes = 0;
	*count = 0;
	if (wide && SUCCEEDED(ISpellChecker_Check(checker, wide, &errors))) {
		while (IEnumSpellingError_Next(errors, &error) == S_OK) {
			ULONG start = 0, size = 0;
			ISpellingError_get_StartIndex(error, &start);
			ISpellingError_get_Length(error, &size);
			ISpellingError_Release(error);
			SystemSpellingRange *grown = start >= at ? SDL_realloc(ranges, (size_t)(*count + 1) * sizeof *grown) : NULL;
			if (!grown) continue;
			ranges = grown;
			bytes += (size_t)WideCharToMultiByte(CP_UTF8, 0, wide + at, (int)(start - at), NULL, 0, NULL, NULL);
			const size_t word = (size_t)WideCharToMultiByte(CP_UTF8, 0, wide + start, (int)size, NULL, 0, NULL, NULL);
			ranges[(*count)++] = (SystemSpellingRange){bytes, word, false};
			bytes += word;
			at = start + size;
		}
		IEnumSpellingError_Release(errors);
	}
	SDL_free(wide);
	if (checker) ISpellChecker_Release(checker);
	return ranges;
}

char **system_spelling_suggest(const char *word, const char *language, int *count) {
	ISpellChecker *checker = create_checker(language);
	WCHAR *wide = checker ? create_wide(word, SDL_strlen(word)) : NULL;
	IEnumString *suggestions = NULL;
	char **words = NULL;
	if (wide && SUCCEEDED(ISpellChecker_Suggest(checker, wide, &suggestions))) {
		LPOLESTR suggestion;
		while (IEnumString_Next(suggestions, 1, &suggestion, NULL) == S_OK) {
			char **grown = SDL_realloc(words, (size_t)(*count + 1) * sizeof *grown);
			if (grown) {
				words = grown;
				words[(*count)++] = create_utf8(suggestion);
			}
			CoTaskMemFree(suggestion);
		}
		IEnumString_Release(suggestions);
	}
	SDL_free(wide);
	if (checker) ISpellChecker_Release(checker);
	return words;
}

void system_spelling_learn(const char *word) {
	ISpellChecker *checker = create_checker(NULL);
	WCHAR *wide = checker ? create_wide(word, SDL_strlen(word)) : NULL;
	if (wide) ISpellChecker_Add(checker, wide);
	SDL_free(wide);
	if (checker) ISpellChecker_Release(checker);
}
