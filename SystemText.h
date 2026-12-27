#pragma once
#include "Font.h"

// 系统的文字功能，补充 SDL_ttf 做不到的部分。目前只有 macOS（CoreText），其他平台都返回 false。

typedef struct SystemFont {
	char path[1024];
	char family[128]; // 一个文件可能包含多种字体，用名称区分
	bool optical;     // 可变字体，并且随字号使用不同的字形
} SystemFont;

// 系统显示 codepoint 时选用的字体，与原生控件一致。没有字体支持时返回 false。
bool system_text_find_font(Uint32 codepoint, FontWeight weight, SystemFont *font);

// 按 PostScript 名称查找已经安装的字体。
bool system_text_find_named(const char *name, SystemFont *font);

typedef enum TextBoundary {
	TEXT_BOUNDARY_LINE, // 可以换行的位置，用于泰文等不用空格分隔的文字
	TEXT_BOUNDARY_WORD  // 单词，不包括空格和标点，用于移动光标和双击选中
} TextBoundary;

// 按词典把文字分成词，依次以每个词开头和结尾的字节位置调用 found。
bool system_text_find_words(const char *text, size_t length, TextBoundary boundary,
	void (*found)(void *context, size_t start, size_t end), void *context);
