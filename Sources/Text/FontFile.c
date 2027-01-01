#include "FontFile.h"
#include "Platform/FontAccess.h"
#include "Platform/FontOutline.h"

#ifndef SDL_PLATFORM_APPLE
// 其他系统的字体不使用 hvgl 格式。
FontOutlines *font_outlines_create(const char *path, const char *name, float weight) {
	(void)path, (void)name, (void)weight;
	return NULL;
}

void font_outlines_destroy(FontOutlines *outlines) {
	(void)outlines;
}

size_t font_outlines_write_glyph(const FontOutlines *outlines, Uint16 glyph, Uint8 *data, size_t size) {
	(void)outlines, (void)glyph, (void)data, (void)size;
	return 0;
}
#endif

// 替换文件中 [offset, offset + size) 的内容。
typedef struct Patch {
	Sint64 offset;
	size_t size;
	Uint8 *data;
} Patch;

enum {
	PATCH_COUNT = 4,
	GLYPH_SIZE = 32768 // 转换后每个字形占用的长度，位置固定，用到时才能直接找到
};

typedef struct PatchedFile {
	SDL_IOStream *file;
	const char *path; // 只在打开时有效
	Sint64 file_size, position;
	Patch patches[PATCH_COUNT]; // 依次为样式参数、字宽、表的目录和 head 表

	// 不为 NULL 时，文件末尾接着转换后的字形，然后是每个字形的位置（loca 表）。
	FontOutlines *outlines;
	int glyph_count;
} PatchedFile;

// MARK: ---Stream---
static Sint64 get_locations_offset(const PatchedFile *patched) {
	return patched->file_size + (Sint64)patched->glyph_count * GLYPH_SIZE;
}

static Sint64 SDLCALL stream_size(void *userdata) {
	const PatchedFile *patched = userdata;
	return patched->outlines ? get_locations_offset(patched) + (patched->glyph_count + 1) * 4 : patched->file_size;
}

static Sint64 SDLCALL stream_seek(void *userdata, Sint64 offset, SDL_IOWhence whence) {
	PatchedFile *patched = userdata;
	if (whence == SDL_IO_SEEK_CUR) offset += patched->position;
	if (whence == SDL_IO_SEEK_END) offset += stream_size(userdata);
	if (offset < 0) {
		SDL_SetError("Invalid seek offset");
		return -1;
	}
	return patched->position = offset;
}

// 读取文件末尾之后的一段，不跨越两个字形，返回读取的长度。
static size_t read_converted(PatchedFile *patched, Uint8 *data, size_t size) {
	Sint64 offset = patched->position - patched->file_size, locations = get_locations_offset(patched) - patched->file_size;
	if (offset < locations) {
		size_t skip = (size_t)(offset % GLYPH_SIZE);
		size = SDL_min(size, GLYPH_SIZE - skip);
		SDL_memset(data, 0, size);
		Uint8 *glyph = SDL_malloc(GLYPH_SIZE);
		if (!glyph) return 0;
		size_t length = font_outlines_write_glyph(patched->outlines, (Uint16)(offset / GLYPH_SIZE), glyph, GLYPH_SIZE);
		if (length > skip) SDL_memcpy(data, glyph + skip, SDL_min(size, length - skip));
		SDL_free(glyph);
		return size;
	}
	offset -= locations;
	size = (size_t)SDL_min((Sint64)size, (patched->glyph_count + 1) * 4 - offset);
	for (size_t i = 0; i < size; i++) {
		Uint32 location = (Uint32)((offset + (Sint64)i) / 4) * GLYPH_SIZE;
		data[i] = (Uint8)(location >> (24 - (offset + (Sint64)i) % 4 * 8));
	}
	return size;
}

