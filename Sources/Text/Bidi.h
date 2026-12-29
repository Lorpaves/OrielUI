#pragma once
#include <SDL3/SDL.h>

// 含有希伯来文、阿拉伯文等从右向左的文字时才需要计算层级。
bool bidi_is_right_to_left(Uint32 codepoint);

// 按 Unicode 双向算法（UAX #9）计算一个段落中每个字符的层级，奇数为从右向左。返回段落本身的层级。
// 段落方向由第一个有方向的字符决定。支持隔离符（LRI、RLI、FSI），忽略已不推荐使用的嵌入和覆盖控制符。
// 内存不足时返回 -1。
int bidi_get_levels(const Uint32 *codepoints, int count, Uint8 *levels);
