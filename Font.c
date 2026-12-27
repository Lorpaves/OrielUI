#include "Font.h"
#include "FontFile.h"
#include "SystemText.h"
#include <limits.h>
#include <stdlib.h>

FontManager *font_manager;

static const char SYSTEM_FONT[] = "/System/Library/Fonts/SFNS.ttf";
static const char LATIN_FONT[] = "/System/Library/Fonts/Helvetica.ttc"; // 没有系统界面字体时使用
static const char EMOJI_FONT[] = "/System/Library/Fonts/Apple Color Emoji.ttc";

// MARK: ---Bitmap---

// SDL_ttf 不缩放位图字体，并把它的字号当作档位下标（Apple Color Emoji 为 20、26、32、40… 像素），
// 直接传入字号会得到最大的一档。返回第 index 档的像素高度，超出最后一档时返回 0。
static int select_strike(TTF_Font *font, int index, int previous) {
	if (!TTF_SetFontSize(font, (float)index + 0.5f)) return 0;
	int height = TTF_GetFontAscent(font);
	return height == previous ? 0 : height;
}

bool font_set_bitmap_height(TTF_Font *font, float height) {
	int index = 0, current = 0;
	for (;; index++) {
		int next = select_strike(font, index, current);
		if (!next) break;
		current = next;
		if ((float)current >= height) return true;
	}
	return index > 0 && TTF_SetFontSize(font, (float)index - 0.5f);
}

// 与系统排版一致：16pt 及以下放大到 1.25 倍，其中 1/5 在基线以下。
// 24pt 及以上与字号相同，其中 1/8 在基线以下。中间线性过渡。
static void set_emoji_metrics(FontSet *set) {
	float size = set->size, height = size, below = size / 8;
	if (size <= 16) {
		height = size * 1.25f;
		below = size / 4;
	} else if (size < 24) {
		height = size / 2 + 12;
		below = 6 - size / 8;
	}
	set->emoji_height = SDL_max(1, (int)SDL_lroundf(height));
	set->emoji_below = (int)SDL_lroundf(below);
}

// MARK: ---Font Set---

static TTF_Font *open_face(const char *path, float size, int face) {
	SDL_PropertiesID props = SDL_CreateProperties();
	SDL_SetStringProperty(props, TTF_PROP_FONT_CREATE_FILENAME_STRING, path);
	SDL_SetFloatProperty(props, TTF_PROP_FONT_CREATE_SIZE_FLOAT, size);
	SDL_SetNumberProperty(props, TTF_PROP_FONT_CREATE_FACE_NUMBER, face);
	TTF_Font *font = TTF_OpenFontWithProperties(props);
	SDL_DestroyProperties(props);
	if (font && TTF_FontIsScalable(font)) TTF_SetFontHinting(font, TTF_HINTING_NONE);
	return font;
}

// 与系统的细体、常规体、粗体使用相同的数值。
static float get_weight_value(FontWeight weight) {
	return weight == FONT_WEIGHT_BOLD ? 700 : weight == FONT_WEIGHT_LIGHT ? 274.3f : 400;
}

// 一个字体文件包含多种粗细，选用最接近的非斜体。family 不为 NULL 时只使用名称相同的字体。
static TTF_Font *open_weight(const char *path, const char *family, float size, FontWeight weight, int *index) {
	const int target = weight == FONT_WEIGHT_BOLD ? 700 : weight == FONT_WEIGHT_LIGHT ? 300 : 400;
	TTF_Font *best = NULL;
	int best_diff = INT_MAX;
	for (int face = 0, count = 1; face < count; face++) {
		TTF_Font *font = open_face(path, size, face);
		if (!font) break;
		count = TTF_GetNumFontFaces(font);
		int diff = SDL_abs(TTF_GetFontWeight(font) - target);
		const char *name = TTF_GetFontFamilyName(font);
		bool matches = !family || (name && SDL_strcmp(name, family) == 0);
		if (matches && !(TTF_GetFontStyle(font) & TTF_STYLE_ITALIC) && diff < best_diff) {
			TTF_CloseFont(best);
			best = font;
			best_diff = diff;
			if (index) *index = face;
		} else {
			TTF_CloseFont(font);
		}
	}
	return best;
}

static TTF_Font *open_latin(float size, FontWeight weight) {
	TTF_Font *font = font_file_open_variable(SYSTEM_FONT, 0, size, get_weight_value(weight), true);
	return font ? font : open_weight(LATIN_FONT, NULL, size, weight, NULL);
}

