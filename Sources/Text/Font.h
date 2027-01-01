#pragma once
#include "Foundation/FontWeight.h"
#include <SDL3_ttf/SDL_ttf.h>

enum {
	FONT_PRECISION = 8, // 精确测量时放大的倍数
	FONT_FALLBACK_COUNT = 2,
	FONT_EXTRA_COUNT = 48 // 最多同时使用的其他语言字体
};

typedef struct FontSpec {
	float size;
	FontWeight weight;
	bool italic;     // 中文没有斜体，与系统一致保持直立
	bool monospaced; // 等宽，适合代码
	float tracking;  // 每个字后面增加的距离，可以为负数
} FontSpec;

// 一种样式对应的一组字体，中英文和 emoji 的大小互相匹配。
typedef struct FontSet {
	FontSpec spec;
	TTF_Font *base;
	TTF_Font *fallbacks[FONT_FALLBACK_COUNT]; // 依次为中文、emoji，系统缺少时为 NULL
	TTF_Font *extras[FONT_EXTRA_COUNT]; // 韩文、阿拉伯文等，用到时才打开，与 FontManager 的 faces 对应
	// 放大 FONT_PRECISION 倍的同一种字体，用来得到小数的位置，用到时才打开。
	TTF_Font *precise, *precise_chinese, *precise_extras[FONT_EXTRA_COUNT];
	// emoji 图像只有固定的几档，以这里的大小为准，绘制时由更大的一档缩小。
	int emoji_height; // 宽高相同
	int emoji_below;  // 基线以下的高度
	struct FontSet *next;
} FontSet;

// 系统提供的一种字体，各种字号共用。
typedef struct FontFace {
	char *path, *family;
	FontWeight weight;
	int index; // 在字体文件中的编号
	bool variable, optical; // 可变字体，以及是否随字号使用不同的字形
	bool missing;           // 系统没有这种字体，不再查找
} FontFace;

typedef struct FontManager {
	FontSet *sets;   // 首次使用时创建，保留到 font_manager_deinit
	FontFace faces[FONT_EXTRA_COUNT];
	int face_count;
	TTF_Font *latin; // 没有回退字体，用来判断一个字符是否属于普通文字
	FontFace (*system_faces)[3]; // 按 SystemFontRole 排列，每种粗细各一种，首次使用时查找
	// 最近查找过的文字使用哪一种字体，避免反复询问系统。
	struct { Uint32 codepoint; FontWeight weight; int extra; } found[256];
} FontManager;

#if defined(_MSC_VER) && !defined(__clang__)
#define FONT_THREAD_LOCAL __declspec(thread)
#else
#define FONT_THREAD_LOCAL _Thread_local
#endif
extern FONT_THREAD_LOCAL FontManager *font_manager; // 每条线程各有一份，字体不能跨线程使用
bool font_manager_init(void);
void font_manager_deinit(void); // 在主线程调用，同时结束后台排版
void font_manager_deinit_thread(void); // 只释放这条线程的

// 返回指定字号和粗细的系统界面字体（macOS 为 SF 和苹方），自动带上中文和 emoji。由 FontManager 持有，失败时返回 NULL。
TTF_Font *font_manager_get_font(float size, FontWeight weight);
TTF_Font *font_manager_get_styled_font(FontSpec spec);
// 查找 font 所属的一组字体，不是由 font_manager_get_font 返回的字体时为 NULL。
FontSet *font_manager_find_set(const TTF_Font *font);
// 粗细的数值，常规体为 400。不是由 FontManager 提供的字体视为常规体。
float font_get_weight(const TTF_Font *font);
// 打开 set 中 base 或中文字体的另一种粗细，可以是任意数值，用于动画的途中。由调用者关闭，不是可变字体时返回 NULL。
TTF_Font *font_set_open_weight(const FontSet *set, bool chinese, float weight);
// 除了粗细都与 set 相同、已经创建过的各组字体中，找到最接近 weight 的两组，ratio 为 weight 离开前一组的比例。
void font_set_get_neighbors(const FontSet *set, float weight, const FontSet *neighbors[2], float *ratio);
// 普通文字直接使用 base，其中的中文自动来自 fallbacks。
bool font_has_text_glyph(const FontSet *set, Uint32 codepoint);
// base 不支持 codepoint 时，向系统查找能显示它的字体。返回 extras 的编号，从 1 开始，没有时返回 0。
int font_set_find_extra(FontSet *set, Uint32 codepoint);
// 返回用来精确测量的字体，得到的长度需要除以 FONT_PRECISION。extra 为 extras 的编号，0 表示 base。
TTF_Font *font_set_get_precise(FontSet *set, int extra);

// 位图字体（emoji）只有固定的几档尺寸，选用不小于 height 像素的最小一档，没有时用最大的一档。
bool font_set_bitmap_height(TTF_Font *font, float height);
