#pragma once
#include <SDL3/SDL_gpu.h>

// 模糊，由阴影、毛玻璃和滤镜共用。只处理纹理，不知道里面是什么内容。
// 每次缩小一半，再横向、纵向各模糊一次。范围大时，缩小后再模糊快得多。
//
//	1. 生成绘制命令时，用 blur_init 决定怎样模糊。
//	2. 绘制之前，用 blur_prepare 准备途中需要的纹理。
//	3. 把画面画到 steps[0]，用 blur_shrink 继续缩小，再用 blur_render 模糊。levels 不为 0 时，steps[0] 的大小为原来的一半。
typedef struct Renderer Renderer;
typedef struct RenderList RenderList;
typedef struct RenderFrame RenderFrame;

enum { BLUR_MAX_TAPS = 13, BLUR_MAX_LEVELS = 8, BLUR_MAX_STEPS = BLUR_MAX_LEVELS + 4 };

typedef struct Blur {
	int margin;             // 四周需要留出的像素
	int levels;             // 缩小几次
	int tap_count;          // 每个方向取样几次
	float taps[BLUR_MAX_TAPS]; // 每次取样的距离，单位为缩小后的像素
	Uint32 first_vertex;    // 几个边长为 1 的方形，先是不变的颜色，再是每次取样所占的比例
} Blur;

// 正态分布的宽度为 variance，单位为物理像素的平方。exact 为假时在有限的范围内结束，用于阴影。
bool blur_init(Blur *blur, RenderList *list, float variance, int levels, bool exact);
int blur_get_levels(float sigma); // 标准差为 sigma 时，缩小几次看不出差别

// width 和 height 为缩小之前的大小，以下相同。
bool blur_prepare(const Blur *blur, Renderer *renderer, int width, int height, SDL_GPUTexture **steps);
// 画满整张 target，内容为 source。taps 不为 NULL 时，沿横向或纵向移动后多次相加。这里的 width 和 height 为 target 的大小。
bool blur_draw_step(const Blur *blur, Renderer *renderer, RenderFrame *frame, SDL_GPUTexture *source, SDL_GPUTexture *target,
	int width, int height, const float *taps, bool vertical);
// 返回缩小后的画面，也在 steps 中。
SDL_GPUTexture *blur_shrink(const Blur *blur, Renderer *renderer, RenderFrame *frame, SDL_GPUTexture *const *steps, int width, int height);
// source 为缩小后的画面。返回最后的结果，也在 steps 中。
SDL_GPUTexture *blur_render(const Blur *blur, Renderer *renderer, RenderFrame *frame, SDL_GPUTexture *source, SDL_GPUTexture *const *steps, int width, int height);
