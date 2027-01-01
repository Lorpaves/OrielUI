#include "Hyphenation.h"
#include <string.h>

enum { WORD_LIMIT = 200, PATTERN_LIMIT = 64, LANGUAGE_LIMIT = 8 };

// 一条规则，如 hy3ph：字母为 hyph，第 2 个字母之后的数值为 3。奇数可以断开，数值大的优先。
typedef struct Pattern {
	Uint32 letters, values; // 在 text 和 values 中的位置，values 比字母多一个
	Uint8 length;
} Pattern;

struct HyphenationDictionary {
	char *text; // 全部规则的字母，. 表示单词的开头或结尾
	Uint8 *values;
	Pattern *patterns; // 按字母排好顺序
	int count;
	int left_min, right_min; // 两边至少留下几个字
};

static int compare_letters(const char *a, size_t a_length, const char *b, size_t b_length) {
	const int order = SDL_memcmp(a, b, SDL_min(a_length, b_length));
	return order ? order : a_length < b_length ? -1 : a_length > b_length;
}

static int SDLCALL compare_patterns(void *text, const void *a, const void *b) {
	const Pattern *left = a, *right = b;
	return compare_letters((const char *)text + left->letters, left->length, (const char *)text + right->letters, right->length);
}

static const Pattern *find_pattern(const HyphenationDictionary *dictionary, const char *letters, size_t length) {
	int start = 0, end = dictionary->count;
	while (start < end) {
		const int middle = (start + end) / 2;
		const Pattern *pattern = &dictionary->patterns[middle];
		const int order = compare_letters(letters, length, dictionary->text + pattern->letters, pattern->length);
		if (!order) return pattern;
		if (order < 0) end = middle;
		else start = middle + 1;
	}
	return NULL;
}

// 一行中的设置，如 LEFTHYPHENMIN 2。
static bool read_option(HyphenationDictionary *dictionary, const char *line) {
	if (SDL_strncmp(line, "LEFTHYPHENMIN ", 14) == 0) dictionary->left_min = SDL_atoi(line + 14);
	else if (SDL_strncmp(line, "RIGHTHYPHENMIN ", 15) == 0) dictionary->right_min = SDL_atoi(line + 15);
	else return *line >= 'A' && *line <= 'Z'; // 其他设置
	return true;
}

static void add_pattern(HyphenationDictionary *dictionary, const char *line, size_t *letters, size_t *values) {
	Pattern pattern = {.letters = (Uint32)*letters, .values = (Uint32)*values};
	Uint8 value = 0;
	for (; *line && pattern.length < PATTERN_LIMIT; line++) {
		if (*line >= '0' && *line <= '9') {
			value = (Uint8)(*line - '0');
			continue;
		}
		dictionary->text[(*letters)++] = *line;
		dictionary->values[(*values)++] = value;
		pattern.length++;
		value = 0;
	}
	dictionary->values[(*values)++] = value;
	if (pattern.length) dictionary->patterns[dictionary->count++] = pattern;
}

