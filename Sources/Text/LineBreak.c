#include "LineBreak.h"
#include "Foundation/utils.h"

static bool contains(const char *characters, Uint32 codepoint) {
	Uint32 cp;
	while ((cp = SDL_StepUTF8(&characters, NULL)) != 0) {
		if (cp == codepoint) return true;
	}
	return false;
}

BreakClass line_break_get_class(Uint32 cp) {
	if (cp < 0x80) {
		if ((cp >= 'a' && cp <= 'z') || (cp >= 'A' && cp <= 'Z')) return BREAK_TEXT;
		if (cp >= '0' && cp <= '9') return BREAK_DIGIT;
		switch (cp) {
			case '\n': return BREAK_NEWLINE;
			case ' ': case '\t': case '\r': return BREAK_SPACE;
			case '(': case '[': case '{': case '$': return BREAK_ASCII_OPEN;
			case ')': case ']': case '}': case ',': case '.': case ':': case ';': case '!': case '?': case '%':
				return BREAK_ASCII_CLOSE;
			case '"': case '\'': return BREAK_QUOTE;
			case '-': return BREAK_HYPHEN;
			case '/': return BREAK_SLASH;
			default: return BREAK_TEXT;
		}
	}
	if (cp == 0x00A0 || cp == 0x202F || cp == 0x2060 || cp == 0xFEFF) return BREAK_GLUE;
	if (cp < 0x2000) {
		if (cp == 0x00A3 || cp == 0x00A5) return BREAK_ASCII_OPEN; // £ ¥
		if (cp == 0x00AD) return BREAK_SOFT_HYPHEN;
		if (cp == 0x00B0) return BREAK_ASCII_CLOSE; // °
		if (cp == 0x00B7) return BREAK_CLOSE; // · 人名间隔号
		if (cp == 0x0F0B) return BREAK_HYPHEN; // 藏文音节之间的分隔符，之后可以断开
		return BREAK_TEXT;
	}
	if (cp >= 0x2000 && cp <= 0x200B) return BREAK_SPACE; // 各种宽度的空格
	if (cp == 0x3000) return BREAK_SPACE; // 全角空格
	if (cp == 0x2019) return BREAK_ASCII_CLOSE; // ’ 也用作英文撇号，如 don’t
	if (contains("（［｛〔〈《「『【〖〘〚“‘￥＄￡", cp)) return BREAK_OPEN;
	// 除标点外，还包括不能出现在行首的小假名和叠字符号。破折号和省略号成对使用，也不能拆开。
	if (contains("、。，．：；！？）］｝〕〉》」』】〗〙〛”…—～·・％‰℃々ーゝゞヽヾ"
			"ぁぃぅぇぉっゃゅょゎァィゥェォッャュョヮヵヶ", cp)) return BREAK_CLOSE;
	return is_cjk(cp) ? BREAK_IDEOGRAPH : BREAK_TEXT;
}

bool line_break_allowed(BreakClass before, BreakClass previous, BreakClass next) {
	if (previous == BREAK_NONE || next == BREAK_NONE) return false;
	if (previous == BREAK_NEWLINE) return true;
	if (next == BREAK_NEWLINE || next == BREAK_SPACE) return false; // 空格留在行尾
	if (previous == BREAK_SPACE) return next != BREAK_CLOSE; // 全角标点即使在空格之后也不放在行首
	if (previous == BREAK_GLUE || next == BREAK_GLUE) return false;
	if (next == BREAK_CLOSE || next == BREAK_ASCII_CLOSE) return false;
	if (previous == BREAK_OPEN || previous == BREAK_ASCII_OPEN) return false;
	if (previous == BREAK_QUOTE || next == BREAK_QUOTE) return false;

	bool previous_wide = previous == BREAK_IDEOGRAPH || previous == BREAK_EMOJI || previous == BREAK_CLOSE;
	bool next_wide = next == BREAK_IDEOGRAPH || next == BREAK_EMOJI || next == BREAK_OPEN;
	if (previous_wide || next_wide) return true;
	bool in_word = before == BREAK_TEXT || before == BREAK_DIGIT;
	return (previous == BREAK_SOFT_HYPHEN || previous == BREAK_HYPHEN || previous == BREAK_SLASH) && in_word && next == BREAK_TEXT;
}
