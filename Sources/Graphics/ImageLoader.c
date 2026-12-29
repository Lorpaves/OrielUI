#include "ImageLoader.h"
#include "Platform/SystemImage.h"
#include <SDL3_image/SDL_image.h>

enum {
	MAX_IMAGE_SIZE = 16384,     // Metal 纹理的边长上限
	MAX_STILL_PIXELS = 1 << 27, // 解码后约 512 MB，更大的图片缩小解码
	MAX_FRAME_PIXELS = 1 << 26  // 动画需要同时保留几帧
};

// SDL_image 3.4.10 遇到文件头不完整的 GIF 会无限递归，直到栈溢出，每一层还会泄漏一个解码器。
// is_safe_gif 会提前排除这类文件，这里再加一层保护：递归的每一层都从头读取一次文件，
// 次数异常时不再提供数据，让它以格式不支持退出。
typedef struct GuardedStream {
	const Uint8 *data;
	size_t size, position;
	int restarts;
} GuardedStream;

enum { MAX_RESTARTS = 40 }; // 正常情况下每种格式各检查一次，不会超过 25 次

static Sint64 SDLCALL guarded_size(void *userdata) {
	return (Sint64)((GuardedStream *)userdata)->size;
}

static Sint64 SDLCALL guarded_seek(void *userdata, Sint64 offset, SDL_IOWhence whence) {
	GuardedStream *stream = userdata;
	if (whence == SDL_IO_SEEK_CUR) offset += (Sint64)stream->position;
	else if (whence == SDL_IO_SEEK_END) offset += (Sint64)stream->size;
	stream->position = (size_t)SDL_clamp(offset, 0, (Sint64)stream->size);
	return (Sint64)stream->position;
}

static size_t SDLCALL guarded_read(void *userdata, void *buffer, size_t size, SDL_IOStatus *status) {
	GuardedStream *stream = userdata;
	if (stream->position == 0 && ++stream->restarts > MAX_RESTARTS) {
		*status = SDL_IO_STATUS_ERROR;
		return 0;
	}
	size_t count = SDL_min(size, stream->size - stream->position);
	if (count < size) *status = SDL_IO_STATUS_EOF;
	SDL_memcpy(buffer, stream->data + stream->position, count);
	stream->position += count;
	return count;
}

static bool SDLCALL guarded_close(void *userdata) {
	SDL_free(userdata);
	return true;
}

// data 在关闭之前必须保持有效。guard 在流关闭后失效。
static SDL_IOStream *open_stream(const void *data, size_t size, GuardedStream **guard) {
	SDL_IOStreamInterface stream_interface;
	SDL_INIT_INTERFACE(&stream_interface);
	stream_interface.size = guarded_size;
	stream_interface.seek = guarded_seek;
	stream_interface.read = guarded_read;
	stream_interface.close = guarded_close;
	GuardedStream *stream = SDL_calloc(1, sizeof *stream);
	if (!stream) return NULL;
	stream->data = data;
	stream->size = size;
	SDL_IOStream *io = SDL_OpenIO(&stream_interface, stream);
	if (!io) SDL_free(stream);
	else if (guard) *guard = stream;
	return io;
}

static Uint32 read_uint(const Uint8 *p, int bytes, bool little_endian) {
	Uint32 value = 0;
	for (int i = 0; i < bytes; i++)
		value = value << 8 | p[little_endian ? bytes - 1 - i : i];
	return value;
}

// 读取 JPEG 的 EXIF 方向（1–8），没有时返回 1。SDL_image 会忽略这个标记。
static int read_orientation(const Uint8 *data, size_t size) {
	if (size < 4 || data[0] != 0xFF || data[1] != 0xD8) return 1;
	for (size_t i = 2; i + 4 <= size && data[i] == 0xFF;) {
		Uint8 marker = data[i + 1];
		size_t length = read_uint(data + i + 2, 2, false); // 包含长度字段自身
		if (marker == 0xDA || length < 2 || length > size - i - 2) break; // 0xDA 之后是图像数据
		const Uint8 *segment = data + i + 4;
		size_t segment_size = length - 2;
		i += 2 + length;
		if (marker != 0xE1 || segment_size < 14 || SDL_memcmp(segment, "Exif\0\0", 6) != 0) continue;

		const Uint8 *tiff = segment + 6;
		size_t tiff_size = segment_size - 6;
		bool little_endian = tiff[0] == 'I';
		size_t directory = read_uint(tiff + 4, 4, little_endian);
		if (directory > tiff_size - 2) return 1;
		size_t count = read_uint(tiff + directory, 2, little_endian);
		for (size_t k = 0; k < count; k++) {
			size_t entry = directory + 2 + k * 12;
			if (entry + 12 > tiff_size) return 1;
			if (read_uint(tiff + entry, 2, little_endian) != 0x0112) continue;
			Uint32 value = read_uint(tiff + entry + 8, 2, little_endian);
			return value >= 1 && value <= 8 ? (int)value : 1;
		}
		return 1;
	}
	return 1;
}

