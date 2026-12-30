#pragma once
#include "Graphics/ImageSlices.h"
#include "View.h"

// 在视图中画图片，由 Image、Shape 和富文本使用，也可以在自己的 draw_content 中使用。

// 把 surface 画到 rect，坐标与 View 相同，但需要自行加上 ctx 的 offset。source 为使用图片的哪一部分，以 0–1 表示。
bool image_draw_surface(ViewDrawContext *ctx, SDL_Surface *surface, SDL_FRect rect, SDL_FRect source);
// 只使用 mask 的不透明度，画成 color。
bool image_draw_mask(ViewDrawContext *ctx, SDL_Surface *mask, SDL_FRect rect, SDL_Color color);
// tint 不为 NULL 时与 image_draw_mask 相同。adds 为真时与已有的内容相加，用于淡入淡出。
bool image_draw_part(ViewDrawContext *ctx, SDL_Surface *surface, SDL_FRect rect, SDL_FRect source, bool adds, const SDL_Color *tint);
// 画九宫格或平铺的图片，columns 和 rows 为 image_axis_split 的结果，从 origin 开始。
bool image_draw_slices(ViewDrawContext *ctx, SDL_Surface *surface, SDL_FPoint origin, const ImageSpan *columns, int column_count,
	const ImageSpan *rows, int row_count, bool adds, const SDL_Color *tint);
// 只保留已经画好的内容中位于 mask 以内的部分，在组中最后调用。之前的内容需要已经用 ctx->clip 限制在 rect 以内。
bool image_apply_mask(ViewDrawContext *ctx, SDL_Surface *mask, SDL_FRect rect);
// 与 image_apply_mask 相同，但按渐变的不透明度，颜色不起作用。gradient 的 start 和 end 相对于 area，坐标需要加上 ctx 的 offset。
bool image_apply_gradient_mask(ViewDrawContext *ctx, const Gradient *gradient, SDL_FRect area);
// 与 image_draw_mask 相同，但颜色为渐变。gradient 的 start 和 end 相对于 area，坐标与 rect 相同。
bool image_draw_mask_gradient(ViewDrawContext *ctx, SDL_Surface *mask, SDL_FRect rect, const Gradient *gradient, SDL_FRect area, bool adds);
