#include "SystemClipboard.h"

static const char TEXT_TYPE[] = "text/plain;charset=utf-8", HTML_TYPE[] = "text/html", RTF_TYPE[] = "text/rtf";

#if !defined(SDL_PLATFORM_APPLE)
bool system_clipboard_write_find_string(const char *text) {
	(void)text;
	return false;
}

char *system_clipboard_read_find_string(void) {
	return NULL;
}

#if !defined(SDL_PLATFORM_WINDOWS)
bool system_clipboard_write(const SystemClipboardContent *content) {
	(void)content;
	return false;
}
#endif
#endif

#ifndef SDL_PLATFORM_WINDOWS
char *system_clipboard_read(bool rtf, size_t *length, bool *supported) {
	(void)rtf, (void)length;
	*supported = false;
	return NULL;
}
#endif

// MARK: ---SDL---
typedef struct StoredContent {
	char *text, *html, *rtf;
} StoredContent;

static const void *SDLCALL provide(void *userdata, const char *type, size_t *size) {
	const StoredContent *stored = userdata;
	const char *value = !type ? NULL : SDL_strcmp(type, HTML_TYPE) == 0 ? stored->html : SDL_strcmp(type, RTF_TYPE) == 0 || SDL_strcmp(type, "application/rtf") == 0 ? stored->rtf : stored->text;
	*size = value ? SDL_strlen(value) : 0;
	return value;
}

static void SDLCALL free_stored(void *userdata) {
	StoredContent *stored = userdata;
	SDL_free(stored->text);
	SDL_free(stored->html);
	SDL_free(stored->rtf);
	SDL_free(stored);
}

bool system_clipboard_set(const SystemClipboardContent *content) {
	if (!content->html && !content->rtf) return SDL_SetClipboardText(content->text);
	if (system_clipboard_write(content)) return true;
	StoredContent *stored = SDL_calloc(1, sizeof *stored);
	if (!stored) return false;
	const char *types[4];
	size_t count = 0;
	stored->text = SDL_strdup(content->text ? content->text : "");
	types[count++] = TEXT_TYPE;
	if (content->html) stored->html = SDL_strdup(content->html), types[count++] = HTML_TYPE;
	if (content->rtf) stored->rtf = SDL_strdup(content->rtf), types[count++] = RTF_TYPE, types[count++] = "application/rtf"; // Linux 上两种名称都有应用使用
	return SDL_SetClipboardData(provide, free_stored, stored, types, count); // 失败时也会调用 free_stored
}

bool system_clipboard_has_rich_text(void) {
	bool supported = true;
	char *data = system_clipboard_read(true, &(size_t){0}, &supported);
	if (supported && !data) data = system_clipboard_read(false, &(size_t){0}, &supported);
	if (supported) {
		const bool found = data != NULL;
		SDL_free(data);
		return found;
	}
	return SDL_HasClipboardData(RTF_TYPE) || SDL_HasClipboardData(HTML_TYPE) || SDL_HasClipboardData("application/rtf");
}

static char *copy_data(const char *type, size_t *length) {
	char *data = SDL_HasClipboardData(type) ? SDL_GetClipboardData(type, length) : NULL;
	if (data && *length) return data;
	SDL_free(data);
	return NULL;
}

char *system_clipboard_copy_html(size_t *length) {
	bool supported = true;
	char *data = system_clipboard_read(false, length, &supported);
	if (supported) return data;
	data = copy_data(HTML_TYPE, length);
	// 有的 Linux 应用使用 UTF-16。
	if (data && *length > 2 && (Uint8)data[0] == 0xFF && (Uint8)data[1] == 0xFE) {
		char *text = SDL_iconv_string("UTF-8", "UTF-16LE", data + 2, *length - 2 + sizeof(Uint16));
		SDL_free(data);
		data = text;
		*length = text ? SDL_strlen(text) : 0;
	}
	return data;
}

char *system_clipboard_copy_rtf(size_t *length) {
	bool supported = true;
	char *data = system_clipboard_read(true, length, &supported);
	if (supported) return data;
	data = copy_data(RTF_TYPE, length);
	return data ? data : copy_data("application/rtf", length);
}

// MARK: ---查找---
static char *find_string;

static void keep_find_string(char *text) {
	if (!text) return;
	SDL_free(find_string);
	find_string = text;
}

void system_clipboard_set_find_string(const char *text) {
	keep_find_string(SDL_strdup(text));
	system_clipboard_write_find_string(text);
}

const char *system_clipboard_get_find_string(void) {
	keep_find_string(system_clipboard_read_find_string());
	return find_string ? find_string : "";
}
