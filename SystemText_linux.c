// Linux 上由 fontconfig 选择字体，与 GTK、Qt 程序使用相同的设置。
#include "SystemText.h"
#include <fontconfig/fontconfig.h>

static const char *find_role(SystemFontRole role, const char **language) {
	*language = role == SYSTEM_FONT_CHINESE ? "zh-cn" : role == SYSTEM_FONT_EMOJI ? "und-zsye" : NULL;
	return role == SYSTEM_FONT_EMOJI ? "emoji" : "sans-serif";
}

static FcPattern *create_pattern(const char *family, const char *language, FontWeight weight, bool color) {
	FcPattern *pattern = FcPatternCreate();
	if (!pattern) return NULL;
	FcPatternAddString(pattern, FC_FAMILY, (const FcChar8 *)family);
	FcPatternAddInteger(pattern, FC_WEIGHT, weight == FONT_WEIGHT_BOLD ? FC_WEIGHT_BOLD
		: weight == FONT_WEIGHT_LIGHT ? FC_WEIGHT_LIGHT : FC_WEIGHT_REGULAR);
	FcPatternAddInteger(pattern, FC_SLANT, FC_SLANT_ROMAN);
	FcPatternAddBool(pattern, FC_COLOR, color);
	FcPatternAddBool(pattern, FC_VARIABLE, FcFalse); // 可变字体返回预设的样式，编号里已经包含粗细
	if (language) FcPatternAddString(pattern, FC_LANG, (const FcChar8 *)language);
	return pattern;
}

// 找到最合适的字体。codepoint 不为 0 时，必须包含这个字。
static bool match_font(FcPattern *pattern, Uint32 codepoint, SystemFont *font) {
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
	if (ok && codepoint) {
		ok = FcPatternGetCharSet(match, FC_CHARSET, 0, &characters) == FcResultMatch && FcCharSetHasChar(characters, codepoint);
	}
	if (match) FcPatternDestroy(match);
	return ok;
}

bool system_text_get_font(SystemFontRole role, FontWeight weight, int order, SystemFont *font) {
	if (order > 0) return false; // fontconfig 已经考虑了所有安装的字体
	const char *language, *family = find_role(role, &language);
	FcPattern *pattern = create_pattern(family, language, weight, role == SYSTEM_FONT_EMOJI);
	bool ok = pattern && match_font(pattern, role == SYSTEM_FONT_EMOJI ? 0x1F600 : role == SYSTEM_FONT_CHINESE ? 0x4E2D : 0, font);
	if (pattern) FcPatternDestroy(pattern);
	return ok;
}

bool system_text_find_font(Uint32 codepoint, FontWeight weight, SystemFont *font) {
	FcPattern *pattern = create_pattern("sans-serif", NULL, weight, false);
	FcCharSet *characters = FcCharSetCreate();
	bool ok = pattern && characters && FcCharSetAddChar(characters, codepoint) &&
		FcPatternAddCharSet(pattern, FC_CHARSET, characters) && match_font(pattern, codepoint, font);
	if (characters) FcCharSetDestroy(characters);
	if (pattern) FcPatternDestroy(pattern);
	return ok;
}

void system_text_quit(void) {
	system_text_quit_icu();
}
