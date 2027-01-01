#pragma once
#include <SDL3_ttf/SDL_ttf.h>

// 打开和关闭字体。后台排版时两条线程会同时打开各自的字体，SDL_ttf 关闭字体时没有加锁，所以都要通过这里。
// 一个字体只能在打开它的线程使用。
TTF_Font *font_open(SDL_PropertiesID props);
TTF_Font *font_open_path(const char *path, float size);
TTF_Font *font_copy(TTF_Font *font);
void font_close(TTF_Font *font); // 可以为 NULL
