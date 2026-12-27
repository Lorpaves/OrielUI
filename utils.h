#pragma once
#include <assert.h>
#include <math.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdlib.h>
#include <SDL3/SDL.h>

#if defined(_MSC_VER) && !defined(__clang__)
// MSVC 没有下面的扩展，base 总是第一个成员，可以直接转换。
#define AS_VIEW(ptr) ((View *)(ptr))
#else
#define AS_VIEW(ptr) __builtin_choose_expr( \
		__builtin_types_compatible_p(typeof(ptr), View*), \
		(ptr), \
		(&(ptr)->base) \
		)
#endif

#define TO_VIEW(ptr, Type) \
	((Type *)((char *)(ptr) - offsetof(Type, base)))

typedef struct SizeTArray {
	size_t *data;
	int lenth;
	int capability;
} SizeTArray;

void size_t_array_push( SizeTArray *array, size_t el);

bool is_whitespce_or_newline(Uint32 cp);

bool is_cjk(Uint32 cp);

void expect_eq(char *name, float actual, float expected);
