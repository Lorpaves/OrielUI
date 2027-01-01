#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "SystemDate.h"
#include <langinfo.h>
#include <locale.h>

// 把 strftime 的格式换成 ICU 的。不认识的部分忽略。
static void convert(const char *source, char *buffer, size_t size) {
	char result[48] = "";
	bool quoted = false;
	for (const char *p = source; *p; p++) {
		const char *text = NULL;
		char literal[4] = {*p};
		if (*p == '%') {
			do p++; while (*p && SDL_strchr("-_0^#EO", *p)); // 修饰符
			switch (*p) {
				case 'Y': case 'y': case 'G': text = "y"; break;
				case 'm': text = "MM"; break;
				case 'b': case 'B': case 'h': text = "MMM"; break;
				case 'd': text = "dd"; break;
				case 'e': text = "d"; break;
				case 'H': case 'k': text = "HH"; break;
				case 'I': case 'l': text = "hh"; break;
				case 'M': text = "mm"; break;
				case 'S': text = "ss"; break;
				case 'p': case 'P': text = "a"; break;
				case 'T': text = "HH:mm:ss"; break;
				case 'D': text = "MM/dd/y"; break;
				case 'F': text = "y-MM-dd"; break;
				case '\0': p--; continue;
				default: continue;
			}
		}
		const bool letter = !text && ((*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z'));
		if (letter != quoted) SDL_strlcat(result, "'", sizeof result);
		quoted = letter;
		SDL_strlcat(result, text ? text : literal, sizeof result);
	}
	if (quoted) SDL_strlcat(result, "'", sizeof result);
	if (*result) SDL_strlcpy(buffer, result, size);
}

// 只保留前 count 个字，如 Sunday 的缩写 Sun 变成 Su。
static void copy_prefix(const char *source, int count, char *buffer, size_t size) {
	const char *end = source;
	while (count-- > 0 && *end) SDL_StepUTF8(&end, NULL);
	if (end > source) SDL_strlcpy(buffer, source, SDL_min(size, (size_t)(end - source) + 1));
}

void system_date_read_format(SystemDateFormat *format) {
	locale_t locale = newlocale(LC_TIME_MASK | LC_CTYPE_MASK, "", (locale_t)0);
	if (!locale) return;
	static const nl_item months[] = {ABMON_1, ABMON_2, ABMON_3, ABMON_4, ABMON_5, ABMON_6, ABMON_7, ABMON_8, ABMON_9, ABMON_10, ABMON_11, ABMON_12};
	static const nl_item weekdays[] = {ABDAY_1, ABDAY_2, ABDAY_3, ABDAY_4, ABDAY_5, ABDAY_6, ABDAY_7};
	convert(nl_langinfo_l(D_FMT, locale), format->date, sizeof format->date);
	convert(nl_langinfo_l(T_FMT, locale), format->time, sizeof format->time);
	for (int i = 0; i < 12; i++) copy_prefix(nl_langinfo_l(months[i], locale), 10, format->months[i], sizeof format->months[i]);
	for (int i = 0; i < 7; i++) copy_prefix(nl_langinfo_l(weekdays[i], locale), 2, format->weekdays[i], sizeof format->weekdays[i]);
	copy_prefix(nl_langinfo_l(AM_STR, locale), 10, format->am, sizeof format->am);
	copy_prefix(nl_langinfo_l(PM_STR, locale), 10, format->pm, sizeof format->pm);
#ifdef __GLIBC__
	const char *first = nl_langinfo_l(_NL_TIME_FIRST_WEEKDAY, locale);
	const bool monday = (int)(intptr_t)nl_langinfo_l(_NL_TIME_WEEK_1STDAY, locale) == 19971201; // 第 1 天为星期一，否则为星期日
	if (first && *first > 0) format->first_weekday = (*first - 1 + monday) % 7;
#endif
	freelocale(locale);
	// 没有只包含年和月的格式，按语言决定。
	int count = 0;
	SDL_Locale **locales = SDL_GetPreferredLocales(&count);
	const char *language = count ? locales[0]->language : "en";
	if (SDL_strcmp(language, "zh") == 0 || SDL_strcmp(language, "ja") == 0) SDL_strlcpy(format->title, "y年M月", sizeof format->title);
	if (SDL_strcmp(language, "ko") == 0) SDL_strlcpy(format->title, "y년 M월", sizeof format->title);
	SDL_free(locales);
}
