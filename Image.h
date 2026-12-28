#pragma once
#include "View.h"

struct ImageAnimation;

typedef enum ImageFit {
	IMAGE_FIT_CONTAIN, // 完整显示，可能留白
	IMAGE_FIT_COVER,   // 铺满，裁掉多余部分
	IMAGE_FIT_FILL     // 拉伸铺满，不保持比例
} ImageFit;

// 切换图片的动画。途中又切换时，正在消失的可能不止一张，超出时去掉最早的。
enum { IMAGE_FADE_COUNT = 4 };

typedef struct ImageFade {
	bool tracked;
	SDL_Surface *current; // 上次看到的 surface，与下面的一样各自持有一份引用
	struct { SDL_Surface *surface; float weight; } old[IMAGE_FADE_COUNT]; // 开始切换时各占多少，合计不超过 1
	int old_count;
	int changes;    // 切换过的次数
	float shown;    // 显示到第几次，动画途中为小数
	float distance; // 开始切换时与 changes 的差距，0 表示还没有绘制过
	float progress; // 上次绘制时，current 出现的比例
} ImageFade;

// 圆角和边框沿用 base 的设置，留白和裁切的位置由 base.alignment_x / alignment_y 决定。
typedef struct Image {
	View base;
	// 当前显示的画面，由 Image 持有。自行替换时先销毁旧的，再重新 view_layout 和 view_draw。
	// 在动画中替换时淡入淡出，动图播放到下一帧不算。
	SDL_Surface *surface;
	ImageFit fit;
	int natural_width, natural_height; // 原图尺寸，用于排版。为 0 时使用 surface 的尺寸

	// 动图由 view_update 推进，每次只解码一帧。静态图片为 NULL，播放完毕后也会变为 NULL。
	struct ImageAnimation *animation;
	bool paused;
	Uint32 frame_duration;  // 当前帧的显示时长，毫秒
	Uint64 next_frame_time; // 0 表示尚未开始计时

	ImageFade fade;
} Image;

// 支持 PNG、JPEG、WebP、AVIF、GIF、TIFF、SVG 等 SDL_image 能解码的格式。
// 在 macOS 上还支持 HEIC、相机 RAW、PSD、OpenEXR 等系统能解码的格式。
// HDR 图片在支持的屏幕上会显示超出普通白色的亮度。
// 失败时返回 NULL，原因见 SDL_GetError。
Image *image_create(const char *path);

// path 为 NULL 时创建空图片，之后可自行设置 surface。加载失败返回 false，image 仍可安全使用。
bool image_init(Image *image, const char *path);

// 解码时直接把最长边缩小到 max_size 像素以内，适合缩略图，排版仍使用原图尺寸。
// 清晰显示需要的像素数是显示尺寸乘以屏幕缩放比例。
bool image_init_scaled(Image *image, const char *path, int max_size);

// 释放画面和动画，不释放 Image 本身。
void image_deinit(Image *image);

// 把 surface 画到 rect，坐标与 View 相同，但需要自行加上 ctx 的 offset。source 为使用图片的哪一部分，以 0–1 表示。
bool image_draw_surface(ViewDrawContext *ctx, SDL_Surface *surface, SDL_FRect rect, SDL_FRect source);
