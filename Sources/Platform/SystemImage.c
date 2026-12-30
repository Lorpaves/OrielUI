// 不能包含 View.h：系统头文件 MacTypes.h 也定义了 Size。
#include "SystemImage.h"

#ifdef __APPLE__
#include <ImageIO/ImageIO.h>

struct SystemImage {
	CFDataRef data;
	CGImageSourceRef source;
	CGColorSpaceRef color_space; // 图片自带的 RGB 色彩空间，没有时为 NULL
	int width, height;
	bool deep, hdr;
	bool wide; // 色彩空间比 sRGB 大，不一定真的用到了
};

static int get_int(CFDictionaryRef dictionary, CFStringRef key, int fallback) {
	CFNumberRef number = dictionary ? CFDictionaryGetValue(dictionary, key) : NULL;
	int value = fallback;
	if (number && CFGetTypeID(number) == CFNumberGetTypeID()) CFNumberGetValue(number, kCFNumberIntType, &value);
	return value;
}

static bool has_gain_map(CGImageSourceRef source) {
	CFStringRef types[2] = {kCGImageAuxiliaryDataTypeHDRGainMap, NULL};
	if (__builtin_available(macOS 15.0, *)) types[1] = kCGImageAuxiliaryDataTypeISOGainMap;
	for (int i = 0; i < 2; i++) {
		CFDictionaryRef info = types[i] ? CGImageSourceCopyAuxiliaryDataInfoAtIndex(source, 0, types[i]) : NULL;
		if (!info) continue;
		CFRelease(info);
		return true;
	}
	return false;
}

