// 使用安装的 Enchant，与 GTK 程序相同，运行时才加载，没有安装时不检查拼写。
#include "SystemSpellingInternal.h"
#include <sys/types.h>

typedef struct EnchantBroker EnchantBroker;
typedef struct EnchantDict EnchantDict;

static struct {
	SDL_SharedObject *library;
	bool tried;
	EnchantBroker *broker;
	SDL_Mutex *mutex; // Enchant 不能同时在几个线程中使用
	EnchantBroker *(*init)(void);
	EnchantDict *(*request_dict)(EnchantBroker *broker, const char *tag);
	void (*free_dict)(EnchantBroker *broker, EnchantDict *dict);
	int (*check)(EnchantDict *dict, const char *word, ssize_t length);
	char **(*suggest)(EnchantDict *dict, const char *word, ssize_t length, size_t *count);
	void (*add)(EnchantDict *dict, const char *word, ssize_t length);
	void (*free_list)(EnchantDict *dict, char **words);
} enchant;

bool system_spelling_is_available(void) {
	if (enchant.tried) return enchant.broker;
	enchant.tried = true;
	static const char *const names[] = {"libenchant-2.so.2", "libenchant.so.1"};
	for (size_t i = 0; i < SDL_arraysize(names) && !enchant.library; i++) enchant.library = SDL_LoadObject(names[i]);
	if (!enchant.library) return false;
	const struct { const char *name; void *pointer; } functions[] = {
		{"enchant_broker_init", &enchant.init}, {"enchant_broker_request_dict", &enchant.request_dict}, {"enchant_broker_free_dict", &enchant.free_dict}, {"enchant_dict_check", &enchant.check},
		{"enchant_dict_suggest", &enchant.suggest}, {"enchant_dict_add", &enchant.add}, {"enchant_dict_free_string_list", &enchant.free_list}
	};
	for (size_t i = 0; i < SDL_arraysize(functions); i++) {
		const SDL_FunctionPointer found = SDL_LoadFunction(enchant.library, functions[i].name);
		if (!found) return false;
		SDL_memcpy(functions[i].pointer, &found, sizeof found);
	}
	enchant.mutex = SDL_CreateMutex();
	enchant.broker = enchant.init();
	return enchant.broker;
}

// 依次为指定的语言、系统的语言和英语。
static EnchantDict *create_dict(const char *language) {
	char tags[3][32] = {"", "", "en_US"};
	if (language) SDL_strlcpy(tags[0], language, sizeof tags[0]);
	int count = 0;
	SDL_Locale **locales = SDL_GetPreferredLocales(&count);
	if (count) SDL_snprintf(tags[1], sizeof tags[1], locales[0]->country ? "%s_%s" : "%s", locales[0]->language, locales[0]->country);
	SDL_free(locales);
	for (char *c = tags[0]; *c; c++) if (*c == '-') *c = '_';
	EnchantDict *dict = NULL;
	for (int i = 0; i < 3 && !dict; i++) if (*tags[i]) dict = enchant.request_dict(enchant.broker, tags[i]);
	return dict;
}

// 拉丁、希腊和西里尔字母，其他文字没有拼写检查。
static bool is_letter(Uint32 c) {
	return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= 0xC0 && c <= 0x52F && c != 0xD7 && c != 0xF7);
}

SystemSpellingRange *system_spelling_find(const char *text, size_t length, const char *language, int *count) {
	SystemSpellingRange *ranges = NULL;
	*count = 0;
	SDL_LockMutex(enchant.mutex);
	EnchantDict *dict = create_dict(language);
	const char *const end = text + length;
	for (const char *p = text; dict && p < end;) {
		const char *start = p, *last = p;
		bool has_digit = false;
		while (p < end) {
			const char *next = p;
			const Uint32 c = SDL_StepUTF8(&next, NULL);
			const bool joins = (c == '\'' || c == 0x2019) && p > start, digit = c >= '0' && c <= '9';
			if (!is_letter(c) && !joins && !digit) break;
			has_digit |= digit;
			p = next;
			if (!joins) last = p;
		}
		if (last > start && !has_digit && enchant.check(dict, start, last - start) > 0) {
			SystemSpellingRange *grown = SDL_realloc(ranges, (size_t)(*count + 1) * sizeof *grown);
			if (!grown) break;
			ranges = grown;
			ranges[(*count)++] = (SystemSpellingRange){(size_t)(start - text), (size_t)(last - start), false};
		}
		if (p == start) SDL_StepUTF8(&p, NULL);
	}
	if (dict) enchant.free_dict(enchant.broker, dict);
	SDL_UnlockMutex(enchant.mutex);
	return ranges;
}

char **system_spelling_suggest(const char *word, const char *language, int *count) {
	size_t found = 0;
	SDL_LockMutex(enchant.mutex);
	EnchantDict *dict = create_dict(language);
	char **suggestions = dict ? enchant.suggest(dict, word, (ssize_t)SDL_strlen(word), &found) : NULL;
	char **words = found ? SDL_calloc(found, sizeof *words) : NULL;
	for (size_t i = 0; words && i < found; i++) words[(*count)++] = SDL_strdup(suggestions[i]);
	if (suggestions) enchant.free_list(dict, suggestions);
	if (dict) enchant.free_dict(enchant.broker, dict);
	SDL_UnlockMutex(enchant.mutex);
	return words;
}

void system_spelling_learn(const char *word) {
	if (!system_spelling_is_available()) return;
	SDL_LockMutex(enchant.mutex);
	EnchantDict *dict = create_dict(NULL);
	if (dict) {
		enchant.add(dict, word, (ssize_t)SDL_strlen(word));
		enchant.free_dict(enchant.broker, dict);
	}
	SDL_UnlockMutex(enchant.mutex);
}
