#pragma once
#include "AttributedText.h"

// 与其他应用交换富文本使用的格式，TextView 拷贝和粘贴时使用，也可以用来读写文件。与 NSAttributedString 的
// initWithHTML:、initWithRTF: 和 RTFFromRange: 用途相同，三个平台的结果一样。不会访问网络，也不运行脚本。
//
// 支持：字号、粗细、斜体、等宽、颜色、背景、下划线、删除线、上标下标、链接、对齐、缩进、段落间距、列表、表格，以及包含在内容中的图片。
// 字体只区分是否等宽。接近黑色的文字视为没有指定颜色，这样在深色的背景上也看得清。

// 解析 html 的前 length 个字节，UTF-8 编码，可以只是网页的一部分。返回一份引用，没有内容时为空的文字。
AttributedText *attributed_text_create_html(const char *html, size_t length);
// 不是 RTF 时返回 NULL。
AttributedText *attributed_text_create_rtf(const char *rtf, size_t length);
// 以 0 结尾，用 SDL_free 释放，length 可以为 NULL。不包括视图附件。
char *attributed_text_copy_html(const AttributedText *text, size_t *length);
char *attributed_text_copy_rtf(const AttributedText *text, size_t *length);
