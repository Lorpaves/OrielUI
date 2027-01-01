#pragma once
#include "View/Dragging.h"

// 拖动颜色，由 ColorWell 和颜色面板共用。可以拖到其他应用，也可以从其他应用拖进来。
// 在按住移动时调用，预览图为一个小方块，中心对准指针。
bool color_drag_begin(View *view, SDL_Color color, SDL_FPoint location, const DraggingSource *source);
bool color_drag_read(const DraggingInfo *info, SDL_Color *color); // 在 perform 中调用，没有颜色时返回 false
DragOperation color_drag_get_operation(const DraggingInfo *info); // 接收时使用，先是 GENERIC，没有时为复制
