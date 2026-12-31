#pragma once
#include "View.h"

// 列表复用和弹出菜单内部使用：直接转移引用，不增减引用，不标记布局，也没有动画。
void view_attach_subview(View *self, View *subview);
void view_detach_subview(View *subview);
// 播放消失的动画后销毁 subview。现在没有动画时返回 false，subview 仍然是子视图。
bool view_dismiss_subview(View *subview);
