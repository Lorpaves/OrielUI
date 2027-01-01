#include "TextService.h"
#include "Menu.h"
#include "Foundation/utils.h"
#include "Platform/SystemTextService.h"
#include "Text/TextBoundary.h"

#define TITLE_LENGTH 30 // 菜单中最多显示几个字

bool text_service_has_command(Command command) {
	return command >= COMMAND_LOOK_UP && command <= COMMAND_SHARE;
}

static SystemTextService get_service(Command command) {
	switch (command) {
		case COMMAND_LOOK_UP: return SYSTEM_TEXT_LOOK_UP;
		case COMMAND_TRANSLATE: return SYSTEM_TEXT_TRANSLATE;
		case COMMAND_SHARE: return SYSTEM_TEXT_SHARE;
		default: return SYSTEM_TEXT_SEARCH;
	}
}

// 去掉两端的空白，中间连着的空白和换行变成一个空格。太长时在词的边界截断，末尾加上省略号。返回有没有内容。
static bool write_excerpt(const char *text, char *out, size_t size) {
	size_t length = 0, limit = 0; // limit 为前 TITLE_LENGTH 个字的长度
	int count = 0;
	bool space = false, cut = false;
	while (*text) {
		const char *start = text;
		const Uint32 character = SDL_StepUTF8(&text, NULL);
		if (character <= ' ' || character == 0xA0 || character == 0x3000 || character == 0x2028 || character == 0x2029 || character == 0xFFFC) { // 最后一个为图片等附件
			space = count > 0;
			continue;
		}
		const size_t bytes = (size_t)(text - start);
		if (length + bytes + 1 + sizeof "…" > size) break;
		if (count + space >= TITLE_LENGTH) { // 多读一些，才知道词在哪里结束
			if (!cut) limit = length;
			cut = true;
			if (space || count > TITLE_LENGTH * 2) break;
		}
		if (space) out[length++] = ' ', count++;
		space = false;
		SDL_memcpy(out + length, start, bytes);
		length += bytes;
		count++;
	}
	out[length] = 0;
	if (!cut) return count > 0;
	const TextWord word = text_find_word(out, length, limit, false);
	size_t end = word.found && word.start > 0 && word.start < limit && word.end > limit ? word.start : limit;
	while (end && out[end - 1] == ' ') end--;
	SDL_strlcpy(out + end, "…", size - end);
	return true;
}

static void update_title(Command command, const char *excerpt, MenuItem *item) {
	const bool chinese = prefers_chinese();
	char title[512];
	switch (command) {
		case COMMAND_LOOK_UP: SDL_snprintf(title, sizeof title, chinese ? "查询“%s”" : "Look Up “%s”", excerpt); break;
		case COMMAND_TRANSLATE: SDL_snprintf(title, sizeof title, chinese ? "翻译“%s”" : "Translate “%s”", excerpt); break;
		case COMMAND_SEARCH_WEB: SDL_snprintf(title, sizeof title, chinese ? "用“%s”搜索" : "Search with %s", system_text_service_get_search_provider()); break;
		default: return;
	}
	menu_item_set_title(item, title);
}

CommandState text_service_validate(Command command, const char *selected, bool has_text, MenuItem *item) {
	char excerpt[256];
	const bool any = selected && write_excerpt(selected, excerpt, sizeof excerpt);
	// 没有选中时共享全部文字，其他的没有对象。
	const bool valid = command == COMMAND_SHARE ? has_text && system_text_service_is_available(SYSTEM_TEXT_SHARE, "text") : any && system_text_service_is_available(get_service(command), excerpt);
	if (item && valid) update_title(command, excerpt, item);
	if (item && item->menu->is_context) item->hidden = !valid;
	return valid ? COMMAND_ENABLED : COMMAND_DISABLED;
}

void text_service_perform(View *view, Command command, const char *text, float font_size) {
	SDL_Window *window = view_get_window(view);
	SDL_FRect rect;
	if (!window || !text || !*text) return;
	if (!view->responder->selection_anchor_rect || !view->responder->selection_anchor_rect(view, &rect)) rect = (SDL_FRect){view->x, view->y, view->width, view->height};
	const SDL_FPoint first = view_convert_to_root(view, (SDL_FPoint){rect.x, rect.y}), last = view_convert_to_root(view, (SDL_FPoint){rect.x + rect.w, rect.y + rect.h});
	const float unit = view_get_window_unit(window);
	rect = (SDL_FRect){first.x * unit, first.y * unit, (last.x - first.x) * unit, (last.y - first.y) * unit};
	system_text_service_perform(get_service(command), window, text, rect, font_size * unit);
}
