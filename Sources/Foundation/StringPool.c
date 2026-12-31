#include "StringPool.h"
#include <SDL3/SDL.h>

const char *string_pool_add(StringPool *pool, const char *string) {
	if (!string) return NULL;
	for (int i = 0; i < pool->count; i++) {
		if (SDL_strcmp(pool->items[i], string) == 0) return pool->items[i];
	}
	if (pool->count == pool->capacity) {
		int capacity = SDL_max(4, pool->capacity * 2);
		char **items = SDL_realloc(pool->items, (size_t)capacity * sizeof *items);
		if (!items) return NULL;
		pool->items = items;
		pool->capacity = capacity;
	}
	char *copy = SDL_strdup(string);
	if (copy) pool->items[pool->count++] = copy;
	return copy;
}

void string_pool_clear(StringPool *pool) {
	for (int i = 0; i < pool->count; i++) SDL_free(pool->items[i]);
	SDL_free(pool->items);
	*pool = (StringPool){0};
}
