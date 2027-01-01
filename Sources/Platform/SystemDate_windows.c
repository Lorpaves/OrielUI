#include "SystemDate.h"
#include <windows.h>

static bool read_text(LCTYPE type, char *buffer, size_t size) {
	WCHAR wide[80];
	char copy[128];
	if (GetLocaleInfoEx(LOCALE_NAME_USER_DEFAULT, type, wide, SDL_arraysize(wide)) <= 1) return false;
	if (WideCharToMultiByte(CP_UTF8, 0, wide, -1, copy, sizeof copy, NULL, NULL) <= 1) return false;
	SDL_strlcpy(buffer, copy, size);
	return true;
}

// Windows 的格式与 ICU 相近，只有上午和下午为 tt，月份的全名为 MMMM。
static void read_pattern(LCTYPE type, char *buffer, size_t size) {
	char text[48], result[48];
	if (!read_text(type, text, sizeof text)) return;
	size_t length = 0;
	for (const char *p = text; *p && length + 1 < sizeof result; p++) {
		if (p[0] == 't' && p[1] == 't') continue; // 只留下后一个
		if (SDL_strncmp(p, "MMMM", 4) == 0) p++;
		result[length++] = *p == 't' ? 'a' : *p;
	}
	result[length] = '\0';
	SDL_strlcpy(buffer, result, size);
}

void system_date_read_format(SystemDateFormat *format) {
	read_pattern(LOCALE_SSHORTDATE, format->date, sizeof format->date);
	read_pattern(LOCALE_STIMEFORMAT, format->time, sizeof format->time);
	read_pattern(LOCALE_SYEARMONTH, format->title, sizeof format->title);
	for (int i = 0; i < 12; i++) read_text(LOCALE_SABBREVMONTHNAME1 + (LCTYPE)i, format->months[i], sizeof format->months[i]);
	for (int i = 0; i < 7; i++) read_text(LOCALE_SSHORTESTDAYNAME1 + (LCTYPE)i, format->weekdays[(i + 1) % 7], sizeof format->weekdays[0]); // 从星期一开始
	read_text(LOCALE_S1159, format->am, sizeof format->am);
	read_text(LOCALE_S2359, format->pm, sizeof format->pm);
	char first[4];
	if (read_text(LOCALE_IFIRSTDAYOFWEEK, first, sizeof first)) format->first_weekday = (SDL_atoi(first) + 1) % 7; // 0 为星期一
}
