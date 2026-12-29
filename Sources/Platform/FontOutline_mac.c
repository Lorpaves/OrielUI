#include "FontOutline.h"
#include <CoreText/CoreText.h>

struct FontOutlines {
	CTFontRef font; // 字号等于每个字号的单位数，轮廓的坐标可以直接使用
};

static CTFontRef create_weighted(CTFontRef base, float weight) {
	double value = weight;
	CFArrayRef axes = CTFontCopyVariationAxes(base);
	for (CFIndex i = 0; axes && i < CFArrayGetCount(axes); i++) {
		CFDictionaryRef axis = CFArrayGetValueAtIndex(axes, i);
		int tag = 0;
		double low = value, high = value;
		CFNumberGetValue(CFDictionaryGetValue(axis, kCTFontVariationAxisIdentifierKey), kCFNumberIntType, &tag);
		if (tag != 'wght') continue;
		CFNumberGetValue(CFDictionaryGetValue(axis, kCTFontVariationAxisMinimumValueKey), kCFNumberDoubleType, &low);
		CFNumberGetValue(CFDictionaryGetValue(axis, kCTFontVariationAxisMaximumValueKey), kCFNumberDoubleType, &high);
		value = SDL_clamp(value, low, high);
	}
	if (axes) CFRelease(axes);

	int tag = 'wght';
	CFNumberRef key = CFNumberCreate(NULL, kCFNumberIntType, &tag), number = CFNumberCreate(NULL, kCFNumberDoubleType, &value);
	CFDictionaryRef variation = CFDictionaryCreate(NULL, (const void *[]){key}, (const void *[]){number}, 1,
		&kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
	CFDictionaryRef attributes = CFDictionaryCreate(NULL, (const void *[]){kCTFontVariationAttribute}, (const void *[]){variation}, 1,
		&kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
	CTFontDescriptorRef descriptor = CTFontDescriptorCreateWithAttributes(attributes);
	CTFontRef font = CTFontCreateCopyWithAttributes(base, CTFontGetUnitsPerEm(base), NULL, descriptor);
	CFRelease(descriptor);
	CFRelease(attributes);
	CFRelease(variation);
	CFRelease(number);
	CFRelease(key);
	return font;
}

// 名称以 . 开头的是系统内部使用的字体，不能按名称创建，需要从文件中找。
static CTFontRef create_from_file(const char *path, CFStringRef name) {
	CFURLRef url = CFURLCreateFromFileSystemRepresentation(NULL, (const UInt8 *)path, (CFIndex)SDL_strlen(path), false);
	CFArrayRef descriptors = url ? CTFontManagerCreateFontDescriptorsFromURL(url) : NULL;
	CTFontRef font = NULL;
	for (CFIndex i = 0; !font && descriptors && i < CFArrayGetCount(descriptors); i++) {
		CTFontDescriptorRef descriptor = CFArrayGetValueAtIndex(descriptors, i);
		CFStringRef other = CTFontDescriptorCopyAttribute(descriptor, kCTFontNameAttribute);
		if (other && CFEqual(other, name)) font = CTFontCreateWithFontDescriptor(descriptor, 16, NULL);
		if (other) CFRelease(other);
	}
	if (descriptors) CFRelease(descriptors);
	if (url) CFRelease(url);
	return font;
}

FontOutlines *font_outlines_create(const char *path, const char *name, float weight) {
	CFStringRef string = CFStringCreateWithCString(NULL, name, kCFStringEncodingUTF8);
	CTFontRef base = !string ? NULL : *name == '.' ? create_from_file(path, string) : CTFontCreateWithName(string, 16, NULL);
	CFStringRef actual = base ? CTFontCopyPostScriptName(base) : NULL;
	FontOutlines *outlines = NULL;
	if (actual && CFEqual(actual, string)) outlines = SDL_calloc(1, sizeof *outlines); // 没有安装时系统会返回其他字体
	if (outlines) outlines->font = create_weighted(base, weight);
	if (outlines && !outlines->font) {
		SDL_free(outlines);
		outlines = NULL;
	}
	if (actual) CFRelease(actual);
	if (base) CFRelease(base);
	if (string) CFRelease(string);
	return outlines;
}

void font_outlines_destroy(FontOutlines *outlines) {
	if (!outlines) return;
	CFRelease(outlines->font);
	SDL_free(outlines);
}

// MARK: ---Glyph---
enum { MAX_POINTS = 4096, MAX_CONTOURS = 256 };

typedef struct GlyphPoints {
	Sint16 x[MAX_POINTS], y[MAX_POINTS];
	bool on_curve[MAX_POINTS];
	Uint16 ends[MAX_CONTOURS]; // 每个轮廓最后一个点
	int count, contour_count, first; // first 为正在添加的轮廓的第一个点
	bool failed;
} GlyphPoints;

static void add_point(GlyphPoints *points, CGPoint point, bool on_curve) {
	if (points->count == MAX_POINTS) {
		points->failed = true;
		return;
	}
	points->x[points->count] = (Sint16)SDL_lround(point.x);
	points->y[points->count] = (Sint16)SDL_lround(point.y);
	points->on_curve[points->count++] = on_curve;
}

static void end_contour(GlyphPoints *points) {
	int first = points->first, last = points->count - 1;
	// 轮廓自动闭合，不需要重复起点。
	if (last > first && points->on_curve[last] && points->x[last] == points->x[first] && points->y[last] == points->y[first]) points->count--;
	if (points->count > first) {
		if (points->contour_count == MAX_CONTOURS) points->failed = true;
		else points->ends[points->contour_count++] = (Uint16)(points->count - 1);
	}
	points->first = points->count;
}

static void add_element(void *context, const CGPathElement *element) {
	GlyphPoints *points = context;
	switch (element->type) {
		case kCGPathElementMoveToPoint:
			end_contour(points);
			add_point(points, element->points[0], true);
			break;
		case kCGPathElementAddLineToPoint: add_point(points, element->points[0], true); break;
		case kCGPathElementAddQuadCurveToPoint:
			add_point(points, element->points[0], false);
			add_point(points, element->points[1], true);
			break;
		case kCGPathElementAddCurveToPoint: points->failed = true; break; // glyf 格式只有二次曲线，hvgl 也是
		case kCGPathElementCloseSubpath: end_contour(points); break;
	}
}

static Uint8 *put_u16(Uint8 *out, int value) {
	*out++ = (Uint8)(value >> 8);
	*out++ = (Uint8)value;
	return out;
}

size_t font_outlines_write_glyph(const FontOutlines *outlines, Uint16 glyph, Uint8 *data, size_t size) {
	if (size < 12) return 0;
	SDL_memset(data, 0, 12); // 没有轮廓的字形
	CGPathRef path = CTFontCreatePathForGlyph(outlines->font, glyph, NULL);
	if (!path) return 12; // 空格等
	GlyphPoints *points = SDL_calloc(1, sizeof *points);
	size_t written = 12;
	if (points) {
		CGPathApply(path, points, add_element);
		end_contour(points);
	}
	int count = points ? points->count : 0;
	size_t needed = 12 + (size_t)(points ? points->contour_count : 0) * 2 + (size_t)count * 5;
	if (count && !points->failed && needed <= size) {
		int low_x = points->x[0], high_x = low_x, low_y = points->y[0], high_y = low_y;
		for (int i = 1; i < count; i++) {
			low_x = SDL_min(low_x, points->x[i]);
			high_x = SDL_max(high_x, points->x[i]);
			low_y = SDL_min(low_y, points->y[i]);
			high_y = SDL_max(high_y, points->y[i]);
		}
		Uint8 *out = put_u16(data, points->contour_count);
		out = put_u16(put_u16(put_u16(put_u16(out, low_x), low_y), high_x), high_y);
		for (int i = 0; i < points->contour_count; i++) out = put_u16(out, points->ends[i]);
		out = put_u16(out, 0); // 没有微调指令
		// 笔画之间互相重叠，第一个点的 0x40 让 FreeType 处理好重叠处的边缘。
		for (int i = 0; i < count; i++) *out++ = (Uint8)(points->on_curve[i] | (i ? 0 : 0x40));
		for (int i = 0; i < count; i++) out = put_u16(out, points->x[i] - (i ? points->x[i - 1] : 0));
		for (int i = 0; i < count; i++) out = put_u16(out, points->y[i] - (i ? points->y[i - 1] : 0));
		written = (size_t)(out - data);
	}
	SDL_free(points);
	CGPathRelease(path);
	return written;
}
