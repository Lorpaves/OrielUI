#include "FontFile.h"

// 替换文件中 [offset, offset + size) 的内容。
typedef struct Patch {
	Sint64 offset;
	size_t size;
	Uint8 *data;
} Patch;

enum { PATCH_COUNT = 2 };

typedef struct PatchedFile {
	SDL_IOStream *file;
	Patch patches[PATCH_COUNT]; // 依次为样式参数和字宽
} PatchedFile;

// MARK: ---Stream---
static Sint64 SDLCALL stream_size(void *userdata) {
	return SDL_GetIOSize(((PatchedFile *)userdata)->file);
}

static Sint64 SDLCALL stream_seek(void *userdata, Sint64 offset, SDL_IOWhence whence) {
	return SDL_SeekIO(((PatchedFile *)userdata)->file, offset, whence);
}

static size_t SDLCALL stream_read(void *userdata, void *data, size_t size, SDL_IOStatus *status) {
	PatchedFile *patched = userdata;
	Sint64 start = SDL_TellIO(patched->file);
	size_t count = SDL_ReadIO(patched->file, data, size);
	if (count < size) *status = SDL_GetIOStatus(patched->file);
	for (int i = 0; i < PATCH_COUNT; i++) {
		const Patch *patch = &patched->patches[i];
		Sint64 from = SDL_max(start, patch->offset);
		Sint64 to = SDL_min(start + (Sint64)count, patch->offset + (Sint64)patch->size);
		if (from < to) SDL_memcpy((Uint8 *)data + (from - start), patch->data + (from - patch->offset), (size_t)(to - from));
	}
	return count;
}

static bool SDLCALL stream_close(void *userdata) {
	PatchedFile *patched = userdata;
	bool ok = SDL_CloseIO(patched->file);
	for (int i = 0; i < PATCH_COUNT; i++) SDL_free(patched->patches[i].data);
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

static TTF_Font *open_file(const char *path, int face, float size, float weight, bool optical, float spacing) {
	SDL_IOStream *file = SDL_IOFromFile(path, "rb");
	if (!file) return NULL;
	PatchedFile *patched = SDL_calloc(1, sizeof *patched);
	if (!patched) {
		SDL_CloseIO(file);
		return NULL;
	}
	patched->file = file;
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
	if (variable) {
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
	TTF_Font *font = TTF_OpenFontWithProperties(props); // 失败时会关闭 stream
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
