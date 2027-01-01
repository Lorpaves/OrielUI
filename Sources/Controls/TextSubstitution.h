#pragma once
#include "Platform/SystemTextCheck.h"

// 一边输入一边替换，由 TextView 使用。macOS 使用系统的规则，其他系统由这里处理引号、破折号和网址，没有文本替换和自动纠正。
// 与 system_text_check 相同，用 text_substitution_free 释放。
int text_substitution_find(const char *text, size_t length, size_t from, size_t to, Uint32 types, int document, SystemTextCheck **checks);
// 不使用系统的功能，测试也使用。
int text_substitution_find_plain(const char *text, size_t length, size_t from, size_t to, Uint32 types, SystemTextCheck **checks);
void text_substitution_free(SystemTextCheck *checks, int count);
