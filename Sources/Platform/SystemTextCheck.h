#pragma once
#include <SDL3/SDL.h>

// 一边输入一边替换的内容，由 Controls/TextSubstitution.c 使用。可以组合。
typedef enum SystemTextCheckType {
	SYSTEM_TEXT_CHECK_QUOTES = 1 << 0,       // 弯引号和撇号
	SYSTEM_TEXT_CHECK_DASHES = 1 << 1,       // 两三个连字符换成破折号
	SYSTEM_TEXT_CHECK_REPLACEMENTS = 1 << 2, // 系统设置中的文本替换
	SYSTEM_TEXT_CHECK_LINKS = 1 << 3,        // 网址和邮箱
	SYSTEM_TEXT_CHECK_CORRECTIONS = 1 << 4   // 常见的拼写错误
} SystemTextCheckType;

typedef struct SystemTextCheck {
	SystemTextCheckType type; // 只有其中一种
	size_t start, length;     // 以字节为单位
	char *text;               // 换成什么，链接时为打开的地址
} SystemTextCheck;

// 检查 text，只返回碰到 [from, to) 的，从前到后。document 见 SystemSpelling.h。返回个数，系统没有这项功能时返回 -1。
// *checks 和每一项的 text 用 SDL_free 释放。
int system_text_check(const char *text, size_t length, size_t from, size_t to, Uint32 types, int document, SystemTextCheck **checks);
