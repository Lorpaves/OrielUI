#include "Font.h"
#include "FontFile.h"
#include "TextLayoutWorker.h"
#include "Platform/FontAccess.h"
#include "Platform/SystemText.h"
#include <float.h>
#include <limits.h>
#include <stdlib.h>

FONT_THREAD_LOCAL FontManager *font_manager;

// MARK: ---Bitmap---

// SDL_ttf 不缩放位图字体，并把它的字号当作档位下标（Apple Color Emoji 为 20、26、32、40… 像素），
// 直接传入字号会得到最大的一档。返回第 index 档的像素高度，超出最后一档时返回 0。
static int select_strike(TTF_Font *font, int index, int previous) {
	if (!TTF_SetFontSize(font, (float)index + 0.5f)) return 0;
	int height = TTF_GetFontAscent(font);
	return height == previous ? 0 : height;
}

bool font_set_bitmap_height(TTF_Font *font, float height) {
	if (TTF_FontIsScalable(font)) return TTF_SetFontSize(font, height);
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
	float size = set->spec.size, height = size, below = size / 8;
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
	TTF_Font *font = font_open(props);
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
		if (family && !font_file_has_family(path, face, family, &count)) continue; // 苹方的文件中有 32 种字体
		TTF_Font *font = font_file_open_spaced(path, face, size, 0);
		if (!font) break;
		count = TTF_GetNumFontFaces(font);
		int diff = SDL_abs(TTF_GetFontWeight(font) - target);
		const char *name = TTF_GetFontFamilyName(font);
		bool matches = !family || (name && SDL_strcmp(name, family) == 0);
		if (matches && !(TTF_GetFontStyle(font) & TTF_STYLE_ITALIC) && diff < best_diff) {
			font_close(best);
			best = font;
			best_diff = diff;
			if (index) *index = face;
		} else {
			font_close(font);
		}
	}
	return best;
}

// 系统显示中文时收紧字距，20pt 起换成更紧凑的标题样式。以下由 macOS 实测得到，单位为字号的千分之一。
// 其他平台按字体本来的宽度显示。
static float get_chinese_spacing(float size) {
#ifdef SDL_PLATFORM_APPLE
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
#else
	(void)size;
	return 0;
#endif
}

// 打开 face，每个字的宽度增加字号的 spacing 倍。weight 为 0 时使用 face 自己的粗细，不为 0 而字体不支持时返回 NULL。
static TTF_Font *open_found_face(const FontFace *face, float size, float spacing, float weight) {
	if (weight > 0 && !face->variable) return NULL;
	if (face->variable) {
		if (weight <= 0) weight = get_weight_value(face->weight);
		return font_file_open_variable(face->path, face->index, size, weight, face->optical, spacing);
	}
	return spacing != 0 ? font_file_open_spaced(face->path, face->index, size, spacing) : open_face(face->path, size, face->index);
}

// 确认 found 可以打开，并填写 face。系统只给出名称时，在文件中查找最接近的粗细。
static bool resolve_face(FontFace *face, const SystemFont *found, FontWeight weight) {
	*face = (FontFace){.weight = weight, .index = found->index, .optical = found->optical};
	const char *family = found->family[0] ? found->family : NULL;
	TTF_Font *font = NULL;
	if (found->index >= 0) {
		font = open_face(found->path, 16, found->index);
	} else {
		font = open_weight(found->path, family, 16, weight, &face->index);
		if (!font && family) font = open_weight(found->path, NULL, 16, weight, &face->index);
	}
	if (!font) return false;
	font_close(font);
	// 编号的高 16 位是可变字体预设的样式，由系统选定时直接使用。
	if (face->index >> 16 == 0) {
		font = font_file_open_variable(found->path, face->index, 16, get_weight_value(weight), found->optical, 0);
		face->variable = font != NULL;
		font_close(font);
	}
	face->path = SDL_strdup(found->path);
	face->family = SDL_strdup(found->family);
	if (face->path && face->family) return true;
	SDL_free(face->path);
	SDL_free(face->family);
	*face = (FontFace){0};
	return false;
}

