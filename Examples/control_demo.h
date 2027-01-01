#pragma once
#include "OrielUI.h"

// 逐个验收组件：左边选择组件，右边同时显示浅色和深色的样子。返回值用作 main 的返回值。
// name 为组件的名称，如 "switch"，见 control_demo.c 中的 pages。为 NULL 或没有这个组件时从第一个开始。
int control_demo_run(const char *name);