HyphenationDictionary *hyphenation_dictionary_create(const char *data, size_t size) {
	HyphenationDictionary *dictionary = SDL_calloc(1, sizeof *dictionary);
	// 第一行为编码
	size_t first = 0;
	while (first < size && data[first] != '\n' && data[first] != '\r') first++;
	char charset[32] = "";
	SDL_strlcpy(charset, data, SDL_min(first + 1, sizeof charset));
	if (SDL_strncmp(charset, "ISO8859", 7) == 0) SDL_snprintf(charset, sizeof charset, "ISO-8859%.*s", (int)SDL_min(first - 7, 8), data + 7);
	char *source = SDL_malloc(size - first + 1);
	if (source) {
		SDL_memcpy(source, data + first, size - first);
		source[size - first] = 0;
	}
	char *text = source ? SDL_iconv_string("UTF-8", charset, source, size - first + 1) : NULL;
	SDL_free(source);
	size_t lines = 1, letters = 0, values = 0;
	for (const char *p = text; p && *p; p++) lines += *p == '\n' || *p == '\r';
	const size_t length = text ? SDL_strlen(text) : 0;
	if (dictionary && text) {
		dictionary->left_min = 2;
		dictionary->right_min = 2;
		dictionary->text = SDL_malloc(length + 1);
		dictionary->values = SDL_malloc(length + lines + 1);
		dictionary->patterns = SDL_malloc(lines * sizeof *dictionary->patterns);
	}
	if (dictionary && dictionary->text && dictionary->values && dictionary->patterns) {
		char *rest = NULL;
		for (char *line = SDL_strtok_r(text, "\r\n", &rest); line; line = SDL_strtok_r(NULL, "\r\n", &rest)) {
			if (*line == '%' || *line == '#' || SDL_strchr(line, '/') || read_option(dictionary, line)) continue;
			add_pattern(dictionary, line, &letters, &values);
		}
		SDL_qsort_r(dictionary->patterns, (size_t)dictionary->count, sizeof *dictionary->patterns, compare_patterns, dictionary->text);
	}
	SDL_free(text);
	if (dictionary && dictionary->count) return dictionary;
	hyphenation_dictionary_destroy(dictionary);
	return NULL;
}

void hyphenation_dictionary_destroy(HyphenationDictionary *dictionary) {
	if (!dictionary) return;
	SDL_free(dictionary->text);
	SDL_free(dictionary->values);
	SDL_free(dictionary->patterns);
	SDL_free(dictionary);
}

// 规则都是小写的。长度改变的字母（如 İ）保持原样。
static Uint32 get_lowercase(Uint32 cp) {
	if (cp < 0x80) return (Uint32)SDL_tolower((int)cp);
	if ((cp >= 0xC0 && cp <= 0xDE && cp != 0xD7) || (cp >= 0x391 && cp <= 0x3A9) || (cp >= 0x410 && cp <= 0x42F)) return cp + 0x20;
	if (cp >= 0x400 && cp <= 0x40F) return cp + 0x50;
	if (((cp >= 0x100 && cp <= 0x137) || (cp >= 0x14A && cp <= 0x177)) && cp != 0x130) return cp | 1;
	if ((cp >= 0x139 && cp <= 0x148) || (cp >= 0x179 && cp <= 0x17E)) return cp % 2 ? cp + 1 : cp;
	return cp;
}

size_t hyphenation_dictionary_find(const HyphenationDictionary *dictionary, const char *word, size_t length, size_t before) {
	char letters[WORD_LIMIT + 2];
	Uint8 values[WORD_LIMIT + 3] = {0};
	if (!length || length > WORD_LIMIT) return 0;
	size_t count = 0, left = length;
	letters[count++] = '.';
	for (const char *p = word; left;) {
		const char *at = p;
		const Uint32 cp = SDL_StepUTF8(&p, &left);
		char lower[4];
		const size_t bytes = (size_t)(SDL_UCS4ToUTF8(get_lowercase(cp), lower) - lower);
		if (bytes != (size_t)(p - at)) SDL_memcpy(letters + count, at, (size_t)(p - at)); // 位置需要与原文一致
		else SDL_memcpy(letters + count, lower, bytes);
		count += (size_t)(p - at);
	}
	letters[count++] = '.';
	for (size_t start = 0; start < count; start++) {
		for (size_t part = 1; part <= SDL_min(count - start, PATTERN_LIMIT); part++) {
			const Pattern *pattern = find_pattern(dictionary, letters + start, part);
			for (size_t i = 0; pattern && i <= part; i++) values[start + i] = SDL_max(values[start + i], dictionary->values[pattern->values + i]);
		}
	}
	// values[i + 1] 为单词中第 i 个字节之前的数值
	size_t found = 0;
	int characters = 0, total = 0;
	for (size_t i = 0; i < length; i++) total += ((Uint8)word[i] & 0xC0) != 0x80;
	for (size_t i = 0; i < SDL_min(before, length); i++) {
		if (((Uint8)word[i] & 0xC0) == 0x80) continue;
		if (i && values[i + 1] % 2 && characters >= dictionary->left_min && total - characters >= dictionary->right_min) found = i;
		characters++;
	}
	return found;
}

