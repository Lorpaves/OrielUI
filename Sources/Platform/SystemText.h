#pragma once
#include "Foundation/FontWeight.h"
#include <SDL3/SDL.h>

// 系统的文字功能，补充 SDL_ttf 做不到的部分。每个平台各有一份实现：
// SystemText_mac.c（CoreText）、SystemText_linux.c（fontconfig）、SystemText_windows.c（系统自带的字体），
// 后两个平台的分词在 SystemText_icu.c。

typedef struct SystemFont {
	char path[1024];
	char family[128]; // 一个文件可能包含多种字体，用名称区分
	int index;        // 在字体文件中的编号，-1 表示需要按名称和粗细查找
	bool optical;     // 可变字体，并且随字号使用不同的字形
} SystemFont;

typedef enum SystemFontRole {
	SYSTEM_FONT_INTERFACE, // 界面默认的英文字体
	SYSTEM_FONT_ITALIC,
	SYSTEM_FONT_MONOSPACED,
	SYSTEM_FONT_MONOSPACED_ITALIC,
	SYSTEM_FONT_CHINESE,
	SYSTEM_FONT_EMOJI,
	SYSTEM_FONT_ROLE_COUNT
} SystemFontRole;

// 系统界面使用的字体。order 从 0 开始，依次为首选和备选，没有更多时返回 false。字体不一定已经安装。
bool system_text_get_font(SystemFontRole role, FontWeight weight, int order, SystemFont *font);

// 系统显示 codepoint 时选用的字体。没有字体支持时返回 false。
bool system_text_find_font(Uint32 codepoint, FontWeight weight, SystemFont *font);

typedef enum TextBoundary {
	TEXT_BOUNDARY_LINE, // 可以换行的位置，用于泰文等不用空格分隔的文字
	TEXT_BOUNDARY_WORD, // 单词，不包括空格和标点，用于移动光标和双击选中
	TEXT_BOUNDARY_SENTENCE // 句子，包括后面的空格
} TextBoundary;

// 按词典把文字分成词，依次以每个词开头和结尾的字节位置调用 found。系统没有词典时返回 false。
bool system_text_find_words(const char *text, size_t length, TextBoundary boundary,
	void (*found)(void *context, size_t start, size_t end), void *context);

// word 中 before 之前最后一个可以断字的位置，以字节为单位，没有时返回 0。language 如 "en"、"de-AT"，NULL 为系统的语言。
// 中文等不断字。Linux 和 Windows 上需要安装 hyph_*.dic 词典，见 Hyphenation.h。可以在任何线程调用，上面几个函数也一样。
size_t system_text_find_hyphen(const char *word, size_t length, size_t before, const char *language);

// 把 Windows 代码页（如 936 为简体中文）编码的文字转为 UTF-8，用于旧格式的文件。用 SDL_free 释放，不支持时返回 NULL。
char *system_text_decode(const char *bytes, size_t length, int codepage);

// 释放以上功能的缓存，由 font_manager_deinit 调用。
void system_text_quit(void);
void system_text_quit_icu(void); // 由 Linux 和 Windows 的 system_text_quit 调用
