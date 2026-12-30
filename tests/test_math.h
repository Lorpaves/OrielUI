#pragma once
#include "Foundation/math.h"
#include <assert.h>
#include <float.h>
#include <stdio.h>
#include <string.h>

static void test_half_float(void) {
	static const struct { float value; uint16_t half; } known[] = {
		{0, 0}, {-0.0f, 0x8000}, {1, HALF_ONE}, {-2, 0xC000}, {0.5f, 0x3800}, {65504, 0x7BFF},
		{65519, 0x7BFF}, {65520, 0x7C00}, {1e10f, 0x7C00}, {-1e10f, 0xFC00}, // 超出范围时为无穷大
		{0x1p-14f, 0x0400}, {0x1p-24f, 0x0001}, {0x1p-26f, 0}, // 非常小的数
		{0x1p-25f, 0}, {0x3p-25f, 0x0002}, {1 + 0x1p-11f, 0x3C00}, {1 + 0x3p-11f, 0x3C02} // 正好一半时取偶数
	};
	for (size_t i = 0; i < sizeof known / sizeof *known; i++) assert(half_from_float(known[i].value) == known[i].half);
	assert(half_to_float(HALF_ONE) == 1 && half_to_float(0x7BFF) == 65504 && half_to_float(0x0001) == 0x1p-24f);
	for (int half = 0; half <= 0xFFFF; half++) {
		float value = half_to_float((uint16_t)half);
		if (value != value) assert((half_from_float(value) & 0x7FFF) > 0x7C00); // NaN
		else assert(half_from_float(value) == half);
	}
#ifdef __FLT16_MAX__
	// 编译器支持 _Float16 时，与它逐一比较。间隔为质数，经过各种大小和各种舍入。
	for (uint64_t bits = 0; bits <= UINT32_MAX; bits += 4099) {
		uint32_t pattern = (uint32_t)bits;
		float value;
		memcpy(&value, &pattern, sizeof value);
		if (value != value) continue;
		_Float16 expected = (_Float16)value;
		uint16_t half = half_from_float(value);
		assert(memcmp(&half, &expected, sizeof half) == 0 && half_to_float(half) == (float)expected);
	}
#endif
	printf("PASS: %s\n", __func__);
}
