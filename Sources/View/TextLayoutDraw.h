#pragma once
#include "Text/TextLayoutManager.h"
#include "View.h"

// 画出看得见的段落，包括渲染属性和列表的标记，相当于依次调用 NSTextLayoutFragment 的 drawAtPoint:inContext:。
// 不包括选中的底色、光标和视图附件。在 ViewClass 的 draw_content 中调用，origin 为容器左上角的位置，与视图的 x、y 使用同一坐标。
bool text_layout_manager_draw(TextLayoutManager *manager, SDL_FPoint origin, SDL_Color color, SDL_Color link_color, ViewDrawContext *ctx);
// 上面的分为两部分，在中间画选中的底色时分别调用：先画表格的背景和边框，再画文字。
bool text_layout_manager_draw_tables(TextLayoutManager *manager, SDL_FPoint origin, ViewDrawContext *ctx);
bool text_layout_manager_draw_text(TextLayoutManager *manager, SDL_FPoint origin, SDL_Color color, SDL_Color link_color, ViewDrawContext *ctx);
// 只画 range 中的字，不包括列表的标记，用于拖动文字的预览图。
bool text_layout_manager_draw_range(TextLayoutManager *manager, StringRange range, SDL_FPoint origin, SDL_Color color, SDL_Color link_color, ViewDrawContext *ctx);
// 只画一段，不包括它所在的格子。
bool text_layout_manager_draw_fragment(TextLayoutManager *manager, int fragment, SDL_FPoint origin, SDL_Color color, SDL_Color link_color, ViewDrawContext *ctx);