// 系统显示中文时收紧字距，20pt 起换成更紧凑的标题样式。以下由实测得到，单位为字号的千分之一。
static float get_chinese_spacing(float size) {
	static const float table[][2] = {
		{11, -5.8f}, {13, -7.8f}, {16, -7.8f}, {17, -8.8f}, {19.9f, -8.8f},
		{20, -42.3f}, {22, -47.9f}, {28, -47.9f}, {32, -51.7f}, {40, -54.5f}, {48, -56.4f}
	};
	if (size <= table[0][0]) return table[0][1] / 1000;
	for (size_t i = 1; i < SDL_arraysize(table); i++) {
		const float *low = table[i - 1], *high = table[i];
		if (size <= high[0]) return (low[1] + (high[1] - low[1]) * (size - low[0]) / (high[0] - low[0])) / 1000;
	}
	return table[SDL_arraysize(table) - 1][1] / 1000;
}

// 优先使用苹方，系统没有安装时使用冬青黑体或黑体。
static bool find_chinese(FontFace *face, FontWeight weight) {
	static const char *const names[] = {"PingFangSC-Regular", "PingFangSC-Light", "PingFangSC-Semibold"};
	const char *paths[] = {NULL, "/System/Library/Fonts/Hiragino Sans GB.ttc", weight == FONT_WEIGHT_BOLD
		? "/System/Library/Fonts/STHeiti Medium.ttc" : "/System/Library/Fonts/STHeiti Light.ttc"};
	SystemFont found;
	if (system_text_find_named(names[weight], &found)) paths[0] = found.path;
	for (size_t i = 0; i < SDL_arraysize(paths); i++) {
		TTF_Font *font = paths[i] ? open_weight(paths[i], i ? NULL : found.family, 16, weight, &face->index) : NULL;
		if (!font) continue;
		TTF_CloseFont(font);
		face->path = SDL_strdup(paths[i]);
		return face->path != NULL;
	}
	return false;
}

static TTF_Font *open_chinese(float size, FontWeight weight) {
	FontFace *face = &font_manager->chinese[weight];
	if (!face->path && !find_chinese(face, weight)) return NULL;
	return font_file_open_spaced(face->path, face->index, size, get_chinese_spacing(size));
}

static void close_set(FontSet *set) {
	TTF_CloseFont(set->precise);
	TTF_CloseFont(set->precise_chinese);
	TTF_CloseFont(set->base);
	for (int i = 0; i < FONT_FALLBACK_COUNT; i++) TTF_CloseFont(set->fallbacks[i]);
	for (int i = 0; i < FONT_EXTRA_COUNT; i++) {
		TTF_CloseFont(set->precise_extras[i]);
		TTF_CloseFont(set->extras[i]);
	}
	free(set);
}

static FontSet *create_set(float size, FontWeight weight) {
	FontSet *set = calloc(1, sizeof *set);
	if (!set) return NULL;
	set->size = size;
	set->weight = weight;
	set_emoji_metrics(set);
	// 每个字号的字形和字距都不同，分别打开。布局和绘制都使用同一个回退顺序。
	set->base = open_latin(size, weight);
	if (!set->base) goto fail;
	set->fallbacks[0] = open_chinese(size, weight);
	const FontSet *first = font_manager->sets;
	if (!first) {
		set->fallbacks[1] = TTF_OpenFont(EMOJI_FONT, size);
	} else if (first->fallbacks[1]) {
		set->fallbacks[1] = TTF_CopyFont(first->fallbacks[1]);
		if (!set->fallbacks[1]) goto fail;
	}
	if (set->fallbacks[1] && !font_set_bitmap_height(set->fallbacks[1], (float)set->emoji_height)) goto fail;

	for (int i = 0; i < FONT_FALLBACK_COUNT; i++) {
		if (set->fallbacks[i] && !TTF_AddFallbackFont(set->base, set->fallbacks[i])) goto fail;
	}
	return set;

fail:
	close_set(set);
	return NULL;
}

TTF_Font *font_manager_get_font(float size, FontWeight weight) {
	if (!font_manager_init()) return NULL;
	if (!(size > 0)) {
		SDL_SetError("Invalid font size");
		return NULL;
	}
	for (FontSet *set = font_manager->sets; set; set = set->next) {
		if (set->size == size && set->weight == weight) return set->base;
	}
	FontSet *set = create_set(size, weight);
	if (!set) return NULL;
	set->next = font_manager->sets;
	font_manager->sets = set;
	return set->base;
}

FontSet *font_manager_find_set(const TTF_Font *font) {
	for (FontSet *set = font_manager ? font_manager->sets : NULL; set; set = set->next) {
		if (set->base == font) return set;
	}
	return NULL;
}

// MARK: ---Other Languages---

