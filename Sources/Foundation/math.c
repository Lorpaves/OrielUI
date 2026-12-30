#include "math.h"
#include <string.h>

float minf(float x, float y) {
	return (x < y ? x : y);
}
float maxf(float x, float y) {
	return (x > y ? x : y);
}

static uint32_t get_bits(float value) {
	uint32_t bits;
	memcpy(&bits, &value, sizeof bits);
	return bits;
}

static float from_bits(uint32_t bits) {
	float value;
	memcpy(&value, &bits, sizeof value);
	return value;
}

// 半精度依次为 1 位符号、5 位指数、10 位小数，单精度为 1、8、23 位。
float half_to_float(uint16_t half) {
	uint32_t sign = (uint32_t)(half & 0x8000) << 16, bits = (uint32_t)(half & 0x7FFF) << 13;
	if ((half & 0x7C00) == 0x7C00) return from_bits(sign | 0x7F800000 | bits); // 无穷大和 NaN
	return from_bits(sign | get_bits(from_bits(bits) * 0x1p112f)); // 两种指数的起点相差 112
}

uint16_t half_from_float(float value) {
	uint32_t bits = get_bits(value), sign = bits >> 16 & 0x8000;
	bits &= 0x7FFFFFFF;
	if (bits > 0x7F800000) return (uint16_t)(sign | 0x7E00); // NaN
	if (bits >= 0x47800000) return (uint16_t)(sign | 0x7C00); // 65536 以上为无穷大
	// 小于 2^-14 时没有完整的小数。加上 0.5 后，最低的几位正好是结果，舍入由加法完成。
	if (bits < 0x38800000) return (uint16_t)(sign | (get_bits(from_bits(bits) + 0.5f) - 0x3F000000));
	bits += 0xFFF + (bits >> 13 & 1); // 四舍六入，正好一半时取偶数
	return (uint16_t)(sign | (bits - 0x38000000) >> 13);
}