// 检查 GIF 第一帧之前的部分是否符合 SDL_image 的要求，不符合时不能交给它。
// 损坏的文件可能声明极大的尺寸，SDL_image 会立即分配并填充整个画布，也要排除。
static bool is_safe_gif(const Uint8 *data, size_t size) {
	if (size < 13 || (SDL_memcmp(data, "GIF87a", 6) != 0 && SDL_memcmp(data, "GIF89a", 6) != 0)) return false;
	Uint32 pixels = read_uint(data + 6, 2, true) * read_uint(data + 8, 2, true);
	if (pixels == 0 || pixels > MAX_FRAME_PIXELS) return false;
	size_t i = 13;
	if (data[10] & 0x80) i += (size_t)3 << ((data[10] & 7) + 1); // 全局调色板
	while (i < size && data[i] == 0x21) {
		// 扩展块由类型和若干子块组成，长度为 0 的子块表示结束。
		bool netscape = size - i >= 14 && data[i + 1] == 0xFF && data[i + 2] == 11 &&
			SDL_memcmp(data + i + 3, "NETSCAPE2.0", 11) == 0;
		int blocks = 0;
		for (i += 2; i < size && data[i] != 0; i += (size_t)data[i] + 1) blocks++;
		if (netscape && blocks != 2) return false; // 循环次数之后还有内容时，SDL_image 会当作错误
		i++;
	}
	return i < size && data[i] == 0x2C; // 紧接着必须是图像
}

// 文件头声明的像素数，未知格式返回 0。
static double get_declared_pixels(const Uint8 *data, size_t size) {
	if (size >= 24 && !SDL_memcmp(data, "\x89PNG\r\n\x1a\n", 8))
		return (double)read_uint(data + 16, 4, false) * read_uint(data + 20, 4, false);
	if (size >= 30 && !SDL_memcmp(data, "RIFF", 4) && !SDL_memcmp(data + 8, "WEBPVP8X", 8))
		return (read_uint(data + 24, 3, true) + 1.0) * (read_uint(data + 27, 3, true) + 1.0);
	return 0;
}

// 用 next 替换 surface 并释放原来的。next 为 NULL 时表示处理失败。
static SDL_Surface *replace(SDL_Surface *surface, SDL_Surface *next) {
	SDL_DestroySurface(surface);
	return next;
}

// 缩小到 max_size 以内，并按方向摆正。
static SDL_Surface *finish_surface(SDL_Surface *surface, int orientation, int max_size) {
	// 每种方向都可以拆成先水平翻转、再顺时针旋转。
	static const struct { bool flip; float angle; } orientations[] = {
		{false, 0}, {true, 0}, {false, 180}, {true, 180}, {true, 270}, {false, 90}, {true, 90}, {false, 270}
	};
	bool flip = orientations[orientation - 1].flip;
	float angle = orientations[orientation - 1].angle;
	bool too_large = SDL_max(surface->w, surface->h) > max_size;
	if (!flip && !angle && !too_large) return surface;

	if (surface->format != SDL_PIXELFORMAT_RGBA64_FLOAT)
		surface = replace(surface, SDL_ConvertSurface(surface, SDL_PIXELFORMAT_RGBA32));
	if (surface && too_large) {
		float scale = (float)max_size / (float)SDL_max(surface->w, surface->h);
		int w = SDL_max(1, (int)SDL_lroundf((float)surface->w * scale));
		int h = SDL_max(1, (int)SDL_lroundf((float)surface->h * scale));
		surface = replace(surface, SDL_ScaleSurface(surface, w, h, SDL_SCALEMODE_LINEAR));
	}
	if (surface && flip && !SDL_FlipSurface(surface, SDL_FLIP_HORIZONTAL)) surface = replace(surface, NULL);
	if (surface && angle) surface = replace(surface, SDL_RotateSurface(surface, angle));
	return surface;
}

