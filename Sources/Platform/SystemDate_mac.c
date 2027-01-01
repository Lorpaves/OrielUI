#include "SystemDate.h"
#include <CoreFoundation/CoreFoundation.h>

static void copy_string(CFStringRef string, char *buffer, size_t size) {
	char copy[64];
	if (string && CFStringGetCString(string, copy, sizeof copy, kCFStringEncodingUTF8) && *copy) SDL_strlcpy(buffer, copy, size);
}

static void copy_pattern(CFStringRef template, CFLocaleRef locale, char *buffer, size_t size) {
	CFStringRef pattern = CFDateFormatterCreateDateFormatFromTemplate(NULL, template, 0, locale);
	copy_string(pattern, buffer, size);
	if (pattern) CFRelease(pattern);
}

static CFArrayRef copy_symbols(CFDateFormatterRef formatter, CFStringRef key, CFIndex count) {
	CFArrayRef symbols = CFDateFormatterCopyProperty(formatter, key);
	if (symbols && CFArrayGetCount(symbols) == count) return symbols;
	if (symbols) CFRelease(symbols);
	return NULL;
}

// 每一天的名称都不同，如中文的“日”。英文的 S 和 T 各有两个，需要用更长的。
static bool are_distinct(CFArrayRef symbols) {
	const CFRange range = {0, CFArrayGetCount(symbols)};
	for (CFIndex i = 0; i < range.length; i++) {
		if (CFArrayGetCountOfValue(symbols, range, CFArrayGetValueAtIndex(symbols, i)) > 1) return false;
	}
	return true;
}

// 与 NSDatePicker 相同，英文为 Su、Mo 等两个字母。
static void read_weekdays(SystemDateFormat *format, CFDateFormatterRef formatter) {
	CFArrayRef symbols = copy_symbols(formatter, kCFDateFormatterVeryShortStandaloneWeekdaySymbols, 7);
	const bool distinct = symbols && are_distinct(symbols);
	CFDateFormatterSetFormat(formatter, CFSTR("cccccc"));
	for (int i = 0; i < 7; i++) {
		// 2001-01-07 为星期日，中午不受时区影响。
		CFStringRef name = distinct ? CFRetain(CFArrayGetValueAtIndex(symbols, i))
			: CFDateFormatterCreateStringWithAbsoluteTime(NULL, formatter, (6 + i) * 86400.0 + 43200);
		copy_string(name, format->weekdays[i], sizeof format->weekdays[i]);
		if (name) CFRelease(name);
	}
	if (symbols) CFRelease(symbols);
}

void system_date_read_format(SystemDateFormat *format) {
	CFLocaleRef locale = CFLocaleCopyCurrent();
	CFDateFormatterRef formatter = CFDateFormatterCreate(NULL, locale, kCFDateFormatterShortStyle, kCFDateFormatterNoStyle);
	copy_pattern(CFSTR("yMd"), locale, format->date, sizeof format->date);
	copy_pattern(CFSTR("jms"), locale, format->time, sizeof format->time);
	copy_pattern(CFSTR("yMMM"), locale, format->title, sizeof format->title);
	// 同时有日期和时间时，中间的部分。
	char both[96] = "";
	copy_pattern(CFSTR("yMdjms"), locale, both, sizeof both);
	const size_t date = SDL_strlen(format->date), time = SDL_strlen(format->time), length = SDL_strlen(both);
	if (length > date + time && length - date - time < sizeof format->joiner && SDL_strncmp(both, format->date, date) == 0) {
		SDL_strlcpy(format->joiner, both + date, length - date - time + 1);
	}
	if (formatter) {
		CFArrayRef months = copy_symbols(formatter, kCFDateFormatterShortStandaloneMonthSymbols, 12);
		for (int i = 0; months && i < 12; i++) copy_string(CFArrayGetValueAtIndex(months, i), format->months[i], sizeof format->months[i]);
		if (months) CFRelease(months);
		CFStringRef am = CFDateFormatterCopyProperty(formatter, kCFDateFormatterAMSymbol), pm = CFDateFormatterCopyProperty(formatter, kCFDateFormatterPMSymbol);
		copy_string(am, format->am, sizeof format->am);
		copy_string(pm, format->pm, sizeof format->pm);
		if (am) CFRelease(am);
		if (pm) CFRelease(pm);
		read_weekdays(format, formatter);
		CFRelease(formatter);
	}
	CFCalendarRef calendar = CFCalendarCopyCurrent();
	if (calendar) {
		format->first_weekday = (int)CFCalendarGetFirstWeekday(calendar) - 1;
		CFRelease(calendar);
	}
	CFRelease(locale);
}
