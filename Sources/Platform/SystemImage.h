#pragma once
#include <SDL3/SDL.h>

// 系统解码器，补充 SDL_image 做不到的部分：HEIC、相机 RAW、PSD 等格式，HDR 和 16 位色深，
// P3 等广色域的照片，大图直接解码成小图，以及读取色彩配置。目前只有 macOS（ImageIO），其他平台打开时返回 NULL。
typedef struct SystemImage SystemImage;

typedef struct SystemImageInfo {
	int width, height; // 文件中的尺寸，未按方向摆正
	int orientation;   // EXIF 方向，1–8
	int frame_count;   // 动画的帧数，静态图片为 1
	bool preferred;    // 用 SDL_image 解码会丢失色深、亮度或颜色
} SystemImageInfo;

// data 在关闭之前必须保持有效。
SystemImage *system_image_open(const void *data, size_t size, SystemImageInfo *info);
void system_image_close(SystemImage *image);

// 解码一帧并转为 sRGB，最长边不超过 max_size，不处理方向。
// HDR 和 16 位图片，以及颜色超出 sRGB 的图片返回半精度浮点，仍按 sRGB 曲线编码，数值可以小于 0 或大于 1。
SDL_Surface *system_image_decode(SystemImage *image, int frame, int max_size, Uint32 *duration);

// 按图片自带的色彩配置把 SDL_image 解码的结果转为 sRGB。会接管 surface，无需转换时原样返回。
SDL_Surface *system_image_convert_color(SystemImage *image, SDL_Surface *surface);
