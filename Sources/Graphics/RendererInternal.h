#pragma once
#include "Renderer.h"

// Renderer.c、RenderFrame.c、RenderFilter.c、RenderCapture.c 和 Blur.c 共用的部分，其他文件不要使用。

// 途中的画面使用半精度浮点，多次相加后仍然平滑。
#define RENDER_FLOAT_FORMAT SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT
// 输出为 RENDER_FLOAT_FORMAT 的几种管线，即 pipelines[1] 中的图片，首次使用时创建。
bool renderer_prepare_float_pipelines(Renderer *renderer);
void renderer_prepare_filter_pipeline(Renderer *renderer); // 这个平台没有对应的着色器时，filter_pipeline 仍为 NULL
// 这一帧使用的纹理，大小相同时跨帧复用。只能在 renderer_prepare_groups 中调用。
SDL_GPUTexture *renderer_acquire_target(Renderer *renderer, SDL_GPUTextureFormat format, int width, int height);

// 边长为 1 的方形，绘制时再移动和放大到需要的位置。
void render_set_unit_quad(TextVertex vertices[6], SDL_FColor color);
// 把 texture 画到 target 中，它们都以物理像素为单位。vertices 为 render_set_unit_quad 填写的方形。
void renderer_draw_quad(Renderer *renderer, const RenderFrame *frame, SDL_GPUGraphicsPipeline *pipeline, SDL_GPUTexture *texture,
	Uint32 vertices, SDL_FRect target, Uint32 mask);

// 离屏组和画布现在的格式。
SDL_GPUTextureFormat renderer_get_format(const Renderer *renderer);
// 与 owner 共用显卡和着色器，其余各自独立，互不影响。
bool renderer_init_offscreen(Renderer *renderer, Renderer *owner);
// 释放已经上传的图片和离屏纹理，下次使用时重新上传。
void renderer_release_textures(Renderer *renderer);
// 把 list 中的全部内容画到 frame。
bool renderer_draw_list(Renderer *renderer, RenderFrame *frame);

// page 中的组使用了滤镜时，分配需要的纹理，以及画完 texture 之后得到 result。
bool filter_prepare(Renderer *renderer, GroupPage *page);
bool filter_render(Renderer *renderer, RenderFrame *frame, const GroupPage *page);
