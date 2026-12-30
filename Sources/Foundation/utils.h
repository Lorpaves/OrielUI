#pragma once
#include <assert.h>
#include <math.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdlib.h>
#include <SDL3/SDL.h>

typedef struct SizeTArray {
	size_t *data;
	int lenth;
	int capability;
} SizeTArray;

void size_t_array_push( SizeTArray *array, size_t el);

bool is_whitespce_or_newline(Uint32 cp);

bool is_cjk(Uint32 cp);

// 系统的首选语言是否为中文，用于标准菜单的文字。
bool prefers_chinese(void);

void expect_eq(char *name, float actual, float expected);
