#pragma once
#include "OrielUI.h"

// 逐项验收：每页只有一个效果，写明怎样操作、应该看到什么。用左右方向键或按钮换页。
typedef struct ReviewDemo ReviewDemo;

// name 为页的名称，如 "press"，见 review_demo.c 中的 pages。为 NULL 或没有这一页时从第一页开始。
ReviewDemo *review_create(View *root, Renderer *renderer, const char *name, bool *layout_dirty);
void review_destroy(ReviewDemo *review);
void review_handle_event(ReviewDemo *review, const SDL_Event *event);
// 把屏幕刷新的时间换成动画使用的时间，慢放时走得更慢。
Uint64 review_get_time(ReviewDemo *review, Uint64 now);
// 反过来，把 view_update 要求的时间换成实际的时间。
Uint64 review_get_wake_time(const ReviewDemo *review, Uint64 next);