// 系统界面使用的字体，没有安装时返回 NULL。
static const FontFace *get_system_face(SystemFontRole role, FontWeight weight) {
	FontManager *manager = font_manager;
	FontFace *face = &manager->system_faces[role][role == SYSTEM_FONT_EMOJI ? FONT_WEIGHT_REGULAR : weight];
	SystemFont found;
	for (int order = 0; !face->path && !face->missing; order++) {
		if (!system_text_get_font(role, weight, order, &found)) face->missing = true;
		else resolve_face(face, &found, weight);
	}
	return face->path ? face : NULL;
}

// weight 的含义与 open_found_face 相同。
static TTF_Font *open_system_font(SystemFontRole role, FontSpec spec, float weight) {
	const FontFace *face = get_system_face(role, spec.weight);
	if (!face) return NULL;
	float spacing = spec.tracking / spec.size;
	if (role == SYSTEM_FONT_CHINESE) spacing += get_chinese_spacing(spec.size);
	return open_found_face(face, spec.size, role == SYSTEM_FONT_EMOJI ? 0 : spacing, weight);
}

static TTF_Font *open_base(FontSpec spec, float weight) {
	SystemFontRole role = spec.monospaced ? SYSTEM_FONT_MONOSPACED : SYSTEM_FONT_INTERFACE;
	if (!get_system_face(role, spec.weight)) role = SYSTEM_FONT_INTERFACE;
	SystemFontRole italic = spec.monospaced ? SYSTEM_FONT_MONOSPACED_ITALIC : SYSTEM_FONT_ITALIC;
	bool slanted = spec.italic && !get_system_face(italic, spec.weight);
	TTF_Font *font = open_system_font(spec.italic && !slanted ? italic : role, spec, weight);
	if (font && slanted) TTF_SetFontStyle(font, TTF_STYLE_ITALIC); // 没有斜体的字体，由直立的倾斜得到
	return font;
}

// 笔画的大小由字体决定，按 😀 的实际大小换算，让各种 emoji 字体显示得一样大。
static bool set_emoji_size(TTF_Font *font, float height) {
	if (!TTF_FontIsScalable(font)) return font_set_bitmap_height(font, height);
	int left, right, bottom, top, advance;
	if (!TTF_SetFontSize(font, height * 8) ||
	    !TTF_GetGlyphMetrics(font, 0x1F600, &left, &right, &bottom, &top, &advance)) return false;
	// 有的字体只有彩色图层，本身的轮廓为空，这时使用字宽。
	int longest = SDL_max(right - left, top - bottom);
	float size = (float)(longest > 0 ? longest : advance) / 8;
	return TTF_SetFontSize(font, size > 0 ? height * height / size : height);
}

static void close_set(FontSet *set) {
	font_close(set->precise);
	font_close(set->precise_chinese);
	font_close(set->base);
	for (int i = 0; i < FONT_FALLBACK_COUNT; i++) font_close(set->fallbacks[i]);
	for (int i = 0; i < FONT_EXTRA_COUNT; i++) {
		font_close(set->precise_extras[i]);
		font_close(set->extras[i]);
	}
	free(set);
}

static FontSet *create_set(FontSpec spec) {
	FontSet *set = calloc(1, sizeof *set);
	if (!set) return NULL;
	set->spec = spec;
	set_emoji_metrics(set);
	// 每个字号的字形和字距都不同，分别打开。布局和绘制都使用同一个回退顺序。
	set->base = open_base(spec, 0);
	if (!set->base) goto fail;
	set->fallbacks[0] = open_system_font(SYSTEM_FONT_CHINESE, spec, 0);
	const FontSet *first = font_manager->sets;
	if (!first) {
		set->fallbacks[1] = open_system_font(SYSTEM_FONT_EMOJI, spec, 0);
	} else if (first->fallbacks[1]) {
		set->fallbacks[1] = font_copy(first->fallbacks[1]);
		if (!set->fallbacks[1]) goto fail;
	}
	if (set->fallbacks[1] && !set_emoji_size(set->fallbacks[1], (float)set->emoji_height)) goto fail;

	for (int i = 0; i < FONT_FALLBACK_COUNT; i++) {
		if (set->fallbacks[i] && !TTF_AddFallbackFont(set->base, set->fallbacks[i])) goto fail;
	}
	return set;

fail:
	close_set(set);
	return NULL;
}

