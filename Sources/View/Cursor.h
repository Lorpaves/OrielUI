#pragma once
#include <SDL3/SDL.h>

// 用图片作为指针的形状，与 NSCursor 的 initWithImage:hotSpot: 相同。结果和系统的形状一样使用，赋给 View 的 cursor，或者由 cursor_for_location 返回：
//
//	SDL_SystemCursor brush = cursor_create(surface, 2, (SDL_FPoint){4, 28});
//	canvas->cursor = brush;
//
// scale 为每个逻辑单位的像素数，如 2 为高分屏的图片。hot_spot 为尖端的位置，以图片的左上角为原点，逻辑单位。
// image 会复制一份。失败时返回 SDL_SYSTEM_CURSOR_DEFAULT。
SDL_SystemCursor cursor_create(SDL_Surface *image, float scale, SDL_FPoint hot_spot);
// 不再使用之后释放，系统的形状什么也不做。
void cursor_destroy(SDL_SystemCursor cursor);

// 隐藏指针，直到鼠标移动，与 NSCursor 的 setHiddenUntilMouseMoves: 相同。输入框在打字时使用，不会挡住文字。
void cursor_set_hidden_until_mouse_moves(bool hidden);
