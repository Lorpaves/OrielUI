#include "ImageSlices.h"

enum { MIN_BLOCK = 128, MAX_PADDING = 4, MAX_TEXTURE = 16384 };

ImageAxis image_axis_create(int size, float natural, float low, float high, bool tiles) {
	float unit = natural > 0 ? natural / (float)size : 1;
	ImageAxis axis = {.size = size, .unit = unit, .tiles = tiles};
	axis.low = SDL_clamp((int)SDL_lroundf(low / unit), 0, size);
	axis.high = SDL_clamp((int)SDL_lroundf(high / unit), 0, size - axis.low);
	axis.start = axis.low;
	axis.count = size - axis.low - axis.high;
	if (axis.count == 0) { // 两端已经占满，用交界处的一个像素填充中间
		axis.start = SDL_min(axis.low, size - 1);
		axis.count = 1;
	}
	if (!tiles) return axis;
	axis.repeats = (MIN_BLOCK + axis.count - 1) / axis.count;
	axis.padding = axis.low + axis.high + axis.count * axis.repeats + MAX_PADDING * 4 <= MAX_TEXTURE ? MAX_PADDING : 0;
	return axis;
}

// 重新排列后的图片：左端、间隔、重复的中间、间隔、右端。
static int get_block_start(const ImageAxis *axis) {
	return axis->low + axis->padding * 2;
}

static int get_tiles_size(const ImageAxis *axis) {
	return get_block_start(axis) + axis->count * axis->repeats + axis->padding * 2 + axis->high;
}

// 重新排列后的第 index 个像素取自原图的哪一个。
static int get_source(const ImageAxis *axis, int index) {
	if (index < axis->low) return index;
	int from_end = index - (get_tiles_size(axis) - axis->high);
	if (from_end >= 0) return axis->size - axis->high + from_end;
	// 左端后面接着中间的开头，右端前面是中间的结尾，其余从 block 开始循环。
	int offset = index < axis->low + axis->padding ? index - axis->low : index - get_block_start(axis);
	return axis->start + ((offset % axis->count) + axis->count) % axis->count;
}

int image_axis_split(const ImageAxis *axis, float length, ImageSpan *spans) {
	float block = (float)(axis->count * axis->repeats) * axis->unit;
	if (!spans) return axis->tiles ? (int)(length / block) + 4 : 5;
	// 放不下时，右端优先。
	float high = SDL_min((float)axis->high * axis->unit, length), low = SDL_min((float)axis->low * axis->unit, length - high);
	float a = low, b = length - high, size = (float)(axis->tiles ? get_tiles_size(axis) : axis->size);
	int count = 0;
	if (low > 0) spans[count++] = (ImageSpan){0, low, 0, low / axis->unit / size};
	if (b - a > 0.001f && axis->tiles) {
		float first = (float)get_block_start(axis);
		for (float at = a; b - at > 0.001f; at += block) {
			float end = SDL_min(at + block, b);
			spans[count++] = (ImageSpan){at, end, first / size, (first + (end - at) / axis->unit) / size};
		}
	} else if (b - a > 0.001f) {
		// 两边各半个像素使用不变的颜色，不会混进两端的颜色。
		float half = (b - a) / (float)axis->count / 2, first = ((float)axis->start + 0.5f) / size, last = ((float)(axis->start + axis->count) - 0.5f) / size;
		if (axis->count == 1) {
			spans[count++] = (ImageSpan){a, b, first, first};
		} else {
			spans[count++] = (ImageSpan){a, a + half, first, first};
			spans[count++] = (ImageSpan){a + half, b - half, first, last};
			spans[count++] = (ImageSpan){b - half, b, last, last};
		}
	}
	if (high > 0) spans[count++] = (ImageSpan){length - high, length, 1 - high / axis->unit / size, 1};
	return count;
}

SDL_Surface *image_create_tiles(SDL_Surface *surface, const ImageAxis *x, const ImageAxis *y) {
	if (SDL_ISPIXELFORMAT_INDEXED(surface->format) || SDL_ISPIXELFORMAT_FOURCC(surface->format)) {
		SDL_Surface *converted = SDL_ConvertSurface(surface, SDL_PIXELFORMAT_RGBA32);
		SDL_Surface *result = converted ? image_create_tiles(converted, x, y) : NULL;
		SDL_DestroySurface(converted);
		return result;
	}
	SDL_Surface *tiles = SDL_CreateSurface(get_tiles_size(x), get_tiles_size(y), surface->format);
	if (!tiles) return NULL;
	SDL_SetSurfaceColorspace(tiles, SDL_GetSurfaceColorspace(surface));
	SDL_CopyProperties(SDL_GetSurfaceProperties(surface), SDL_GetSurfaceProperties(tiles)); // HDR 的亮度
	if (!SDL_LockSurface(surface)) {
		SDL_DestroySurface(tiles);
		return NULL;
	}
	size_t pixel = SDL_BYTESPERPIXEL(surface->format);
	for (int row = 0; row < tiles->h; row++) {
		const Uint8 *source = (const Uint8 *)surface->pixels + (size_t)get_source(y, row) * (size_t)surface->pitch;
		Uint8 *target = (Uint8 *)tiles->pixels + (size_t)row * (size_t)tiles->pitch;
		for (int column = 0; column < tiles->w; column++) SDL_memcpy(target + (size_t)column * pixel, source + (size_t)get_source(x, column) * pixel, pixel);
	}
	SDL_UnlockSurface(surface);
	return tiles;
}