bool font_has_text_glyph(const FontSet *set, Uint32 cp) {
	return TTF_FontHasGlyph(font_manager->latin, cp) || (set->fallbacks[0] && TTF_FontHasGlyph(set->fallbacks[0], cp));
}

// 打开 faces 中的第 index 种字体。其他字号已经打开过时共用同一个文件。
static TTF_Font *open_extra(const FontSet *set, int index) {
	const FontFace *face = &font_manager->faces[index];
	if (face->variable) {
		return font_file_open_variable(face->path, face->index, set->size, get_weight_value(face->weight), face->optical);
	}
	for (const FontSet *other = font_manager->sets; other; other = other->next) {
		if (!other->extras[index]) continue;
		TTF_Font *font = TTF_CopyFont(other->extras[index]);
		if (font && TTF_SetFontSize(font, set->size)) return font;
		TTF_CloseFont(font);
		return NULL;
	}
	return open_face(face->path, set->size, face->index);
}

int font_set_find_extra(FontSet *set, Uint32 cp) {
	SystemFont found;
	if (!system_text_find_font(cp, set->weight, &found) || SDL_strcmp(found.path, EMOJI_FONT) == 0) return 0;
	FontManager *manager = font_manager;
	int index = 0;
	for (; index < manager->face_count; index++) {
		const FontFace *face = &manager->faces[index];
		if (face->weight == set->weight && !SDL_strcmp(face->path, found.path) && !SDL_strcmp(face->family, found.family)) break;
	}
	if (index == manager->face_count) {
		if (index == FONT_EXTRA_COUNT) return 0;
		FontFace face = {.weight = set->weight, .optical = found.optical};
		TTF_Font *font = open_weight(found.path, found.family, set->size, set->weight, &face.index);
		if (!font) font = open_weight(found.path, NULL, set->size, set->weight, &face.index);
		if (!font) return 0;
		TTF_Font *variable = font_file_open_variable(found.path, face.index, set->size,
			get_weight_value(set->weight), face.optical);
		if (variable) {
			TTF_CloseFont(font);
			font = variable;
			face.variable = true;
		}
		face.path = SDL_strdup(found.path);
		face.family = SDL_strdup(found.family);
		if (!face.path || !face.family) {
			SDL_free(face.path);
			SDL_free(face.family);
			TTF_CloseFont(font);
			return 0;
		}
		manager->faces[manager->face_count++] = face;
		set->extras[index] = font;
	}
	if (!set->extras[index]) set->extras[index] = open_extra(set, index);
	return set->extras[index] && TTF_FontHasGlyph(set->extras[index], cp) ? index + 1 : 0;
}

// MARK: ---Precise---

static TTF_Font *open_precise(TTF_Font *source, float size) {
	TTF_Font *font = source ? TTF_CopyFont(source) : NULL;
	if (!font || TTF_SetFontSize(font, size * FONT_PRECISION)) return font;
	TTF_CloseFont(font);
	return NULL;
}

TTF_Font *font_set_get_precise(FontSet *set, int extra) {
	if (extra) {
		TTF_Font **font = &set->precise_extras[extra - 1];
		if (!*font) *font = open_precise(set->extras[extra - 1], set->size);
		return *font;
	}
	if (!set->precise) {
		set->precise = open_precise(set->base, set->size);
		if (!set->precise) return NULL;
		TTF_ClearFallbackFonts(set->precise);
		set->precise_chinese = open_precise(set->fallbacks[0], set->size);
		if (set->precise_chinese) TTF_AddFallbackFont(set->precise, set->precise_chinese);
	}
	return set->precise;
}

// MARK: ---LifeCycle---

bool font_manager_init(void) {
	if (font_manager) return true;
	if (!TTF_Init()) return false;

	font_manager = calloc(1, sizeof *font_manager);
	if (!font_manager) {
		TTF_Quit();
		return SDL_OutOfMemory();
	}
	font_manager->latin = open_latin(16, FONT_WEIGHT_REGULAR);
	if (!font_manager->latin) {
		font_manager_deinit();
		return false;
	}
	return true;
}

void font_manager_deinit(void) {
	if (!font_manager) return;
	for (FontSet *set = font_manager->sets; set;) {
		FontSet *next = set->next;
		close_set(set);
		set = next;
	}
	for (int i = 0; i < font_manager->face_count; i++) {
		SDL_free(font_manager->faces[i].path);
		SDL_free(font_manager->faces[i].family);
	}
	for (size_t i = 0; i < SDL_arraysize(font_manager->chinese); i++) SDL_free(font_manager->chinese[i].path);
	TTF_CloseFont(font_manager->latin);
	free(font_manager);
	font_manager = NULL;
	TTF_Quit();
}
