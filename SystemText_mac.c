#include "SystemText.h"
#include <CoreText/CoreText.h>

static bool describe_font(CTFontRef font, SystemFont *result) {
	result->index = -1;
	CFURLRef url = CTFontCopyAttribute(font, kCTFontURLAttribute);
	CFStringRef family = CTFontCopyName(font, kCTFontFamilyNameKey);
	bool ok = url && family &&
		CFURLGetFileSystemRepresentation(url, true, (UInt8 *)result->path, sizeof result->path) &&
		CFStringGetCString(family, result->family, sizeof result->family, kCFStringEncodingUTF8);
	if (url) CFRelease(url);
	if (family) CFRelease(family);

	// 系统只对部分语言随字号调整字形，此时会单独指定 opsz。
	CFDictionaryRef variation = CTFontCopyVariation(font);
	uint32_t tag = 'opsz';
	CFNumberRef key = CFNumberCreate(NULL, kCFNumberSInt32Type, &tag);
	result->optical = variation && CFDictionaryContainsKey(variation, key);
	CFRelease(key);
	if (variation) CFRelease(variation);
	return ok;
}

// 系统界面字体，后面跟着系统为各种语言准备的字体。
static CTFontRef create_interface_font(FontWeight weight) {
	CTFontRef font = CTFontCreateUIFontForLanguage(kCTFontUIFontSystem, 16, NULL);
	if (!font || weight == FONT_WEIGHT_REGULAR) return font;
	float value = weight == FONT_WEIGHT_BOLD ? 0.4f : -0.4f; // 与 NSFontWeightBold、NSFontWeightLight 相同
	CFNumberRef number = CFNumberCreate(NULL, kCFNumberFloatType, &value);
	CFDictionaryRef traits = CFDictionaryCreate(NULL, (const void *[]){kCTFontWeightTrait}, (const void *[]){number}, 1,
		&kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
	CFDictionaryRef attributes = CFDictionaryCreate(NULL, (const void *[]){kCTFontTraitsAttribute}, (const void *[]){traits}, 1,
		&kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
	CTFontDescriptorRef descriptor = CTFontDescriptorCreateWithAttributes(attributes);
	CTFontRef weighted = CTFontCreateCopyWithAttributes(font, 16, NULL, descriptor);
	CFRelease(descriptor);
	CFRelease(attributes);
	CFRelease(traits);
	CFRelease(number);
	if (!weighted) return font;
	CFRelease(font);
	return weighted;
}

static bool find_named(const char *name, SystemFont *result) {
	CFStringRef string = CFStringCreateWithCString(NULL, name, kCFStringEncodingUTF8);
	CTFontRef font = string ? CTFontCreateWithName(string, 16, NULL) : NULL;
	CFStringRef actual = font ? CTFontCopyPostScriptName(font) : NULL;
	// 没有安装时系统会返回其他字体。
	bool ok = actual && CFEqual(actual, string) && describe_font(font, result);
	if (actual) CFRelease(actual);
	if (font) CFRelease(font);
	if (string) CFRelease(string);
	return ok;
}

bool system_text_get_font(SystemFontRole role, FontWeight weight, int order, SystemFont *font) {
	static const char *const chinese[] = {"PingFangSC-Regular", "PingFangSC-Light", "PingFangSC-Semibold"};
	const char *path = NULL;
	*font = (SystemFont){.index = -1};
	switch (role) {
		case SYSTEM_FONT_INTERFACE:
			if (order == 0) {
				path = "/System/Library/Fonts/SFNS.ttf";
				font->index = 0;
				font->optical = true;
			} else if (order == 1) {
				path = "/System/Library/Fonts/Helvetica.ttc";
			}
			break;
		case SYSTEM_FONT_ITALIC:
		case SYSTEM_FONT_MONOSPACED:
		case SYSTEM_FONT_MONOSPACED_ITALIC:
			if (order) break;
			path = role == SYSTEM_FONT_ITALIC ? "/System/Library/Fonts/SFNSItalic.ttf"
				: role == SYSTEM_FONT_MONOSPACED ? "/System/Library/Fonts/SFNSMono.ttf" : "/System/Library/Fonts/SFNSMonoItalic.ttf";
			font->index = 0;
			font->optical = true;
			break;
		case SYSTEM_FONT_CHINESE:
			// 优先使用苹方，没有安装时使用冬青黑体或黑体。
			// FreeType 2.15 打开苹方（hvgl 格式）时会忽略粗细，所以各种粗细目前显示得一样。
			if (order == 0) {
				if (find_named(chinese[weight], font)) return true;
				order++;
			}
			if (order == 1) path = "/System/Library/Fonts/Hiragino Sans GB.ttc";
			else if (order == 2) path = weight == FONT_WEIGHT_BOLD
				? "/System/Library/Fonts/STHeiti Medium.ttc" : "/System/Library/Fonts/STHeiti Light.ttc";
			break;
		case SYSTEM_FONT_EMOJI:
			if (order == 0) path = "/System/Library/Fonts/Apple Color Emoji.ttc";
			font->index = 0;
			break;
		case SYSTEM_FONT_ROLE_COUNT: break;
	}
	return path && SDL_strlcpy(font->path, path, sizeof font->path) < sizeof font->path;
}

void system_text_quit(void) {
}

bool system_text_find_font(Uint32 codepoint, FontWeight weight, SystemFont *result) {
	UniChar units[2];
	CFIndex count = CFStringGetSurrogatePairForLongCharacter(codepoint, units) ? 2 : 1;
	CTFontRef base = create_interface_font(weight);
	CFStringRef text = CFStringCreateWithCharacters(NULL, units, count);
	CTFontRef font = base && text ? CTFontCreateForString(base, text, CFRangeMake(0, count)) : NULL;

	bool ok = false;
	CGGlyph glyphs[2];
	// 没有字体支持时，系统返回只会画方框的 LastResort。
	CFStringRef postscript = font ? CTFontCopyPostScriptName(font) : NULL;
	if (postscript && !CFStringHasSuffix(postscript, CFSTR("LastResort")) &&
	    CTFontGetGlyphsForCharacters(font, units, glyphs, count)) ok = describe_font(font, result);
	if (postscript) CFRelease(postscript);
	if (font) CFRelease(font);
	if (text) CFRelease(text);
	if (base) CFRelease(base);
	return ok;
}

bool system_text_find_words(const char *text, size_t length, TextBoundary boundary,
	void (*found)(void *context, size_t start, size_t end), void *context) {
	CFStringRef string = CFStringCreateWithBytes(NULL, (const UInt8 *)text, (CFIndex)length, kCFStringEncodingUTF8, false);
	if (!string) return false;
	CFStringTokenizerRef tokenizer = CFStringTokenizerCreate(NULL, string, CFRangeMake(0, CFStringGetLength(string)),
		boundary == TEXT_BOUNDARY_WORD ? kCFStringTokenizerUnitWordBoundary : kCFStringTokenizerUnitLineBreak, NULL);
	const char *p = text;
	CFIndex position = 0; // p 对应的 UTF-16 位置
	CFStringTokenizerTokenType type;
	while (tokenizer && (type = CFStringTokenizerAdvanceToNextToken(tokenizer)) != kCFStringTokenizerTokenNone) {
		if (boundary == TEXT_BOUNDARY_WORD && type & kCFStringTokenizerTokenHasNonLettersMask) continue; // 空格和标点
		CFRange range = CFStringTokenizerGetCurrentTokenRange(tokenizer);
		size_t bounds[2];
		for (int i = 0; i < 2; i++) {
			CFIndex target = range.location + (i ? range.length : 0);
			while (position < target && length) position += SDL_StepUTF8(&p, &length) > 0xFFFF ? 2 : 1;
			bounds[i] = (size_t)(p - text);
		}
		found(context, bounds[0], bounds[1]);
	}
	if (tokenizer) CFRelease(tokenizer);
	CFRelease(string);
	return true;
}
