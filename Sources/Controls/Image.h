#pragma once
#include "View/ImageDraw.h"
#include "View/View.h"

struct ImageAnimation;

typedef enum ImageFit {
	IMAGE_FIT_CONTAIN, // 完整显示，可能留白
	IMAGE_FIT_COVER,   // 铺满，裁掉多余部分
	IMAGE_FIT_FILL     // 拉伸铺满，不保持比例
} ImageFit;

// 与 NSImage 的 resizingMode 相同，中间的部分怎样填满。
typedef enum ImageResizingMode {
	IMAGE_RESIZING_STRETCH, // 拉伸
	IMAGE_RESIZING_TILE     // 平铺，从左上角开始重复，最后一块裁掉多余的部分
} ImageResizingMode;

// 平铺用的图片，由 Image 管理。
typedef struct ImageTiles {
	SDL_Surface *surface;
	SDL_PropertiesID source; // 从哪一张图片得到
	ImageAxis columns, rows;
	bool used;
} ImageTiles;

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
	// 九宫格，与 NSImage 的 capInsets 相同：四边各留出多少保持原样，只有中间拉伸或平铺，适合聊天气泡和带花纹的边框。
	// 单位与 natural_width 相同。设置了它或者使用平铺时，总是铺满内容区，不使用 fit。
	// 这时如果有子视图，大小由子视图和 padding 决定，气泡会随里面的文字变大：
	//
	//	bubble->cap_insets = (EdgeInset){.top = 16, .bottom = 16, .left = 20, .right = 20};
	//	view_add_subview(&bubble->base, &label->base);
	EdgeInset cap_insets;
	ImageResizingMode resizing_mode;
	// 单色图标：只使用图片的不透明度，颜色全部换成 tint_color，可以带动画。
	bool tinted;
	SDL_Color tint_color; // 默认黑色，深色外观为白色
	int natural_width, natural_height; // 原图尺寸，用于排版。为 0 时使用 surface 的尺寸

	// 动图由 view_update 推进，每次只解码一帧。静态图片为 NULL，播放完毕后也会变为 NULL。
	struct ImageAnimation *animation;
	bool paused;
	Uint32 frame_duration;  // 当前帧的显示时长，毫秒
	Uint64 next_frame_time; // 0 表示尚未开始计时

	ImageFade fade;
	ImageTiles tiles[IMAGE_FADE_COUNT + 1];
} Image;

// 支持 PNG、JPEG、WebP、AVIF、GIF、TIFF、SVG 等 SDL_image 能解码的格式。
// 在 macOS 上还支持 HEIC、相机 RAW、PSD、OpenEXR 等系统能解码的格式。
// HDR 图片在支持的屏幕上会显示超出普通白色的亮度。
// 失败时返回 NULL，原因见 SDL_GetError。
Image *image_create(const char *path);
static inline View *image_as_view(Image *control) { return control ? &control->base : NULL; }

// path 为 NULL 时创建空图片，之后可自行设置 surface。加载失败返回 false，image 仍可安全使用。
bool image_init(Image *image, const char *path);

// 解码时直接把最长边缩小到 max_size 像素以内，适合缩略图，排版仍使用原图尺寸。
// 清晰显示需要的像素数是显示尺寸乘以屏幕缩放比例。
bool image_init_scaled(Image *image, const char *path, int max_size);
// 换成 surface，多持有一份引用，返回之后调用者可以立即 SDL_DestroySurface。动图停止播放，大小改为 surface 的尺寸。可以为 NULL。
void image_set_surface(Image *image, SDL_Surface *surface);
void image_set_natural_size(Image *image, int width, int height); // 排版使用的尺寸，如高分屏图片的一半。为 0 时使用 surface 的尺寸
void image_set_tint_color(Image *image, SDL_Color color);         // 同时打开 tinted，a 为 0 时关闭
void image_set_fit(Image *image, ImageFit fit);
void image_set_cap_insets(Image *image, EdgeInset cap_insets);
void image_set_resizing_mode(Image *image, ImageResizingMode resizing_mode);

// 释放画面和动画，不释放 Image 本身。
void image_deinit(Image *image);
