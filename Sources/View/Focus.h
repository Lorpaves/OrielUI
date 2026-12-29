#pragma once
#include "View.h"

// 键盘焦点。哪些视图可以获得焦点由 View 的 focus_rule 决定，切换顺序与子视图的添加顺序一致。
// 同一棵树最多一个视图有焦点，点击按钮不会改变它。

// 返回正在接收键盘的视图。没有，或者它已经隐藏、关闭时返回 NULL。
View *focus_get(View *root);

// 把焦点移到 view，NULL 表示取消。返回 true 时需要重新 view_draw。
// 位于 ScrollView 中看不见的地方时，会滚动到能看见为止。
bool focus_set(View *root, View *view);

// 与按下 Tab 相同，到末尾后回到开头。
bool focus_move(View *root, bool backward);

// 以下由 View 调用。
bool focus_set_clicked(View *root, View *view); // 与 focus_set 相同，但不滚动，点击的位置才不会移动
bool focus_handle_key(View *root, const SDL_KeyboardEvent *key);
bool focus_handle_text(View *root, TextEvent *event);
bool focus_draw_ring(const View *view, ViewDrawContext *ctx);
