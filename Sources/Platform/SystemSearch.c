#include "SystemSearch.h"

const char *system_search_get_provider(void) {
	return "Bing";
}

void system_search_perform(const char *text) {
	static const char prefix[] = "https://www.bing.com/search?q=";
	enum { LENGTH_LIMIT = 2000 }; // 更长的网址有的浏览器不接受
	char url[LENGTH_LIMIT + sizeof prefix];
	size_t length = SDL_strlcpy(url, prefix, sizeof url);
	while (*text) {
		const char *start = text;
		SDL_StepUTF8(&text, NULL);
		if (length + (size_t)(text - start) * 3 >= sizeof url) break; // 不在一个字的中间截断
		for (; start < text; start++) length += (size_t)SDL_snprintf(url + length, sizeof url - length, SDL_isalnum((unsigned char)*start) ? "%c" : "%%%02X", (unsigned char)*start);
	}
	SDL_OpenURL(url);
}
