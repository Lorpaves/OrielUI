#include "SystemClipboard.h"
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

// SDL 在 Windows 上只支持纯文字和图片，这里使用 Word、浏览器等共用的 HTML Format 和 Rich Text Format。
static UINT get_format(bool rtf) {
	return RegisterClipboardFormatW(rtf ? L"Rich Text Format" : L"HTML Format");
}

static bool uses_system_clipboard(void) {
	const char *driver = SDL_GetCurrentVideoDriver();
	return driver && SDL_strcmp(driver, "windows") == 0;
}

static HWND get_owner(void) {
	SDL_Window *window = SDL_GetKeyboardFocus();
	return window ? SDL_GetPointerProperty(SDL_GetWindowProperties(window), SDL_PROP_WINDOW_WIN32_HWND_POINTER, NULL) : GetActiveWindow();
}

static bool put(UINT format, const void *data, size_t size) {
	HGLOBAL memory = GlobalAlloc(GMEM_MOVEABLE, size);
	void *target = memory ? GlobalLock(memory) : NULL;
	if (target) {
		SDL_memcpy(target, data, size);
		GlobalUnlock(memory);
		if (SetClipboardData(format, memory)) return true; // 之后由系统持有
	}
	if (memory) GlobalFree(memory);
	return false;
}

// 开头注明各部分的字节位置。
static char *create_html_format(const char *html) {
	static const char header[] = "Version:0.9\r\nStartHTML:%010u\r\nEndHTML:%010u\r\nStartFragment:%010u\r\nEndFragment:%010u\r\n";
	static const char before[] = "<html><body>\r\n<!--StartFragment-->", after[] = "<!--EndFragment-->\r\n</body></html>";
	char *result = NULL;
	const unsigned start = (unsigned)SDL_snprintf(NULL, 0, header, 0u, 0u, 0u, 0u), fragment = start + (unsigned)sizeof before - 1;
	const unsigned end = fragment + (unsigned)SDL_strlen(html), total = end + (unsigned)sizeof after - 1;
	char *positions = NULL;
	if (SDL_asprintf(&positions, header, start, total, fragment, end) >= 0) SDL_asprintf(&result, "%s%s%s%s", positions, before, html, after);
	SDL_free(positions);
	return result;
}

bool system_clipboard_write(const SystemClipboardContent *content) {
	if (!uses_system_clipboard() || !OpenClipboard(get_owner())) return false;
	EmptyClipboard();
	bool ok = true;
	if (content->text) { // 换行使用 \r\n
		size_t length = 0, count = 0;
		for (const char *p = content->text; *p; p++) length++, count += *p == '\n';
		char *text = SDL_malloc(length + count + 1), *out = text;
		for (const char *p = content->text; text && *p; p++) {
			if (*p == '\n') *out++ = '\r';
			*out++ = *p;
		}
		if (text) *out = 0;
		wchar_t *wide = text ? (wchar_t *)SDL_iconv_string("UTF-16LE", "UTF-8", text, SDL_strlen(text) + 1) : NULL;
		ok = wide && put(CF_UNICODETEXT, wide, (SDL_wcslen(wide) + 1) * sizeof *wide);
		SDL_free(wide);
		SDL_free(text);
	}
	char *html = content->html ? create_html_format(content->html) : NULL;
	if (html) ok &= put(get_format(false), html, SDL_strlen(html) + 1);
	if (content->rtf) ok &= put(get_format(true), content->rtf, SDL_strlen(content->rtf) + 1);
	SDL_free(html);
	CloseClipboard();
	return ok;
}

char *system_clipboard_read(bool rtf, size_t *length, bool *supported) {
	const UINT format = get_format(rtf);
	*supported = uses_system_clipboard();
	if (!*supported || !IsClipboardFormatAvailable(format) || !OpenClipboard(get_owner())) return NULL;
	char *result = NULL;
	HANDLE memory = GetClipboardData(format);
	const char *data = memory ? GlobalLock(memory) : NULL;
	if (data) {
		size_t size = SDL_strnlen(data, GlobalSize(memory)), start = 0;
		const char *found = rtf ? NULL : SDL_strstr(data, "StartHTML:"); // 为 -1 时没有说明，从第一个标签开始
		if (found && SDL_atoi(found + 10) > 0) start = SDL_min((size_t)SDL_atoi(found + 10), size);
		else if (!rtf) while (start < size && data[start] != '<') start++;
		*length = size - start;
		result = SDL_malloc(*length + 1);
		if (result) {
			SDL_memcpy(result, data + start, *length);
			result[*length] = 0;
		}
		GlobalUnlock(memory);
	}
	CloseClipboard();
	return result;
}