// MARK: ---Animation---
struct ImageAnimation {
	void *data; // 解码器会持续读取
	IMG_AnimationDecoder *decoder; // 为 NULL 时由系统解码
	GuardedStream *stream; // 由 decoder 持有
	SystemImage *system;
	int frame, frame_count; // 仅系统解码使用
	int plays, loop_count;  // 已播放的遍数和总遍数，loop_count 为 0 表示一直循环
	int max_size;
};

// 返回 SDL_image 的动画类型，静态图片返回 NULL。单帧的 GIF 需要解码后才能判断。
static const char *get_animation_type(const Uint8 *data, size_t size) {
	if (size >= 6 && !SDL_memcmp(data, "GIF8", 4)) return "GIF";
	if (size >= 21 && !SDL_memcmp(data, "RIFF", 4)) {
		if (!SDL_memcmp(data + 8, "ACON", 4)) return "ANI";
		if (!SDL_memcmp(data + 8, "WEBPVP8X", 8) && (data[20] & 2)) return "WEBP";
	}
	if (size >= 12 && !SDL_memcmp(data + 4, "ftypavis", 8)) return "AVIFS";
	if (size >= 8 && !SDL_memcmp(data, "\x89PNG\r\n\x1a\n", 8)) {
		// APNG 的 acTL 一定在第一个 IDAT 之前。
		for (size_t i = 8; i + 12 <= size;) {
			if (!SDL_memcmp(data + i + 4, "acTL", 4)) return "APNG";
			if (!SDL_memcmp(data + i + 4, "IDAT", 4)) break;
			i += (size_t)read_uint(data + i, 4, false) + 12;
		}
	}
	return NULL;
}

void image_animation_destroy(ImageAnimation *animation) {
	if (!animation) return;
	if (animation->decoder) IMG_CloseAnimationDecoder(animation->decoder);
	system_image_close(animation->system);
	SDL_free(animation->data);
	SDL_free(animation);
}

static ImageAnimation *open_animation(const void *data, size_t size, const char *type, int max_size) {
	ImageAnimation *animation = SDL_calloc(1, sizeof *animation);
	if (!animation) return NULL;
	animation->max_size = max_size;
	animation->data = SDL_malloc(size);
	if (!animation->data) goto fail;
	SDL_memcpy(animation->data, data, size);
	SystemImageInfo info = {0};
	animation->system = system_image_open(animation->data, size, &info);

	if (type) {
		animation->decoder = IMG_CreateAnimationDecoder_IO(open_stream(animation->data, size, &animation->stream), true, type);
		if (!animation->decoder) goto fail;
		animation->loop_count = (int)SDL_GetNumberProperty(
			IMG_GetAnimationDecoderProperties(animation->decoder), IMG_PROP_METADATA_LOOP_COUNT_NUMBER, 0);
	} else {
		if (!animation->system) goto fail;
		// 系统对 HEICS 总是报告只播放一次，与文件内容不符，所以一直循环。
		animation->frame_count = info.frame_count;
	}
	return animation;

fail:
	image_animation_destroy(animation);
	return NULL;
}

// 解码当前这一遍的下一帧，没有更多帧时返回 NULL。
static SDL_Surface *decode_frame(ImageAnimation *animation, Uint32 *duration) {
	SDL_Surface *surface = NULL;
	if (!animation->decoder) {
		if (animation->frame >= animation->frame_count) return NULL;
		return system_image_decode(animation->system, animation->frame++, animation->max_size, duration);
	}
	Uint64 milliseconds = 0;
	animation->stream->restarts = 0; // 循环播放会正常地回到开头
	if (!IMG_GetAnimationDecoderFrame(animation->decoder, &surface, &milliseconds) || !surface) return NULL;
	*duration = (Uint32)SDL_min(milliseconds, (Uint64)SDL_MAX_UINT32);
	if (animation->system) surface = system_image_convert_color(animation->system, surface);
	return surface;
}

SDL_Surface *image_animation_next(ImageAnimation *animation, Uint32 *duration) {
	SDL_Surface *surface = decode_frame(animation, duration);
	if (!surface) {
		animation->plays++;
		if (animation->loop_count > 0 && animation->plays >= animation->loop_count) return NULL;
		animation->frame = 0;
		if (animation->decoder && !IMG_ResetAnimationDecoder(animation->decoder)) return NULL;
		surface = decode_frame(animation, duration);
		if (!surface) return NULL;
	}
	if (*duration < 20) *duration = 100; // 与浏览器一致，时长过短多半是没有设置
	return finish_surface(surface, 1, animation->max_size);
}

