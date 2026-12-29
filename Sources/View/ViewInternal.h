#pragma once
#include "View.h"

// View.c、ViewLayout.c、ViewEvent.c、ViewDraw.c 和 Animation.c 共用的部分，其他文件不要使用。

// 普通 View 的 draw_content，什么也不画。
bool SDLCALL view_draw_default_content(const View *view, ViewDrawContext *ctx);

bool view_has_transform(const View *view);
void view_get_rotation(const View *view, float *cosine, float *sine);
SDL_FPoint view_to_parent_delta(const View *view, SDL_FPoint delta); // 与 view_to_local_delta 相反

// 更新 displayed，父视图需要先更新。隐藏时视为没有显示过，再次显示时直接出现在新的位置。
void view_update_displayed(View *view);
