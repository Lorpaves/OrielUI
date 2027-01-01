// Windows 自带的字体名称固定，按顺序查找第一个包含所需文字的字体。
#include "SystemText.h"
#include "FontAccess.h"
#include <SDL3_ttf/SDL_ttf.h>
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

static bool set_path(SystemFont *font, const char *name, int index) {
	const char *root = SDL_getenv("SystemRoot");
	*font = (SystemFont){.index = index};
	int length = SDL_snprintf(font->path, sizeof font->path, "%s\\Fonts\\%s", root ? root : "C:\\Windows", name);
	return length > 0 && (size_t)length < sizeof font->path;
}

bool system_text_get_font(SystemFontRole role, FontWeight weight, int order, SystemFont *font) {
	// 依次为常规、细体、粗体
	static const char *const interface_fonts[][3] = {
		{"segoeui.ttf", "segoeuil.ttf", "segoeuib.ttf"}, {"tahoma.ttf", "tahoma.ttf", "tahomabd.ttf"},
		{"arial.ttf", "arial.ttf", "arialbd.ttf"}
	};
	static const char *const chinese_fonts[][3] = {
		{"msyh.ttc", "msyhl.ttc", "msyhbd.ttc"}, {"Deng.ttf", "Dengl.ttf", "Dengb.ttf"},
		{"simhei.ttf", "simhei.ttf", "simhei.ttf"}, {"simsun.ttc", "simsun.ttc", "simsun.ttc"}
	};
	static const char *const styled_fonts[][3] = { // 依次为斜体、等宽、等宽斜体
		{"segoeuii.ttf", "seguili.ttf", "segoeuiz.ttf"}, {"consola.ttf", "consola.ttf", "consolab.ttf"},
		{"consolai.ttf", "consolai.ttf", "consolaz.ttf"}
	};
	if (order < 0) return false;
	switch (role) {
		case SYSTEM_FONT_ITALIC:
		case SYSTEM_FONT_MONOSPACED:
		case SYSTEM_FONT_MONOSPACED_ITALIC:
			return order == 0 && set_path(font, styled_fonts[role - SYSTEM_FONT_ITALIC][weight], 0);
		case SYSTEM_FONT_INTERFACE:
			return order < (int)SDL_arraysize(interface_fonts) && set_path(font, interface_fonts[order][weight], 0);
		case SYSTEM_FONT_CHINESE:
			return order < (int)SDL_arraysize(chinese_fonts) && set_path(font, chinese_fonts[order][weight], 0);
		case SYSTEM_FONT_EMOJI:
			return order == 0 && set_path(font, "seguiemj.ttf", 0);
		case SYSTEM_FONT_ROLE_COUNT: break;
	}
	return false;
}

// 其他语言的字体，依次为常规和粗体。细体与常规相同。
static const char *const language_fonts[][2] = {
	{"segoeui.ttf", "segoeuib.ttf"},   // 阿拉伯文、希伯来文、亚美尼亚文、格鲁吉亚文
	{"malgun.ttf", "malgunbd.ttf"},    // 韩文
	{"YuGothR.ttc", "YuGothB.ttc"},    // 日文
	{"LeelawUI.ttf", "LeelaUIb.ttf"},  // 泰文、老挝文、高棉文
	{"Nirmala.ttc", "Nirmala.ttc"},    // 印度各语言，较早的系统为下面两个文件
	{"Nirmala.ttf", "NirmalaB.ttf"},
	{"mmrtext.ttf", "mmrtextb.ttf"},   // 缅甸文
	{"himalaya.ttf", "himalaya.ttf"},  // 藏文
	{"monbaiti.ttf", "monbaiti.ttf"},  // 蒙古文
	{"ebrima.ttf", "ebrimabd.ttf"},    // 非洲各语言
	{"gadugi.ttf", "gadugib.ttf"},     // 切罗基文
	{"msyi.ttf", "msyi.ttf"},          // 彝文
	{"seguisym.ttf", "seguisym.ttf"},  // 符号
	{"msyh.ttc", "msyhbd.ttc"},
	{"msjh.ttc", "msjhbd.ttc"},        // 繁体中文
	{"simsunb.ttf", "simsunb.ttf"},    // 生僻汉字
	{"tahoma.ttf", "tahomabd.ttf"},
	{"arial.ttf", "arialbd.ttf"}
};

// 只用来查询包含哪些字，首次用到时打开。
static struct {
	bool tried;
	TTF_Font *font;
} opened[SDL_arraysize(language_fonts)];

bool system_text_find_font(Uint32 codepoint, FontWeight weight, SystemFont *font) {
	for (size_t i = 0; i < SDL_arraysize(language_fonts); i++) {
		if (!opened[i].tried) {
			opened[i].tried = true;
			if (set_path(font, language_fonts[i][0], 0)) opened[i].font = font_open_path(font->path, 16);
		}
		if (!opened[i].font || !TTF_FontHasGlyph(opened[i].font, codepoint)) continue;
		return set_path(font, language_fonts[i][weight == FONT_WEIGHT_BOLD], 0);
	}
	return false;
}

void system_text_quit(void) {
	for (size_t i = 0; i < SDL_arraysize(opened); i++) {
		font_close(opened[i].font);
		opened[i].font = NULL;
		opened[i].tried = false;
	}
	system_text_quit_icu();
}

char *system_text_decode(const char *bytes, size_t length, int codepage) {
	const int count = MultiByteToWideChar((UINT)codepage, 0, bytes, (int)length, NULL, 0);
	wchar_t *wide = count > 0 ? SDL_malloc(((size_t)count + 1) * sizeof *wide) : NULL;
	if (!wide) return NULL;
	MultiByteToWideChar((UINT)codepage, 0, bytes, (int)length, wide, count);
	wide[count] = 0;
	char *text = SDL_iconv_string("UTF-8", "UTF-16LE", (const char *)wide, ((size_t)count + 1) * sizeof *wide);
	SDL_free(wide);
	return text;
}
