#pragma once
#include <SDL3/SDL.h>

// 按词典把单词从中间断开，使用 TeX 的算法（Liang）和 LibreOffice 的词典格式 hyph_*.dic。
// macOS 由系统提供，其他平台使用这里的。只有字母的规则，不支持断开时改变拼写的写法（词典中带 / 的几行）。
typedef struct HyphenationDictionary HyphenationDictionary;

HyphenationDictionary *hyphenation_dictionary_create(const char *data, size_t size); // 文件的内容，没有规则时返回 NULL
void hyphenation_dictionary_destroy(HyphenationDictionary *dictionary);
// before 之前最后一个可以断开的位置，以字节为单位，没有时返回 0。
size_t hyphenation_dictionary_find(const HyphenationDictionary *dictionary, const char *word, size_t length, size_t before);

// 查找 language 的词典并读取，只读取一次。依次查找程序旁边的 hyphen 文件夹和系统的文件夹。可以在任何线程调用。
size_t hyphenation_find(const char *word, size_t length, size_t before, const char *language);
void hyphenation_quit(void);