// MARK: ---查找词典---
static struct {
	char language[32];
	HyphenationDictionary *dictionary; // 没有找到时为 NULL
} loaded[LANGUAGE_LIMIT];
static int loaded_count;
static SDL_SpinLock lock;

static HyphenationDictionary *load_from(const char *folder, const char *pattern) {
	HyphenationDictionary *dictionary = NULL;
	int count = 0;
	char **names = folder ? SDL_GlobDirectory(folder, pattern, SDL_GLOB_CASEINSENSITIVE, &count) : NULL;
	for (int i = 0; names && i < count && !dictionary; i++) {
		char path[1024];
		size_t size;
		SDL_snprintf(path, sizeof path, "%s/%s", folder, names[i]);
		char *data = SDL_LoadFile(path, &size);
		if (data) dictionary = hyphenation_dictionary_create(data, size);
		SDL_free(data);
	}
	SDL_free(names);
	return dictionary;
}

// en-GB 依次查找 hyph_en_GB.dic 和 hyph_en*.dic，en 优先使用 en_US。
static HyphenationDictionary *load(const char *language) {
	char exact[64], any[64], nearby[1024] = "", name[32];
	SDL_strlcpy(name, SDL_strcasecmp(language, "en") == 0 ? "en_US" : language, sizeof name);
	for (char *p = name; *p; p++) if (*p == '-') *p = '_';
	SDL_snprintf(exact, sizeof exact, "hyph_%s.dic", name);
	SDL_snprintf(any, sizeof any, "hyph_%.*s*.dic", (int)strcspn(name, "_"), name);
	const char *base = SDL_GetBasePath();
	if (base) SDL_snprintf(nearby, sizeof nearby, "%shyphen", base);
	const char *const folders[] = {*nearby ? nearby : NULL, "/usr/share/hyphen", "/usr/share/myspell/dicts"};
	HyphenationDictionary *dictionary = NULL;
	for (size_t pass = 0; pass < 2; pass++) {
		for (size_t i = 0; i < SDL_arraysize(folders) && !dictionary; i++) dictionary = load_from(folders[i], pass ? any : exact);
	}
	return dictionary;
}

size_t hyphenation_find(const char *word, size_t length, size_t before, const char *language) {
	char preferred[32] = "";
	if (!language) {
		int count;
		SDL_Locale **locales = SDL_GetPreferredLocales(&count);
		if (locales && count) SDL_snprintf(preferred, sizeof preferred, locales[0]->country ? "%s_%s" : "%s", locales[0]->language, locales[0]->country);
		SDL_free(locales);
		language = preferred;
	}
	SDL_LockSpinlock(&lock);
	int index = 0;
	while (index < loaded_count && SDL_strcasecmp(loaded[index].language, language) != 0) index++;
	if (index == loaded_count && loaded_count < LANGUAGE_LIMIT) {
		SDL_strlcpy(loaded[index].language, language, sizeof loaded[index].language);
		loaded[loaded_count++].dictionary = load(language);
	}
	const HyphenationDictionary *dictionary = index < loaded_count ? loaded[index].dictionary : NULL;
	SDL_UnlockSpinlock(&lock);
	return dictionary ? hyphenation_dictionary_find(dictionary, word, length, before) : 0;
}

void hyphenation_quit(void) {
	for (int i = 0; i < loaded_count; i++) hyphenation_dictionary_destroy(loaded[i].dictionary);
	loaded_count = 0;
}
