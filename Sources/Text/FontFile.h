#pragma once
#include <SDL3_ttf/SDL_ttf.h>

// 打开字体，并调整其中 SDL_ttf 不能设置的参数。只替换读取到的内容，不修改文件。face 为字体集合中的编号。

// 可变字体：使用任意粗细，weight 为 1–1000，常规体是 400。optical 表示使用为这个字号设计的字形和字距，
// 否则各种字号都用默认的字形。不是可变字体或打开失败时返回 NULL。
// spacing 的含义同下。
TTF_Font *font_file_open_variable(const char *path, int face, float size, float weight, bool optical, float spacing);

// 普通字体：每个字的宽度增加字号的 spacing 倍，可以为负数。
TTF_Font *font_file_open_spaced(const char *path, int face, float size, float spacing);

// 文件中的第 face 种字体是否属于 family，不能确定时返回 true。只读取名称，比打开字体快得多。count 为文件中共有几种字体。
bool font_file_has_family(const char *path, int face, const char *family, int *count);
