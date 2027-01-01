#pragma once
#include "TextLayout.h"

// 在另一条线程测量段落的高度，由 TextLayoutManager 使用。很长的内容不需要等待，滚动条和总高度逐渐变得准确。
// 这条线程使用自己的一套字体，只得到高度和行数，显示时由主线程重新排版那一段。没有工作时，几秒之后自动结束。
typedef struct TextLayoutManager TextLayoutManager;

typedef struct TextLayoutJobItem {
	int index;              // 第几段，内容改变之后由主线程更新，-1 表示不再需要
	size_t start, length;   // 在 text 中的位置
	int first_run, run_count; // 在 runs 中的位置，其中的 start 从这一段的开头算起
	TextWrapOptions options;
	float height;           // 以下为结果，height 为 0 表示失败
	int line_count;
} TextLayoutJobItem;

typedef struct TextLayoutJob {
	TextLayoutManager *manager; // 只在主线程使用，NULL 表示已经取消
	SDL_AtomicInt cancelled;
	FontSpec font;
	char *text;
	TextStyleRun *runs; // 链接已经去掉，视图附件只用来判断有没有，大小已经填写
	TextLayoutJobItem *items;
	int item_count;
	char **languages;
	int language_count;
	bool finished;
	struct TextLayoutJob *next;
} TextLayoutJob;

// 以下都在主线程调用。job 交给这里，完成之后以它调用 deliver，再由 deliver 释放。
bool text_layout_worker_submit(TextLayoutJob *job, void (*deliver)(TextLayoutJob *job));
void text_layout_worker_wait(const TextLayoutJob *job); // 等待 job 完成，并调用 deliver
void text_layout_worker_stop(void); // 等待线程结束，没有完成的同样交给 deliver
void text_layout_job_destroy(TextLayoutJob *job);
