#pragma once
#include <stdint.h>

float minf(float x, float y);
float maxf(float x, float y);

// 半精度浮点，用于 HDR 图片。微软的编译器没有 _Float16，所以自己换算，结果与它相同。
#define HALF_ONE 0x3C00 // 1.0
float half_to_float(uint16_t half);
uint16_t half_from_float(float value);
