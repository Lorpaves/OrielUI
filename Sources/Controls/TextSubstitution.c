#include "TextSubstitution.h"

typedef struct CheckList {
	SystemTextCheck *checks;
	int count, capacity;
	size_t from, to;
} CheckList;

static void add_check(CheckList *list, SystemTextCheckType type, size_t start, size_t length, char *text) {
	if (start >= list->to || start + length <= list->from || !text) {
		SDL_free(text);
		return;
	}
	if (list->count == list->capacity) {
		const int capacity = SDL_max(8, list->capacity * 2);
		SystemTextCheck *grown = SDL_realloc(list->checks, (size_t)capacity * sizeof *grown);
		if (!grown) {
			SDL_free(text);
			return;
		}
		list->checks = grown;
		list->capacity = capacity;
	}
	list->checks[list->count++] = (SystemTextCheck){type, start, length, text};
}

// 在开头、空白和左括号等后面为左引号，与系统相同。
static bool opens_quote(const char *text, size_t at) {
	if (!at) return true;
	const unsigned char before = (unsigned char)text[at - 1];
	return before <= ' ' || SDL_strchr("([{<-/", before) || (at >= 3 && SDL_strncmp(text + at - 3, "—", 3) == 0);
}

// 网址到空白为止，去掉末尾的标点。返回长度，不是网址时为 0。
static size_t get_link_length(const char *text, size_t length) {
	const bool full = SDL_strncasecmp(text, "http://", 7) == 0 || SDL_strncasecmp(text, "https://", 8) == 0;
	if (!full && SDL_strncasecmp(text, "www.", 4) != 0) return 0;
	size_t end = 0;
	while (end < length && (unsigned char)text[end] > ' ' && (unsigned char)text[end] < 0x80 && !SDL_strchr("\"<>", text[end])) end++;
	while (end && SDL_strchr(".,;:!?)]}'", text[end - 1])) end--;
	const size_t prefix = full ? (size_t)(SDL_strchr(text, '/') - text) + 2 : 4;
	const char *dot = end > prefix ? SDL_strnstr(text + prefix, ".", end - prefix) : NULL;
	return dot && dot > text + prefix && dot + 1 < text + end ? end : 0;
}

int text_substitution_find_plain(const char *text, size_t length, size_t from, size_t to, Uint32 types, SystemTextCheck **checks) {
	CheckList list = {.from = from, .to = to};
	for (size_t i = 0; i < length;) {
		const size_t link = !i || !SDL_isalnum((unsigned char)text[i - 1]) ? get_link_length(text + i, length - i) : 0;
		if (link) { // 里面的引号和连字符不变
			char *address = NULL;
			if (types & SYSTEM_TEXT_CHECK_LINKS) SDL_asprintf(&address, "%s%.*s", SDL_strncasecmp(text + i, "www.", 4) == 0 ? "http://" : "", (int)link, text + i);
			if (address) add_check(&list, SYSTEM_TEXT_CHECK_LINKS, i, link, address);
			i += link;
			continue;
		}
		if (types & SYSTEM_TEXT_CHECK_QUOTES && (text[i] == '"' || text[i] == '\'')) {
			const bool opens = opens_quote(text, i);
			add_check(&list, SYSTEM_TEXT_CHECK_QUOTES, i, 1, SDL_strdup(text[i] == '"' ? opens ? "“" : "”" : opens ? "‘" : "’"));
		}
		size_t dashes = 0;
		while (i + dashes < length && text[i + dashes] == '-') dashes++;
		if (types & SYSTEM_TEXT_CHECK_DASHES && (dashes == 2 || dashes == 3)) add_check(&list, SYSTEM_TEXT_CHECK_DASHES, i, dashes, SDL_strdup("—"));
		i += SDL_max(dashes, 1);
	}
	*checks = list.checks;
	return list.count;
}

int text_substitution_find(const char *text, size_t length, size_t from, size_t to, Uint32 types, int document, SystemTextCheck **checks) {
	const int count = system_text_check(text, length, from, to, types, document, checks);
	return count >= 0 ? count : text_substitution_find_plain(text, length, from, to, types, checks);
}

void text_substitution_free(SystemTextCheck *checks, int count) {
	for (int i = 0; i < count; i++) SDL_free(checks[i].text);
	SDL_free(checks);
}
