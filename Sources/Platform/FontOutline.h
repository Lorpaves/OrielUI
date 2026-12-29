#pragma once
#include <SDL3/SDL.h>

// 苹方的字形使用 hvgl 格式。FreeType 2.15 打开时会忽略粗细，每次还要把近 60 MB 的字形全部读入内存。
// 这里由系统给出指定粗细的轮廓，用到哪个字才转换哪个字，变成 FreeType 熟悉的 glyf 格式。只有 macOS 需要。
typedef struct FontOutlines FontOutlines;

// path 为字体文件，name 为其中一种字体的 PostScript 名称，weight 超出字体支持的范围时使用最接近的。没有这种字体时返回 NULL。
FontOutlines *font_outlines_create(const char *path, const char *name, float weight);
void font_outlines_destroy(FontOutlines *outlines);
// 把一个字形写入 data，放不下时写入空的字形。返回写入的字节数。
size_t font_outlines_write_glyph(const FontOutlines *outlines, Uint16 glyph, Uint8 *data, size_t size);
