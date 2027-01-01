// Linux 和 Windows 上用 ICU 分词，它包含中文、日文、泰文等的词典。
// Windows 10 1703 起自带，Linux 桌面基本都已安装。运行时才加载，没有时只是不能按词典分词，不影响运行。
#include "SystemText.h"
#include "Hyphenation.h"

// 与 ICU 的 ubrk.h 和 utext.h 相同，只声明用到的部分。
typedef struct UBreakIterator UBreakIterator;
typedef struct UText UText;
enum { UBRK_WORD = 1, UBRK_LINE = 2, UBRK_SENTENCE = 3, UBRK_DONE = -1, UBRK_WORD_NONE_LIMIT = 100 };

static struct {
	bool tried;
	SDL_SharedObject *library;
	UBreakIterator *(*open)(int type, const char *locale, const Uint16 *text, Sint32 length, int *status);
	void (*set_text)(UBreakIterator *iterator, UText *text, int *status);
	Sint32 (*next)(UBreakIterator *iterator);
	Sint32 (*get_rule)(UBreakIterator *iterator);
	void (*close)(UBreakIterator *iterator);
	UText *(*open_utf8)(UText *text, const char *string, Sint64 length, int *status);
	UText *(*close_text)(UText *text);
	void (*cleanup)(void); // 释放 ICU 的全局缓存
	UBreakIterator *iterators[3]; // 依次为按行、按词、按句，创建较慢，重复使用
} icu;

// Linux 上的函数名带有版本号，如 ubrk_open_76。
static SDL_FunctionPointer load(const char *name, int version) {
	char versioned[64];
	SDL_snprintf(versioned, sizeof versioned, "%s_%d", name, version);
	SDL_FunctionPointer function = version ? SDL_LoadFunction(icu.library, versioned) : NULL;
	return function ? function : SDL_LoadFunction(icu.library, name);
}

static bool open_library(void) {
	if (icu.tried) return icu.library != NULL;
	icu.tried = true;
	int version = 0;
#ifdef SDL_PLATFORM_WINDOWS
	icu.library = SDL_LoadObject("icu.dll"); // Windows 10 1903 起
	if (!icu.library) icu.library = SDL_LoadObject("icuuc.dll");
#else
	char name[32];
	for (version = 99; version >= 50 && !icu.library; version--) {
		SDL_snprintf(name, sizeof name, "libicuuc.so.%d", version);
		icu.library = SDL_LoadObject(name);
	}
	version++;
#endif
	if (!icu.library) return false;
	*(SDL_FunctionPointer *)&icu.open = load("ubrk_open", version);
	*(SDL_FunctionPointer *)&icu.set_text = load("ubrk_setUText", version);
	*(SDL_FunctionPointer *)&icu.next = load("ubrk_next", version);
	*(SDL_FunctionPointer *)&icu.get_rule = load("ubrk_getRuleStatus", version);
	*(SDL_FunctionPointer *)&icu.close = load("ubrk_close", version);
	*(SDL_FunctionPointer *)&icu.open_utf8 = load("utext_openUTF8", version);
	*(SDL_FunctionPointer *)&icu.close_text = load("utext_close", version);
	*(SDL_FunctionPointer *)&icu.cleanup = load("u_cleanup", version);
	if (icu.open && icu.set_text && icu.next && icu.get_rule && icu.close &&
	    icu.open_utf8 && icu.close_text && icu.cleanup) return true;
	SDL_UnloadObject(icu.library);
	icu.library = NULL;
	return false;
}

static SDL_SpinLock lock; // 后台排版时，两条线程会同时使用

size_t system_text_find_hyphen(const char *word, size_t length, size_t before, const char *language) {
	return hyphenation_find(word, length, before, language);
}

void system_text_quit_icu(void) {
	hyphenation_quit();
	for (size_t i = 0; i < SDL_arraysize(icu.iterators); i++) {
		if (icu.iterators[i]) icu.close(icu.iterators[i]);
	}
	if (icu.library) {
		icu.cleanup();
		SDL_UnloadObject(icu.library);
	}
	SDL_zero(icu);
}

static bool find_words(const char *text, size_t length, TextBoundary boundary,
	void (*found)(void *context, size_t start, size_t end), void *context) {
	if (!open_library()) return false;
	int status = 0; // 大于 0 表示出错
	UBreakIterator **iterator = &icu.iterators[boundary];
	if (!*iterator) *iterator = icu.open(boundary == TEXT_BOUNDARY_WORD ? UBRK_WORD : boundary == TEXT_BOUNDARY_SENTENCE ? UBRK_SENTENCE : UBRK_LINE, "", NULL, 0, &status);
	if (status > 0 || !*iterator) {
		*iterator = NULL;
		return false;
	}
	UText *source = icu.open_utf8(NULL, text, (Sint64)length, &status);
	if (source) icu.set_text(*iterator, source, &status);
	if (status <= 0 && source) {
		Sint32 start = 0;
		for (Sint32 end = icu.next(*iterator); end != UBRK_DONE; end = icu.next(*iterator)) {
			bool is_word = boundary != TEXT_BOUNDARY_WORD || icu.get_rule(*iterator) >= UBRK_WORD_NONE_LIMIT;
			if (is_word) found(context, (size_t)start, (size_t)end); // 跳过空格和标点
			start = end;
		}
	}
	if (source) icu.close_text(source);
	return status <= 0;
}

bool system_text_find_words(const char *text, size_t length, TextBoundary boundary,
	void (*found)(void *context, size_t start, size_t end), void *context) {
	SDL_LockSpinlock(&lock);
	const bool ok = find_words(text, length, boundary, found, context);
	SDL_UnlockSpinlock(&lock);
	return ok;
}
