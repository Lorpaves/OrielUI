#include "DateMath.h"

// 从 3 月开始计算，闰年多出的一天就在最后。
Sint64 date_to_days(const SDL_DateTime *date) {
	const Sint64 year = date->year - (date->month <= 2), era = (year >= 0 ? year : year - 399) / 400;
	const Sint64 of_era = year - era * 400, of_year = (153 * (date->month + (date->month > 2 ? -3 : 9)) + 2) / 5 + date->day - 1;
	return era * 146097 + of_era * 365 + of_era / 4 - of_era / 100 + of_year - 719468;
}

void date_set_days(SDL_DateTime *date, Sint64 days) {
	days += 719468;
	const Sint64 era = (days >= 0 ? days : days - 146096) / 146097, of_era = days - era * 146097;
	const Sint64 year = (of_era - of_era / 1460 + of_era / 36524 - of_era / 146096) / 365, of_year = of_era - (365 * year + year / 4 - year / 100);
	const Sint64 month = (5 * of_year + 2) / 153;
	date->day = (int)(of_year - (153 * month + 2) / 5 + 1);
	date->month = (int)(month < 10 ? month + 3 : month - 9);
	date->year = (int)(year + era * 400 + (date->month <= 2));
	date->day_of_week = (int)(((days - 719468) % 7 + 11) % 7); // 1970-01-01 为星期四
}

int date_compare_days(const SDL_DateTime *a, const SDL_DateTime *b) {
	return a->year != b->year ? a->year - b->year : a->month != b->month ? a->month - b->month : a->day - b->day;
}

int date_compare(const SDL_DateTime *a, const SDL_DateTime *b) {
	const int days = date_compare_days(a, b);
	return days ? days : a->hour != b->hour ? a->hour - b->hour : a->minute != b->minute ? a->minute - b->minute : a->second - b->second;
}

void date_clamp_day(SDL_DateTime *date) {
	date->day = SDL_clamp(date->day, 1, SDL_GetDaysInMonth(date->year, date->month));
	date->day_of_week = SDL_GetDayOfWeek(date->year, date->month, date->day);
}

void date_add(SDL_DateTime *date, DateElement element, int amount) {
	if (element == DATE_YEAR || element == DATE_MONTH) {
		const int months = date->year * 12 + date->month - 1 + (element == DATE_YEAR ? amount * 12 : amount);
		date->year = SDL_clamp(months / 12, 1, 9999);
		date->month = months % 12 + 1;
		date_clamp_day(date);
		return;
	}
	if (element == DATE_PERIOD) {
		date->hour = (date->hour + 12) % 24;
		return;
	}
	static const int seconds[] = {[DATE_DAY] = 86400, [DATE_HOUR] = 3600, [DATE_MINUTE] = 60, [DATE_SECOND] = 1};
	Sint64 total = date_to_days(date) * 86400 + date->hour * 3600 + date->minute * 60 + date->second + (Sint64)amount * seconds[element];
	const Sint64 days = (total >= 0 ? total : total - 86399) / 86400;
	total -= days * 86400;
	date_set_days(date, days);
	date->hour = (int)(total / 3600);
	date->minute = (int)(total / 60 % 60);
	date->second = (int)(total % 60);
}

void date_constrain(SDL_DateTime *date, const SDL_DateTime *min, const SDL_DateTime *max) {
	if (max->year && date_compare(date, max) > 0) *date = *max;
	if (min->year && date_compare(date, min) < 0) *date = *min;
}

void date_get_now(SDL_DateTime *date) {
	SDL_Time now;
	if (!SDL_GetCurrentTime(&now) || !SDL_TimeToDateTime(now, date, true)) *date = (SDL_DateTime){.year = 1970, .month = 1, .day = 1, .day_of_week = 4};
}
