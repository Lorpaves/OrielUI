#include "SystemTextService.h"

bool system_text_service_is_available(SystemTextService service, const char *text) {
	return service == SYSTEM_TEXT_SEARCH && text && *text;
}

const char *system_text_service_get_search_provider(void) {
	return "Bing";
}

void system_text_service_perform(SystemTextService service, SDL_Window *window, const char *text, SDL_FRect rect, float font_size) {
	static const char prefix[] = "https://www.bing.com/search?q=";
	enum { LENGTH_LIMIT = 2000 }; // 更长的网址有的浏览器不接受
	(void)window, (void)rect, (void)font_size;
	if (service != SYSTEM_TEXT_SEARCH) return;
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