static size_t SDLCALL stream_read(void *userdata, void *data, size_t size, SDL_IOStatus *status) {
	PatchedFile *patched = userdata;
	size_t total = 0;
	Sint64 start = patched->position;
	if (start < patched->file_size) {
		size_t wanted = (size_t)SDL_min((Sint64)size, patched->file_size - start);
		if (SDL_SeekIO(patched->file, start, SDL_IO_SEEK_SET) == start) total = SDL_ReadIO(patched->file, data, wanted);
		patched->position += (Sint64)total;
		if (total < wanted) {
			*status = SDL_GetIOStatus(patched->file);
			return total;
		}
		for (int i = 0; i < PATCH_COUNT; i++) {
			const Patch *patch = &patched->patches[i];
			Sint64 from = SDL_max(start, patch->offset);
			Sint64 to = SDL_min(start + (Sint64)total, patch->offset + (Sint64)patch->size);
			if (from < to) SDL_memcpy((Uint8 *)data + (from - start), patch->data + (from - patch->offset), (size_t)(to - from));
		}
	}
	while (total < size && patched->position < stream_size(userdata)) {
		size_t count = read_converted(patched, (Uint8 *)data + total, size - total);
		if (!count) {
			*status = SDL_IO_STATUS_ERROR;
			return total;
		}
		total += count;
		patched->position += (Sint64)count;
	}
	if (total < size) *status = SDL_IO_STATUS_EOF;
	return total;
}

static bool SDLCALL stream_close(void *userdata) {
	PatchedFile *patched = userdata;
	bool ok = SDL_CloseIO(patched->file);
	for (int i = 0; i < PATCH_COUNT; i++) SDL_free(patched->patches[i].data);
	font_outlines_destroy(patched->outlines);
	SDL_free(patched);
	return ok;
}

// MARK: ---Font Tables---
static Uint32 read_u32(const Uint8 *p) {
	return (Uint32)p[0] << 24 | (Uint32)p[1] << 16 | (Uint32)p[2] << 8 | p[3];
}

static Uint16 read_u16(const Uint8 *p) {
	return (Uint16)(p[0] << 8 | p[1]);
}

static void write_u16(Uint8 *p, int value) {
	p[0] = (Uint8)(value >> 8);
	p[1] = (Uint8)value;
}

static void write_u32(Uint8 *p, Uint32 value) {
	write_u16(p, (int)(value >> 16));
	write_u16(p + 2, (int)(value & 0xFFFF));
}

static bool read_at(SDL_IOStream *file, Sint64 offset, void *data, size_t size) {
	return SDL_SeekIO(file, offset, SDL_IO_SEEK_SET) == offset && SDL_ReadIO(file, data, size) == size;
}

// 一个文件可以包含多种字体，返回第 face 种的开头，失败时返回 -1。
static Sint64 find_face(SDL_IOStream *file, int face) {
	Uint8 header[12], offset[4];
	if (face < 0 || !read_at(file, 0, header, sizeof header)) return -1;
	if (SDL_memcmp(header, "ttcf", 4) != 0) return face ? -1 : 0;
	if ((Uint32)face >= read_u32(header + 8) || !read_at(file, 12 + face * 4, offset, sizeof offset)) return -1;
	return read_u32(offset);
}

// 读取一个表的全部内容，没有时 data 为 NULL。
static Patch read_table(SDL_IOStream *file, Sint64 start, const char *tag) {
	Patch table = {0};
	Uint8 header[12], record[16];
	if (start < 0 || !read_at(file, start, header, sizeof header)) return table;
	for (int i = 0; i < read_u16(header + 4); i++) {
		if (!read_at(file, start + 12 + i * 16, record, sizeof record)) return table;
		if (SDL_memcmp(record, tag, 4) != 0) continue;
		Uint32 offset = read_u32(record + 8), size = read_u32(record + 12);
		if ((Sint64)offset + size > SDL_GetIOSize(file)) return table;
		Uint8 *data = SDL_malloc(size);
		if (data && read_at(file, offset, data, size)) return (Patch){.offset = offset, .size = size, .data = data};
		SDL_free(data);
		return table;
	}
	return table;
}

