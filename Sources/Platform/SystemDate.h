#pragma once
#include <SDL3/SDL.h>

// 系统设置中的日期和时间格式。pattern 与 ICU 相同，只有 y M d H h m s a，单引号中的为原样显示的文字：
// 字母的个数表示至少几位，MMM 为月份的名称，h 为 12 小时制，a 为上午或下午。
typedef struct SystemDateFormat {
	char date[48];   // 如 y/M/d
	char joiner[8];  // 日期和时间之间，如空格
	char time[48];   // 如 HH:mm:ss
	char title[48];  // 只有年和月，用作月历的标题，如 y年M月
	char months[12][32];
	char weekdays[7][16]; // 很短的名称，从星期日开始
	char am[16], pm[16];
	int first_weekday;    // 一周从哪一天开始，0 为星期日
} SystemDateFormat;

// 第一次调用时读取，之后一直有效。
const SystemDateFormat *system_date_get_format(void);

// 由各平台实现，读不到的保留原来的内容，开始时为英文的格式。
void system_date_read_format(SystemDateFormat *format);
