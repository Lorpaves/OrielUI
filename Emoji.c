#include "Emoji.h"
#include <SDL3/SDL.h>

enum { ZERO_WIDTH_JOINER = 0x200D, EMOJI_STYLE = 0xFE0F, KEYCAP = 0x20E3 };

static Uint32 next_codepoint(const char **p, const char *end) {
	size_t remaining = (size_t)(end - *p);
	return remaining ? SDL_StepUTF8(p, &remaining) : 0;
}

static bool is_emoji(Uint32 cp) {
	return (cp >= 0x1F000 && cp <= 0x1FAFF) || // 绝大多数 emoji
	       (cp >= 0x2190 && cp <= 0x2BFF) ||   // 箭头、符号，如 ❤ ♀ ⚕
	       cp == 0x00A9 || cp == 0x00AE || cp == 0x203C || cp == 0x2049;
}

static bool is_modifier(Uint32 cp) {
	return cp == EMOJI_STYLE ||
	       (cp >= 0x1F3FB && cp <= 0x1F3FF) || // 肤色
	       (cp >= 0xE0020 && cp <= 0xE007F);   // 地区旗帜的标签
}

static bool is_flag_letter(Uint32 cp) {
	return cp >= 0x1F1E6 && cp <= 0x1F1FF;
}

size_t emoji_length(const char *text, size_t length) {
	const char *p = text, *end = text + length;
	Uint32 cp = next_codepoint(&p, end);

	if ((cp >= '0' && cp <= '9') || cp == '#' || cp == '*') {
		cp = next_codepoint(&p, end);
		if (cp == EMOJI_STYLE) cp = next_codepoint(&p, end);
		return cp == KEYCAP ? (size_t)(p - text) : 0;
	}
	if (is_flag_letter(cp))
		return is_flag_letter(next_codepoint(&p, end)) ? (size_t)(p - text) : 0;
	if (!is_emoji(cp)) return 0;

	bool colored = cp >= 0x1F000;
	for (;;) {
		const char *q = p;
		while (is_modifier(cp = next_codepoint(&q, end))) {
			p = q;
			colored = true;
		}
		if (cp != ZERO_WIDTH_JOINER || !is_emoji(next_codepoint(&q, end))) break;
		p = q;
		colored = true;
	}
	return colored ? (size_t)(p - text) : 0;
}