TTF_Font *font_manager_get_font(float size, FontWeight weight) {
	return font_manager_get_styled_font((FontSpec){.size = size, .weight = weight});
}

static bool is_same_spec(const FontSpec *a, const FontSpec *b) {
	return a->size == b->size && a->weight == b->weight && a->italic == b->italic &&
		a->monospaced == b->monospaced && a->tracking == b->tracking;
}

TTF_Font *font_manager_get_styled_font(FontSpec spec) {
	if (!font_manager_init()) return NULL;
	if (!(spec.size > 0)) {
		SDL_SetError("Invalid font size");
		return NULL;
	}
	for (FontSet *set = font_manager->sets; set; set = set->next) {
		if (is_same_spec(&set->spec, &spec)) return set->base;
	}
	FontSet *set = create_set(spec);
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

// 打开 faces 中的第 index 种字体。
static TTF_Font *open_extra(const FontSet *set, int index) {
	const FontFace *face = &font_manager->faces[index];
	for (const FontSet *other = face->variable ? NULL : font_manager->sets; other; other = other->next) {
		if (!other->extras[index]) continue;
		TTF_Font *font = font_copy(other->extras[index]); // 其他字号已经打开过，共用同一个文件
		if (font && TTF_SetFontSize(font, set->spec.size)) return font;
		font_close(font);
		return NULL;
	}
	return open_found_face(face, set->spec.size, 0, 0);
}

// 向系统查找，返回 faces 中的位置，没有时返回 -1。
static int find_face(FontWeight weight, Uint32 cp) {
	FontManager *manager = font_manager;
	const FontFace *emoji = get_system_face(SYSTEM_FONT_EMOJI, FONT_WEIGHT_REGULAR);
	SystemFont found;
	if (!system_text_find_font(cp, weight, &found) || (emoji && SDL_strcmp(found.path, emoji->path) == 0)) return -1;
	for (int i = 0; i < manager->face_count; i++) {
		const FontFace *face = &manager->faces[i];
		if (face->weight == weight && !SDL_strcmp(face->path, found.path) && !SDL_strcmp(face->family, found.family) &&
		    (found.index < 0 || face->index == found.index)) return i;
	}
	if (manager->face_count == FONT_EXTRA_COUNT || !resolve_face(&manager->faces[manager->face_count], &found, weight)) return -1;
	return manager->face_count++;
}

float font_get_weight(const TTF_Font *font) {
	const FontSet *set = font_manager_find_set(font);
	return get_weight_value(set ? set->spec.weight : FONT_WEIGHT_REGULAR);
}

TTF_Font *font_set_open_weight(const FontSet *set, bool chinese, float weight) {
	return chinese ? open_system_font(SYSTEM_FONT_CHINESE, set->spec, weight) : open_base(set->spec, weight);
}

void font_set_get_neighbors(const FontSet *set, float weight, const FontSet *neighbors[2], float *ratio) {
	float low = -FLT_MAX, high = FLT_MAX;
	neighbors[0] = neighbors[1] = NULL;
	for (const FontSet *other = font_manager->sets; other; other = other->next) {
		FontSpec spec = other->spec;
		spec.weight = set->spec.weight;
		if (!is_same_spec(&spec, &set->spec)) continue;
		float value = get_weight_value(other->spec.weight);
		if (value <= weight && value > low) low = value, neighbors[0] = other;
		if (value >= weight && value < high) high = value, neighbors[1] = other;
	}
	// 回弹时可能超出最粗或最细的一组。
	if (!neighbors[0]) neighbors[0] = neighbors[1] ? neighbors[1] : set;
	if (!neighbors[1]) neighbors[1] = neighbors[0];
	*ratio = neighbors[0] != neighbors[1] ? (weight - low) / (high - low) : 0;
}

int font_set_find_extra(FontSet *set, Uint32 cp) {
	FontManager *manager = font_manager;
	size_t slot = (cp * 3 + (Uint32)set->spec.weight) % SDL_arraysize(manager->found);
	if (manager->found[slot].codepoint != cp || manager->found[slot].weight != set->spec.weight) {
		manager->found[slot].codepoint = cp;
		manager->found[slot].weight = set->spec.weight;
		manager->found[slot].extra = find_face(set->spec.weight, cp) + 1;
	}
	int extra = manager->found[slot].extra;
	if (!extra) return 0;
	if (!set->extras[extra - 1]) set->extras[extra - 1] = open_extra(set, extra - 1);
	return set->extras[extra - 1] && TTF_FontHasGlyph(set->extras[extra - 1], cp) ? extra : 0;
}

// MARK: ---Precise---

static TTF_Font *open_precise(TTF_Font *source, float size) {
	TTF_Font *font = source ? font_copy(source) : NULL;
	if (!font || TTF_SetFontSize(font, size * FONT_PRECISION)) return font;
	font_close(font);
	return NULL;
}

TTF_Font *font_set_get_precise(FontSet *set, int extra) {
	if (extra) {
		TTF_Font **font = &set->precise_extras[extra - 1];
		if (!*font) *font = open_precise(set->extras[extra - 1], set->spec.size);
		return *font;
	}
	if (!set->precise) {
		set->precise = open_precise(set->base, set->spec.size);
		if (!set->precise) return NULL;
		TTF_ClearFallbackFonts(set->precise);
		set->precise_chinese = open_precise(set->fallbacks[0], set->spec.size);
		if (set->precise_chinese) TTF_AddFallbackFont(set->precise, set->precise_chinese);
	}
	return set->precise;
}

// MARK: ---LifeCycle---

static void free_face(FontFace *face) {
	SDL_free(face->path);
	SDL_free(face->family);
}

bool font_manager_init(void) {
	if (font_manager) return true;
	if (!TTF_Init()) return false;

	font_manager = calloc(1, sizeof *font_manager);
	if (!font_manager) {
		TTF_Quit();
		return SDL_OutOfMemory();
	}
	font_manager->system_faces = calloc(SYSTEM_FONT_ROLE_COUNT, sizeof *font_manager->system_faces);
	if (font_manager->system_faces) font_manager->latin = open_system_font(SYSTEM_FONT_INTERFACE, (FontSpec){.size = 16}, 0);
	if (!font_manager->latin) {
		font_manager_deinit();
		SDL_SetError("No usable system font");
		return false;
	}
	return true;
}

void font_manager_deinit(void) {
	text_layout_worker_stop();
	if (!font_manager) return;
	system_text_quit(); // 里面可能有打开的字体，要在 TTF_Quit 之前关闭
	font_manager_deinit_thread();
}

void font_manager_deinit_thread(void) {
	if (!font_manager) return;
	for (FontSet *set = font_manager->sets; set;) {
		FontSet *next = set->next;
		close_set(set);
		set = next;
	}
	for (int i = 0; i < font_manager->face_count; i++) free_face(&font_manager->faces[i]);
	for (int i = 0; font_manager->system_faces && i < SYSTEM_FONT_ROLE_COUNT * 3; i++)
		free_face(&font_manager->system_faces[i / 3][i % 3]);
	free(font_manager->system_faces);
	font_close(font_manager->latin);
	free(font_manager);
	font_manager = NULL;
	TTF_Quit();
}
