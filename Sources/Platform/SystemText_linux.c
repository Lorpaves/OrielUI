// Linux 上由 fontconfig 选择字体，与 GTK、Qt 程序使用相同的设置。
#include "SystemText.h"
#include <fontconfig/fontconfig.h>

static const char *find_role(SystemFontRole role, const char **language) {
	*language = role == SYSTEM_FONT_CHINESE ? "zh-cn" : role == SYSTEM_FONT_EMOJI ? "und-zsye" : NULL;
	bool monospaced = role == SYSTEM_FONT_MONOSPACED || role == SYSTEM_FONT_MONOSPACED_ITALIC;
	return role == SYSTEM_FONT_EMOJI ? "emoji" : monospaced ? "monospace" : "sans-serif";
}

static FcPattern *create_pattern(const char *family, const char *language, FontWeight weight, bool italic, bool color) {
	FcPattern *pattern = FcPatternCreate();
	if (!pattern) return NULL;
	FcPatternAddString(pattern, FC_FAMILY, (const FcChar8 *)family);
	FcPatternAddInteger(pattern, FC_WEIGHT, weight == FONT_WEIGHT_BOLD ? FC_WEIGHT_BOLD
		: weight == FONT_WEIGHT_LIGHT ? FC_WEIGHT_LIGHT : FC_WEIGHT_REGULAR);
	FcPatternAddInteger(pattern, FC_SLANT, italic ? FC_SLANT_ITALIC : FC_SLANT_ROMAN);
	FcPatternAddBool(pattern, FC_COLOR, color);
	FcPatternAddBool(pattern, FC_VARIABLE, FcFalse); // 可变字体返回预设的样式，编号里已经包含粗细
	if (language) FcPatternAddString(pattern, FC_LANG, (const FcChar8 *)language);
	return pattern;
}

// 找到最合适的字体。codepoint 不为 0 时，必须包含这个字。italic 为真时，必须真的是斜体。
static bool match_font(FcPattern *pattern, Uint32 codepoint, bool italic, SystemFont *font) {
	FcConfigSubstitute(NULL, pattern, FcMatchPattern);
	FcDefaultSubstitute(pattern);
	FcResult result;
	FcPattern *match = FcFontMatch(NULL, pattern, &result);
	FcChar8 *path = NULL, *family = NULL;
	FcCharSet *characters = NULL;
	*font = (SystemFont){0};
	bool ok = match && FcPatternGetString(match, FC_FILE, 0, &path) == FcResultMatch &&
		SDL_strlcpy(font->path, (const char *)path, sizeof font->path) < sizeof font->path;
	if (ok && FcPatternGetString(match, FC_FAMILY, 0, &family) == FcResultMatch)
		SDL_strlcpy(font->family, (const char *)family, sizeof font->family);
	if (ok) FcPatternGetInteger(match, FC_INDEX, 0, &font->index);
	int slant = 0;
	if (ok && italic) ok = FcPatternGetInteger(match, FC_SLANT, 0, &slant) == FcResultMatch && slant != FC_SLANT_ROMAN;
	if (ok && codepoint) {
		ok = FcPatternGetCharSet(match, FC_CHARSET, 0, &characters) == FcResultMatch && FcCharSetHasChar(characters, codepoint);
	}
	if (match) FcPatternDestroy(match);
	return ok;
}

bool system_text_get_font(SystemFontRole role, FontWeight weight, int order, SystemFont *font) {
	if (order > 0) return false; // fontconfig 已经考虑了所有安装的字体
	const char *language, *family = find_role(role, &language);
	bool italic = role == SYSTEM_FONT_ITALIC || role == SYSTEM_FONT_MONOSPACED_ITALIC;
	FcPattern *pattern = create_pattern(family, language, weight, italic, role == SYSTEM_FONT_EMOJI);
	Uint32 required = role == SYSTEM_FONT_EMOJI ? 0x1F600 : role == SYSTEM_FONT_CHINESE ? 0x4E2D : 0;
	bool ok = pattern && match_font(pattern, required, italic, font);
	if (pattern) FcPatternDestroy(pattern);
	return ok;
}

bool system_text_find_font(Uint32 codepoint, FontWeight weight, SystemFont *font) {
	FcPattern *pattern = create_pattern("sans-serif", NULL, weight, false, false);
	FcCharSet *characters = FcCharSetCreate();
	bool ok = pattern && characters && FcCharSetAddChar(characters, codepoint) &&
		FcPatternAddCharSet(pattern, FC_CHARSET, characters) && match_font(pattern, codepoint, false, font);
	if (characters) FcCharSetDestroy(characters);
	if (pattern) FcPatternDestroy(pattern);
	return ok;
}

void system_text_quit(void) {
	system_text_quit_icu();
}

char *system_text_decode(const char *bytes, size_t length, int codepage) {
	char name[16], *copy = SDL_malloc(length + 1), *text = NULL;
	SDL_snprintf(name, sizeof name, codepage == 10000 ? "MACINTOSH" : codepage == 65001 ? "UTF-8" : "CP%d", codepage);
	if (copy) {
		SDL_memcpy(copy, bytes, length);
		copy[length] = 0;
		text = SDL_iconv_string("UTF-8", name, copy, length + 1);
	}
	SDL_free(copy);
	return text;
}