// 至少有两帧时才作为动画处理。
static bool load_animation(const void *data, size_t size, const char *type, int max_size, LoadedImage *image) {
	ImageAnimation *animation = open_animation(data, size, type, max_size);
	if (!animation) return false;
	Uint32 duration;
	SDL_Surface *first = image_animation_next(animation, &image->duration);
	SDL_Surface *second = first ? decode_frame(animation, &duration) : NULL;
	SDL_DestroySurface(second);
	animation->frame = 1;
	bool rewound = second && (!animation->decoder || IMG_ResetAnimationDecoder(animation->decoder));
	if (rewound && animation->decoder) {
		// 解码器只能从头开始，重新读到第二帧之前。
		SDL_DestroySurface(first);
		first = decode_frame(animation, &duration);
		if (first) first = finish_surface(first, 1, max_size);
	}
	if (!first || !rewound) {
		SDL_DestroySurface(first);
		image_animation_destroy(animation);
		return false;
	}
	image->surface = first;
	image->animation = animation;
	return true;
}

// MARK: ---Load---
static bool load(const void *data, size_t size, const char *extension, int max_size, LoadedImage *image) {
	*image = (LoadedImage){0};
	max_size = max_size > 0 ? SDL_min(max_size, MAX_IMAGE_SIZE) : MAX_IMAGE_SIZE;
	SystemImageInfo info = {.orientation = 1};
	SystemImage *system = system_image_open(data, size, &info);
	int orientation = read_orientation(data, size);
	if (orientation == 1) orientation = info.orientation;

	// 限制总像素数，保持比例缩小。
	double pixels = (double)info.width * info.height;
	if (pixels > MAX_STILL_PIXELS) {
		int fitted = (int)(SDL_max(info.width, info.height) * SDL_sqrt(MAX_STILL_PIXELS / pixels));
		max_size = SDL_clamp(fitted, 1, max_size);
	}

	const char *type = get_animation_type(data, size);
	bool is_gif = size >= 3 && !SDL_memcmp(data, "GIF", 3);
	// SDL_image 会按声明的尺寸分配内存，太大或损坏时完全由系统解码。
	double declared = SDL_max(pixels, get_declared_pixels(data, size));
	bool safe = is_gif ? is_safe_gif(data, size) : declared <= MAX_STILL_PIXELS;
	if (!safe) type = NULL;
	bool animated = (type || info.frame_count > 1) && declared <= MAX_FRAME_PIXELS;
	if (animated && load_animation(data, size, type, max_size, image)) {
		orientation = 1;
	} else {
		bool shrink = system && SDL_max(info.width, info.height) > max_size;
		bool system_first = system && (info.preferred || shrink);
		SDL_Surface *surface = system_first ? system_image_decode(system, 0, max_size, NULL) : NULL;
		if (!surface && safe) {
			surface = IMG_LoadTyped_IO(open_stream(data, size, NULL), true, extension);
			if (surface && system) surface = system_image_convert_color(system, surface);
		}
		if (!surface && system && !system_first) surface = system_image_decode(system, 0, max_size, NULL);
		image->surface = surface;
		if (!surface && !safe && !system) SDL_SetError("Image is damaged or too large");
	}

	if (image->surface) {
		image->width = system ? info.width : image->surface->w;
		image->height = system ? info.height : image->surface->h;
		if (orientation >= 5) {
			int width = image->width;
			image->width = image->height;
			image->height = width;
		}
		image->surface = finish_surface(image->surface, orientation, max_size);
	}
	system_image_close(system);
	return image->surface != NULL;
}

bool image_load_memory(const void *data, size_t size, int max_size, LoadedImage *image) {
	return load(data, size, NULL, max_size, image);
}

bool image_load_file(const char *path, int max_size, LoadedImage *image) {
	*image = (LoadedImage){0};
	size_t size = 0;
	void *data = SDL_LoadFile(path, &size);
	if (!data) return false;
	const char *extension = SDL_strrchr(path, '.'); // TGA 没有文件头标识，只能靠扩展名判断
	bool ok = load(data, size, extension ? extension + 1 : NULL, max_size, image);
	SDL_free(data);
	return ok;
}
