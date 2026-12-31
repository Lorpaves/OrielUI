#pragma once

// 保存字符串的副本，相同的只保存一份。返回的指针在 string_pool_clear 之前一直有效，内存不足时为 NULL。
typedef struct StringPool {
	char **items;
	int count, capacity;
} StringPool;

const char *string_pool_add(StringPool *pool, const char *string);
void string_pool_clear(StringPool *pool);