// HDR 图片要求解码出超过 1 的亮度，否则系统会返回压缩过的普通画面。
static CGImageRef create_image(const SystemImage *image, int frame, int max_size) {
	const void *keys[4], *values[4];
	CFIndex count = 0;
	CFNumberRef limit = CFNumberCreate(NULL, kCFNumberIntType, &max_size);
	if (__builtin_available(macOS 14.0, *)) {
		if (image->hdr) {
			keys[count] = kCGImageSourceDecodeRequest;
			values[count++] = kCGImageSourceDecodeToHDR;
		}
	}
	bool shrink = max_size > 0 && SDL_max(image->width, image->height) > max_size;
	if (shrink) {
		keys[count] = kCGImageSourceCreateThumbnailFromImageAlways;
		values[count++] = kCFBooleanTrue;
		keys[count] = kCGImageSourceThumbnailMaxPixelSize;
		values[count++] = limit;
	}
	CFDictionaryRef options = CFDictionaryCreate(NULL, keys, values, count,
		&kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
	CGImageRef result = shrink
		? CGImageSourceCreateThumbnailAtIndex(image->source, (size_t)frame, options)
		: CGImageSourceCreateImageAtIndex(image->source, (size_t)frame, options);
	CFRelease(options);
	CFRelease(limit);
	return result;
}

static CFDictionaryRef get_animation_properties(CFDictionaryRef properties) {
	const CFStringRef keys[] = {
		kCGImagePropertyHEICSDictionary, kCGImagePropertyGIFDictionary,
		kCGImagePropertyPNGDictionary, kCGImagePropertyWebPDictionary
	};
	for (size_t i = 0; properties && i < SDL_arraysize(keys); i++) {
		CFDictionaryRef animation = CFDictionaryGetValue(properties, keys[i]);
		if (animation) return animation;
	}
	return NULL;
}

SystemImage *system_image_open(const void *data, size_t size, SystemImageInfo *info) {
	SystemImage *image = SDL_calloc(1, sizeof *image);
	if (!image) return NULL;
	image->data = CFDataCreateWithBytesNoCopy(NULL, data, (CFIndex)size, kCFAllocatorNull);
	if (image->data) image->source = CGImageSourceCreateWithData(image->data, NULL);
	CGImageRef first = NULL;
	if (image->source && CGImageSourceGetCount(image->source) > 0)
		first = CGImageSourceCreateImageAtIndex(image->source, 0, NULL); // 此时只读取信息，还没有解码
	if (!first) {
		system_image_close(image);
		return NULL;
	}

	image->width = (int)CGImageGetWidth(first);
	image->height = (int)CGImageGetHeight(first);
	CGColorSpaceRef color_space = CGImageGetColorSpace(first);
	CGColorSpaceModel model = color_space ? CGColorSpaceGetModel(color_space) : kCGColorSpaceModelRGB;
	if (model == kCGColorSpaceModelIndexed) {
		color_space = CGColorSpaceGetBaseColorSpace(color_space);
		model = CGColorSpaceGetModel(color_space);
	}
	if (color_space && model == kCGColorSpaceModelRGB) image->color_space = CGColorSpaceRetain(color_space);
	image->hdr = has_gain_map(image->source) || (color_space && CGColorSpaceUsesITUR_2100TF(color_space)) ||
		(CGImageGetBitmapInfo(first) & kCGBitmapFloatComponents);
	image->deep = image->hdr || CGImageGetBitsPerComponent(first) > 8;
	image->wide = image->color_space && CGColorSpaceIsWideGamutRGB(image->color_space);
	CGImageRelease(first);

	CFDictionaryRef properties = CGImageSourceCopyPropertiesAtIndex(image->source, 0, NULL);
	CFDictionaryRef file_properties = CGImageSourceCopyProperties(image->source, NULL);
	// ICO、TIFF 等也可能包含多张图，只有动画格式才按帧播放。
	CFDictionaryRef animation = get_animation_properties(file_properties);
	int orientation = get_int(properties, kCGImagePropertyOrientation, 1);
	// 相机 RAW 也使用 TIFF 的文件结构，SDL_image 只会读出其中的缩略图。
	bool tiff = size >= 4 && (!SDL_memcmp(data, "II*\0", 4) || !SDL_memcmp(data, "MM\0*", 4));
	*info = (SystemImageInfo){
		.width = image->width, .height = image->height,
		.orientation = orientation >= 1 && orientation <= 8 ? orientation : 1,
		.frame_count = animation ? (int)CGImageSourceGetCount(image->source) : 1,
		.preferred = image->deep || image->wide || tiff ||
			(model != kCGColorSpaceModelRGB && model != kCGColorSpaceModelMonochrome)
	};
	if (properties) CFRelease(properties);
	if (file_properties) CFRelease(file_properties);
	return image;
}

void system_image_close(SystemImage *image) {
	if (!image) return;
	if (image->color_space) CGColorSpaceRelease(image->color_space);
	if (image->source) CFRelease(image->source);
	if (image->data) CFRelease(image->data);
	SDL_free(image);
}

// CoreGraphics 只能输出预乘 Alpha，SDL_Surface 约定为非预乘。
static void unpremultiply(SDL_Surface *surface) {
	for (int y = 0; y < surface->h; y++) {
		Uint8 *row = (Uint8 *)surface->pixels + (size_t)y * (size_t)surface->pitch;
		if (surface->format == SDL_PIXELFORMAT_RGBA64_FLOAT) {
			_Float16 *pixel = (_Float16 *)row;
			for (int x = 0; x < surface->w; x++, pixel += 4) {
				for (int i = 0; i < 4; i++) {
					if (!(pixel[i] == pixel[i])) pixel[i] = 0; // 损坏的浮点图片可能含有 NaN
				}
				if (pixel[3] <= 0 || pixel[3] >= 1) continue;
				for (int i = 0; i < 3; i++) pixel[i] /= pixel[3];
			}
			continue;
		}
		for (int x = 0; x < surface->w; x++, row += 4) {
			Uint32 alpha = row[3];
			if (alpha == 0 || alpha == 255) continue;
			for (int i = 0; i < 3; i++)
				row[i] = (Uint8)SDL_min(255u, (row[i] * 255u + alpha / 2) / alpha);
		}
	}
}

// 画面最亮处是普通白色的多少倍，显示时据此判断是否需要压缩亮部。
static float measure_headroom(const SDL_Surface *surface) {
	float peak = 1;
	for (int y = 0; y < surface->h; y++) {
		const _Float16 *pixel = (const _Float16 *)((const Uint8 *)surface->pixels + (size_t)y * (size_t)surface->pitch);
		for (int x = 0; x < surface->w * 4; x++) {
			if (x % 4 != 3 && pixel[x] > peak) peak = pixel[x];
		}
	}
	return SDL_powf((peak + 0.055f) / 1.055f, 2.4f);
}

// 手机拍的照片都使用 P3，但大多数颜色没有超出 sRGB，这时换成 8 位，少用一半内存。
static SDL_Surface *reduce(SDL_Surface *surface) {
	const float low = -0.004f, high = 1.004f; // 相差一个数值以内看不出来
	SDL_Surface *result = SDL_CreateSurface(surface->w, surface->h, SDL_PIXELFORMAT_RGBA32);
	for (int y = 0; result && y < surface->h; y++) {
		const _Float16 *from = (const _Float16 *)((const Uint8 *)surface->pixels + (size_t)y * (size_t)surface->pitch);
		Uint8 *to = (Uint8 *)result->pixels + (size_t)y * (size_t)result->pitch;
		int wide = 0;
		for (int x = 0; x < surface->w * 4; x++) {
			float value = from[x];
			wide |= (value < low) | (value > high);
			value = value < 0 ? 0 : value > 1 ? 1 : value;
			to[x] = (Uint8)(value * 255 + 0.5f);
		}
		if (!wide) continue;
		SDL_DestroySurface(result);
		return surface;
	}
	SDL_DestroySurface(surface);
	return result;
}

// 把 image 画到新的 surface，由 CoreGraphics 转换色彩空间。
static SDL_Surface *render(CGImageRef image, bool deep, bool hdr) {
	int w = (int)CGImageGetWidth(image), h = (int)CGImageGetHeight(image);
	SDL_Surface *surface = SDL_CreateSurface(w, h, deep ? SDL_PIXELFORMAT_RGBA64_FLOAT : SDL_PIXELFORMAT_RGBA32);
	if (!surface) return NULL;
	CGColorSpaceRef color_space = CGColorSpaceCreateWithName(deep ? kCGColorSpaceExtendedSRGB : kCGColorSpaceSRGB);
	CGBitmapInfo info = (CGBitmapInfo)kCGImageAlphaPremultipliedLast;
	if (deep) info |= kCGBitmapFloatComponents | kCGBitmapByteOrder16Little;
	CGContextRef context = CGBitmapContextCreate(surface->pixels, (size_t)w, (size_t)h, deep ? 16 : 8,
		(size_t)surface->pitch, color_space, info);
	CGColorSpaceRelease(color_space);
	if (!context) {
		SDL_DestroySurface(surface);
		SDL_SetError("Cannot create image context");
		return NULL;
	}
	CGContextSetBlendMode(context, kCGBlendModeCopy);
	CGContextDrawImage(context, CGRectMake(0, 0, w, h), image);
	CGContextRelease(context);
	unpremultiply(surface);
	if (deep) {
		SDL_SetSurfaceColorspace(surface, SDL_COLORSPACE_SRGB);
		SDL_SetFloatProperty(SDL_GetSurfaceProperties(surface),
			SDL_PROP_SURFACE_HDR_HEADROOM_FLOAT, hdr ? measure_headroom(surface) : 1); // 超出 sRGB 的颜色也会大于 1，不是更亮
	}
	return surface;
}

SDL_Surface *system_image_decode(SystemImage *image, int frame, int max_size, Uint32 *duration) {
	CGImageRef decoded = create_image(image, frame, max_size);
	if (!decoded) {
		SDL_SetError("Unsupported or damaged image");
		return NULL;
	}
	SDL_Surface *surface = render(decoded, image->deep || image->wide, image->hdr);
	if (surface && image->wide && !image->deep) surface = reduce(surface);
	CGImageRelease(decoded);
	if (duration) {
		CFDictionaryRef properties = CGImageSourceCopyPropertiesAtIndex(image->source, (size_t)frame, NULL);
		CFDictionaryRef animation = get_animation_properties(properties);
		CFNumberRef number = animation ? CFDictionaryGetValue(animation, kCGImagePropertyHEICSUnclampedDelayTime) : NULL;
		double seconds = 0;
		if (number) CFNumberGetValue(number, kCFNumberDoubleType, &seconds);
		*duration = (Uint32)(seconds * 1000 + 0.5);
		if (properties) CFRelease(properties);
	}
	return surface;
}

SDL_Surface *system_image_convert_color(SystemImage *image, SDL_Surface *surface) {
	CGColorSpaceRef srgb = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
	bool same = !image->color_space || CFEqual(image->color_space, srgb);
	CGColorSpaceRelease(srgb);
	// SDL_image 会为 AVIF 等格式标明色彩空间，之后由 SDL 转换，不能重复处理。
	if (same || SDL_GetSurfaceColorspace(surface) != SDL_COLORSPACE_SRGB) return surface;

	SDL_Surface *pixels = SDL_ConvertSurface(surface, SDL_PIXELFORMAT_RGBA32);
	SDL_DestroySurface(surface);
	if (!pixels) return NULL;
	SDL_Surface *result = NULL;
	CGDataProviderRef provider = CGDataProviderCreateWithData(NULL, pixels->pixels,
		(size_t)pixels->pitch * (size_t)pixels->h, NULL);
	CGImageRef tagged = CGImageCreate((size_t)pixels->w, (size_t)pixels->h, 8, 32, (size_t)pixels->pitch,
		image->color_space, (CGBitmapInfo)kCGImageAlphaLast, provider, NULL, false, kCGRenderingIntentDefault);
	if (tagged) result = render(tagged, false, false);
	CGImageRelease(tagged);
	CGDataProviderRelease(provider);
	SDL_DestroySurface(pixels);
	return result;
}

#else

SystemImage *system_image_open(const void *data, size_t size, SystemImageInfo *info) {
	(void)data;
	(void)size;
	(void)info;
	return NULL;
}

void system_image_close(SystemImage *image) {
	(void)image;
}

SDL_Surface *system_image_decode(SystemImage *image, int frame, int max_size, Uint32 *duration) {
	(void)image;
	(void)frame;
	(void)max_size;
	(void)duration;
	return NULL;
}

SDL_Surface *system_image_convert_color(SystemImage *image, SDL_Surface *surface) {
	(void)image;
	return surface;
}

#endif
