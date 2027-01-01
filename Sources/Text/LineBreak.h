#pragma once
#include <SDL3/SDL.h>

// 字符在折行时的类别，按 Unicode 折行规则（UAX #14）和中文排版的避头尾规则简化。
typedef enum BreakClass {
	BREAK_NONE,      // 不存在，例如行首之前
	BREAK_TEXT,      // 字母等，单词内部不能断开
	BREAK_DIGIT,
	BREAK_IDEOGRAPH, // 汉字、假名，前后都可以断开
	BREAK_EMOJI,     // 同汉字
	BREAK_SPACE,     // 之后可以断开，留在行尾
	BREAK_NEWLINE,   // 必须换行
	BREAK_OPEN,      // （《“ 等，不能出现在行尾
	BREAK_CLOSE,     // ，。）》” 等，不能出现在行首
	BREAK_ASCII_OPEN,  // ( [ $ 等，另外与相邻的字母保持在一起，如 f(x)
	BREAK_ASCII_CLOSE, // , . ) 等，另外与相邻的字母保持在一起，如 3.14
	BREAK_QUOTE,     // " ' 不分左右，两侧都不断开
	BREAK_HYPHEN,    // 单词中间的连字符，之后可以断开
	BREAK_SLASH,     // 单词之间的斜杠，之后可以断开
	BREAK_GLUE,      // 不换行空格等，两侧都不断开
	BREAK_SOFT_HYPHEN // 平时不显示，在它后面断开时显示为连字符
} BreakClass;

BreakClass line_break_get_class(Uint32 codepoint);

// previous 和 next 之间是否可以换行。before 为 previous 之前的字符。
bool line_break_allowed(BreakClass before, BreakClass previous, BreakClass next);