// 把第一个预设样式改成需要的参数。
static bool set_style(Patch *fvar, float size, float weight, bool optical) {
	if (!fvar->data || fvar->size < 16) return false;
	size_t axes = read_u16(fvar->data + 4), axis_count = read_u16(fvar->data + 8), axis_size = read_u16(fvar->data + 10);
	size_t instance = axes + axis_count * axis_size;
	if (axis_size < 20 || !read_u16(fvar->data + 12) || instance + 4 + axis_count * 4 > fvar->size) return false;
	for (size_t i = 0; i < axis_count; i++) {
		const Uint8 *axis = fvar->data + axes + i * axis_size;
		float low = (float)(Sint32)read_u32(axis + 4) / 65536, value = (float)(Sint32)read_u32(axis + 8) / 65536;
		float high = (float)(Sint32)read_u32(axis + 12) / 65536;
		if (!SDL_memcmp(axis, "wght", 4)) value = weight;
		if (optical && !SDL_memcmp(axis, "opsz", 4)) value = size; // 小字号的笔画和间距更宽松
		Uint32 fixed = (Uint32)(Sint32)SDL_lroundf(SDL_clamp(value, low, high) * 65536);
		write_u16(fvar->data + instance + 4 + i * 4, (int)(fixed >> 16));
		write_u16(fvar->data + instance + 6 + i * 4, (int)(fixed & 0xFFFF));
	}
	return true;
}

// 字号对应的字距，单位与字宽相同。表中只有几种字号，其余线性插值。
static int get_tracking(const Patch *trak, float size) {
	if (!trak->data || trak->size < 12) return 0;
	const Uint8 *data = trak->data;
	size_t horizontal = read_u16(data + 6);
	if (!horizontal || horizontal + 8 > trak->size) return 0;
	size_t track_count = read_u16(data + horizontal), size_count = read_u16(data + horizontal + 2);
	size_t sizes = read_u32(data + horizontal + 4);
	if (!size_count || horizontal + 8 + track_count * 8 > trak->size || sizes + size_count * 4 > trak->size) return 0;
	for (size_t i = 0; i < track_count; i++) {
		const Uint8 *track = data + horizontal + 8 + i * 8;
		size_t values = read_u16(track + 6);
		if (values + size_count * 2 > trak->size) return 0;
		if (track_count > 1 && read_u32(track) != 0) continue; // 有几种松紧时使用正常的一种
		float previous_size = 0, previous = 0;
		for (size_t k = 0; k < size_count; k++) {
			float at = (float)(Sint32)read_u32(data + sizes + k * 4) / 65536;
			float value = (float)(Sint16)read_u16(data + values + k * 2);
			if (size <= at) {
				if (k == 0) return (int)value;
				return (int)SDL_lroundf(previous + (value - previous) * (size - previous_size) / (at - previous_size));
			}
			previous_size = at;
			previous = value;
		}
		return (int)previous;
	}
	return 0;
}

static void add_tracking(Patch *hmtx, const Patch *hhea, int tracking) {
	if (!hmtx->data || !hhea->data || hhea->size < 36) return;
	size_t count = SDL_min((size_t)read_u16(hhea->data + 34), hmtx->size / 4);
	for (size_t i = 0; i < count; i++) {
		int advance = read_u16(hmtx->data + i * 4);
		if (advance) write_u16(hmtx->data + i * 4, SDL_max(0, advance + tracking)); // 附加符号没有宽度，保持不变
	}
}

// MARK: ---Outlines---
// 读取 name 表中的第 index 条，不是 ASCII 字符或放不下时返回 false。
static bool read_name(const Patch *table, int index, char *name, size_t size) {
	const Uint8 *record = table->data + 6 + index * 12;
	int platform = read_u16(record), step = platform == 1 ? 1 : 2; // 1 为早期的 Mac 编码，其余为 UTF-16
	size_t length = read_u16(record + 8), offset = (size_t)read_u16(table->data + 4) + read_u16(record + 10);
	size_t count = length / (size_t)step;
	if (offset + length > table->size || count >= size) return false;
	for (size_t i = 0; i < count; i++) {
		const Uint8 *p = table->data + offset + i * (size_t)step;
		int c = step == 1 ? p[0] : read_u16(p);
		if (c >= 128) return false;
		name[i] = (char)c;
	}
	name[count] = '\0';
	return count > 0;
}

