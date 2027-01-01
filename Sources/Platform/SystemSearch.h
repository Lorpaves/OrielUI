#pragma once
#include <SDL3/SDL.h>

// 在浏览器中搜索选中的文字。macOS 使用系统设置的搜索引擎，与 NSTextView 相同；其他系统没有这样的设置，使用必应。
const char *system_search_get_provider(void); // 搜索引擎的名称，下次调用之前有效
void system_search_perform(const char *text);
