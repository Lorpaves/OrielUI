#pragma once
#include <SDL3/SDL.h>

// 九宫格和平铺的计算，由 Image 使用。横向和纵向分别分段，两个方向组合起来就是要画的每一块。
// 规则与 NSImage 相同：两端保持原样，中间拉伸或重复。放不下时先裁掉左边和上边。

typedef struct ImageAxis {
	int size;         // 原图的像素数
	int low, high;    // 两端不拉伸的像素数
	int start, count; // 中间的部分，至少 1 个像素
	float unit;       // 每个像素的逻辑长度
	bool tiles;       // 中间重复，否则拉伸
	// 平铺时使用 image_create_tiles 重新排列过的图片：中间重复 repeats 次，每一段的两侧各多出 padding 个像素。
	int repeats, padding;
} ImageAxis;

// 从 start 到 end（逻辑长度）显示图片中从 from 到 to 的部分（0–1）。
typedef struct ImageSpan {
	float start, end, from, to;
} ImageSpan;

// natural 为原图的逻辑长度，low 和 high 为两端不拉伸的逻辑长度。
ImageAxis image_axis_create(int size, float natural, float low, float high, bool tiles);
// 把 length 分段写入 spans，返回个数。spans 为 NULL 时只返回最多需要多少个。
int image_axis_split(const ImageAxis *axis, float length, ImageSpan *spans);
// 平铺用的图片。中间提前重复到足够大，画的时候不需要太多块；接缝两侧留有相邻的像素，放大后也是平滑的。
SDL_Surface *image_create_tiles(SDL_Surface *surface, const ImageAxis *x, const ImageAxis *y);
