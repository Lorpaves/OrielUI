#include "Font.h"
#include <limits.h>
#include <stdlib.h>

FontManager *font_manager;

static const char LATIN_FONT[] = "/System/Library/Fonts/Helvetica.ttc";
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
	return font;
}

// 一个字体文件包含多种粗细，选用最接近的非斜体。
static TTF_Font *open_weight(const char *path, float size, FontWeight weight) {
	const int target = weight == FONT_WEIGHT_BOLD ? 700 : weight == FONT_WEIGHT_LIGHT ? 300 : 400;
	TTF_Font *best = NULL;
	int best_diff = INT_MAX;
	for (int face = 0, count = 1; face < count; face++) {
		TTF_Font *font = open_face(path, size, face);
		if (!font) break;
		count = TTF_GetNumFontFaces(font);
		int diff = SDL_abs(TTF_GetFontWeight(font) - target);
		if (!(TTF_GetFontStyle(font) & TTF_STYLE_ITALIC) && diff < best_diff) {
			TTF_CloseFont(best);
			best = font;
			best_diff = diff;
		} else {
			TTF_CloseFont(font);
		}
	}
	return best;
}

static void close_set(FontSet *set) {
	TTF_CloseFont(set->base);
	for (int i = 0; i < FONT_FALLBACK_COUNT; i++) TTF_CloseFont(set->fallbacks[i]);
	free(set);
}

// 同样粗细的字体共用已经打开的文件，只有字号不同。
static FontSet *create_set(float size, FontWeight weight) {
	FontSet *set = calloc(1, sizeof *set);
	if (!set) return NULL;
	set->size = size;
	set->weight = weight;
	set_emoji_metrics(set);
	const FontSet *source = font_manager->sets;
	while (source && source->weight != weight) source = source->next;

	if (source) {
		set->base = TTF_CopyFont(source->base);
		if (!set->base || !TTF_SetFontSize(set->base, size)) goto fail;
		TTF_ClearFallbackFonts(set->base);
		if (source->fallbacks[0]) {
			set->fallbacks[0] = TTF_CopyFont(source->fallbacks[0]);
			if (!set->fallbacks[0] || !TTF_SetFontSize(set->fallbacks[0], size)) goto fail;
		}
	} else {
		set->base = open_weight(LATIN_FONT, size, weight);
		if (!set->base) goto fail;
		// Helvetica 缺少汉字和 emoji。布局和绘制都使用同一个回退顺序。
		set->fallbacks[0] = open_weight("/System/Library/Fonts/Hiragino Sans GB.ttc", size, weight);
		if (!set->fallbacks[0]) {
			set->fallbacks[0] = TTF_OpenFont(weight == FONT_WEIGHT_BOLD
				? "/System/Library/Fonts/STHeiti Medium.ttc" : "/System/Library/Fonts/STHeiti Light.ttc", size);
		}
	}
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

const FontSet *font_manager_find_set(const TTF_Font *font) {
	for (const FontSet *set = font_manager ? font_manager->sets : NULL; set; set = set->next) {
		if (set->base == font) return set;
	}
	return NULL;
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
	font_manager->latin = TTF_OpenFont(LATIN_FONT, 16.0f);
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
	TTF_CloseFont(font_manager->latin);
	free(font_manager);
	font_manager = NULL;
	TTF_Quit();
}
