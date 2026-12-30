#pragma once
#include <SDL3/SDL.h>

typedef struct ImageAnimation ImageAnimation;

typedef struct LoadedImage {
	SDL_Surface *surface;      // 第一帧，已摆正并转为 sRGB。HDR、16 位和颜色超出 sRGB 的图片为半精度浮点
	int width, height;         // 原图摆正后的尺寸，surface 可能更小
	ImageAnimation *animation; // 静态图片为 NULL
	Uint32 duration;           // 第一帧的显示时长，毫秒
} LoadedImage;

// 常规格式和动图由 SDL_image 解码，其余交给系统解码器（见 SystemImage.h）。
// max_size 限制解码后的最长边，0 表示不限制。大图只显示缩略图时可以明显减少内存占用。
// 失败时返回 false，原因见 SDL_GetError。
bool image_load_file(const char *path, int max_size, LoadedImage *image);
bool image_load_memory(const void *data, size_t size, int max_size, LoadedImage *image);

// 解码下一帧，duration 为显示时长，毫秒。达到播放次数或出错时返回 NULL。
SDL_Surface *image_animation_next(ImageAnimation *animation, Uint32 *duration);
void image_animation_destroy(ImageAnimation *animation);
