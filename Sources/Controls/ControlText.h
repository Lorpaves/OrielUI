#pragma once
#include <SDL3/SDL.h>

// 控件内部持有的 UTF-8 字符串。先复制再释放，允许传入旧文字的一部分。
// text 为 NULL 时清空，复制失败时保留旧值。
static inline bool control_copy_text(char **storage, const char *text) {
	if (*storage == text || (*storage && text && SDL_strcmp(*storage, text) == 0)) return true;
	char *copy = text ? SDL_strdup(text) : NULL;
	if (text && !copy) return false;
	SDL_free(*storage);
	*storage = copy;
	return true;
}
