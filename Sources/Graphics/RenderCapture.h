#pragma once
#include "Renderer.h"

// 画成图片，不经过窗口。由 view_cache_display 使用：
//
//	Renderer *offscreen = renderer_begin_capture(renderer, width, height, scale);
//	…在 offscreen 的 list 中加入绘制命令…
//	SDL_Surface *surface = renderer_finish_capture(offscreen);
//
// offscreen 与 renderer 共用显卡和着色器，绘制命令、字形和图片各自独立，所以不影响窗口中正在显示的内容。
// width 和 height 为像素，最大 16384。失败时返回 NULL。
Renderer *renderer_begin_capture(Renderer *renderer, int width, int height, float scale);
// 画完并读回内存，需要等待显卡。没有画到的地方是透明的。
// 一般为 RGBA32，有 HDR 或广色域的内容时为半精度浮点，与 image_load_file 的结果相同。失败时返回 NULL。
SDL_Surface *renderer_finish_capture(Renderer *offscreen);
