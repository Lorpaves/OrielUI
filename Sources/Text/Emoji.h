#pragma once
#include <stddef.h>

// 如果 text 开头是彩色 emoji，返回它占用的字节数，否则返回 0。
// 组合 emoji（👩‍💻）、带肤色的 emoji（👍🏽）、国旗和按键（1️⃣）都算一个整体。
// ❤ → ★ 等符号默认是普通文字，后面带有 U+FE0F 时才算 emoji。
size_t emoji_length(const char *text, size_t length);
