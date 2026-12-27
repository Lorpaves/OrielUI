#pragma once
#include "View.h"

typedef enum ImageFit {
	IMAGE_FIT_CONTAIN, // 完整显示，可能留白
	IMAGE_FIT_COVER,   // 铺满，裁掉多余部分
	IMAGE_FIT_FILL     // 拉伸铺满，不保持比例
} ImageFit;

// 圆角和边框沿用 base 的设置，留白和裁切的位置由 base.alignment_x / alignment_y 决定。
typedef struct Image {
	View base;
	SDL_Surface *surface; // 由 Image 持有。替换时先销毁旧的，再重新 view_layout 和 view_draw
	ImageFit fit;
} Image;

// 支持 PNG 和 BMP。失败时返回 NULL，原因见 SDL_GetError。
Image *image_create(const char *path);

// path 为 NULL 时创建空图片，之后可自行设置 surface。加载失败返回 false，image 仍可安全使用。
bool image_init(Image *image, const char *path);

// 释放 surface，不释放 Image 本身。
void image_deinit(Image *image);