static int get_name_count(const Patch *table) {
	int count = table->data && table->size >= 6 ? read_u16(table->data + 2) : 0;
	return SDL_min(count, (int)((table->size - SDL_min(table->size, 6)) / 12));
}

static bool read_postscript_name(SDL_IOStream *file, Sint64 start, char *name, size_t size) {
	Patch table = read_table(file, start, "name");
	bool found = false;
	for (int i = 0; !found && i < get_name_count(&table); i++)
		found = read_u16(table.data + 6 + i * 12 + 6) == 6 && read_name(&table, i, name, size);
	SDL_free(table.data);
	return found;
}

bool font_file_has_family(const char *path, int face, const char *family, int *count) {
	SDL_IOStream *file = SDL_IOFromFile(path, "rb");
	if (!file) return true;
	Uint8 header[12];
	if (read_at(file, 0, header, sizeof header)) *count = SDL_memcmp(header, "ttcf", 4) ? 1 : (int)read_u32(header + 8);
	Patch table = read_table(file, find_face(file, face), "name");
	SDL_CloseIO(file);
	bool known = false, matches = false;
	for (int i = 0; !matches && i < get_name_count(&table); i++) {
		int id = read_u16(table.data + 6 + i * 12 + 6);
		if (id != 1 && id != 16) continue; // 字体家族的两种名称
		char name[128];
		if (!read_name(&table, i, name, sizeof name)) continue;
		known = true;
		matches = SDL_strcmp(name, family) == 0;
	}
	SDL_free(table.data);
	for (const char *c = family; *c; c++) known = known && (Uint8)*c < 128;
	return matches || !known;
}

// 把 hvgl 格式的字体伪装成固定粗细的 glyf 格式：修改表的目录，字形由 read_converted 提供。不是这种字体时返回 false。
static bool convert_outlines(PatchedFile *patched, Sint64 start, float weight) {
	Uint8 header[12];
	char name[128];
	if (!read_at(patched->file, start, header, sizeof header)) return false;
	size_t size = sizeof header + (size_t)read_u16(header + 4) * 16;
	Uint8 *directory = SDL_malloc(size), *glyphs = NULL, *locations = NULL;
	bool ok = directory && read_at(patched->file, start, directory, size);
	for (size_t i = sizeof header; ok && i < size; i += 16) {
		if (!SDL_memcmp(directory + i, "hvgl", 4)) glyphs = directory + i;
		if (!SDL_memcmp(directory + i, "fvar", 4)) locations = directory + i;
	}
	ok = ok && glyphs && locations && read_postscript_name(patched->file, start, name, sizeof name);
	Patch maxp = ok ? read_table(patched->file, start, "maxp") : (Patch){0};
	Patch head = ok ? read_table(patched->file, start, "head") : (Patch){0};
	ok = ok && maxp.data && maxp.size >= 6 && head.data && head.size >= 54;
	int count = ok ? read_u16(maxp.data + 4) : 0;
	ok = ok && patched->file_size + (Sint64)(count + 1) * (GLYPH_SIZE + 4) <= (Sint64)UINT32_MAX;
	if (ok) patched->outlines = font_outlines_create(patched->path, name, weight);
	SDL_free(maxp.data);
	if (!patched->outlines) {
		SDL_free(directory);
		SDL_free(head.data);
		return false;
	}
	patched->glyph_count = count;
	SDL_memcpy(glyphs, "glyf", 4);
	write_u32(glyphs + 8, (Uint32)patched->file_size);
	write_u32(glyphs + 12, (Uint32)count * GLYPH_SIZE);
	SDL_memcpy(locations, "loca", 4);
	write_u32(locations + 8, (Uint32)get_locations_offset(patched));
	write_u32(locations + 12, (Uint32)(count + 1) * 4);
	// 粗细已经固定，去掉与变化有关的其他表。
	static const char *const unused[] = {"avar", "HVAR", "STAT"};
	for (size_t i = sizeof header; i < size; i += 16) {
		for (size_t k = 0; k < SDL_arraysize(unused); k++) {
			if (!SDL_memcmp(directory + i, unused[k], 4)) SDL_memcpy(directory + i, "none", 4);
		}
	}
	write_u16(head.data + 50, 1); // loca 表使用 32 位的位置
	patched->patches[2] = (Patch){.offset = start, .size = size, .data = directory};
	patched->patches[3] = head;
	return true;
}

