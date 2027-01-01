#pragma once
#include "OrielUI.h"

// 用 application_run 编写的多窗口应用，返回值用作 main 的返回值。
int window_demo_run(void);
// 打开一个窗口，也用于 --review window。did_change 在窗口增减或者点击之后调用，可以为 NULL。
Window *window_demo_open(void);
void window_demo_reset(void (SDLCALL *did_change)(void)); // 关闭全部窗口，重新开始计数
int window_demo_get_clicks(void);
void window_demo_set_asks(bool asks); // 关闭之前先询问
void window_demo_set_ends_editing(bool ends); // 点空白处取消输入，包括已经打开的窗口
View *window_demo_create_box(void);   // 可以放方块的框
View *window_demo_create_chip(void);  // 可以拖到任何一个框中的方块