static TTF_Font *open_file(const char *path, int face, float size, float weight, bool optical, float spacing) {
	SDL_IOStream *file = SDL_IOFromFile(path, "rb");
	if (!file) return NULL;
	PatchedFile *patched = SDL_calloc(1, sizeof *patched);
	if (!patched) {
		SDL_CloseIO(file);
		return NULL;
	}
	patched->file = file;
	patched->path = path;
	patched->file_size = SDL_GetIOSize(file);
	SDL_IOStreamInterface stream_interface;
	SDL_INIT_INTERFACE(&stream_interface);
	stream_interface.size = stream_size;
	stream_interface.seek = stream_seek;
	stream_interface.read = stream_read;
	stream_interface.close = stream_close;
	SDL_IOStream *stream = SDL_OpenIO(&stream_interface, patched);
	if (!stream) {
		stream_close(patched);
		return NULL;
	}

	Patch *fvar = &patched->patches[0], *hmtx = &patched->patches[1];
	Sint64 start = find_face(file, face & 0xFFFF);
	bool variable = weight > 0, ok = start >= 0;
	int tracking = 0;
	if (ok && convert_outlines(patched, start, variable ? weight : 400)) {
		variable = false;
	} else if (variable) {
		*fvar = read_table(file, start, "fvar");
		ok = set_style(fvar, size, weight, optical);
		Patch trak = optical ? read_table(file, start, "trak") : (Patch){0};
		tracking = get_tracking(&trak, size);
		SDL_free(trak.data);
	}
	if (spacing != 0) {
		Patch head = read_table(file, start, "head");
		if (head.data && head.size >= 20) tracking += (int)SDL_lroundf(spacing * read_u16(head.data + 18)); // 每个字号的单位数
		SDL_free(head.data);
	}
	if (tracking) {
		Patch hhea = read_table(file, start, "hhea");
		*hmtx = read_table(file, start, "hmtx");
		add_tracking(hmtx, &hhea, tracking);
		SDL_free(hhea.data);
	}
	if (!ok || SDL_SeekIO(stream, 0, SDL_IO_SEEK_SET) != 0) {
		SDL_CloseIO(stream);
		SDL_SetError("Unsupported font file");
		return NULL;
	}

	SDL_PropertiesID props = SDL_CreateProperties();
	SDL_SetPointerProperty(props, TTF_PROP_FONT_CREATE_IOSTREAM_POINTER, stream);
	SDL_SetBooleanProperty(props, TTF_PROP_FONT_CREATE_IOSTREAM_AUTOCLOSE_BOOLEAN, true);
	SDL_SetFloatProperty(props, TTF_PROP_FONT_CREATE_SIZE_FLOAT, size);
	// 高 16 位为预设样式的编号，从 1 开始，0 表示不使用。
	SDL_SetNumberProperty(props, TTF_PROP_FONT_CREATE_FACE_NUMBER, face | (variable ? 1 << 16 : 0));
	TTF_Font *font = font_open(props); // 失败时会关闭 stream
	SDL_DestroyProperties(props);
	// 与系统一致，不为了对齐像素而改变笔画和字宽。
	if (font) TTF_SetFontHinting(font, TTF_HINTING_NONE);
	return font;
}

TTF_Font *font_file_open_variable(const char *path, int face, float size, float weight, bool optical, float spacing) {
	return open_file(path, face, size, SDL_max(1, weight), optical, spacing);
}

TTF_Font *font_file_open_spaced(const char *path, int face, float size, float spacing) {
	return open_file(path, face, size, 0, false, spacing);
}
