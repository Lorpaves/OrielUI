#pragma once
#include <SDL3/SDL.h>

// 日期的加减和比较，使用公历。只看 SDL_DateTime 的年、月、日、时、分、秒，不考虑时区。year 为 0 时表示没有。

typedef enum DateElement {
	DATE_YEAR, DATE_MONTH, DATE_DAY, DATE_HOUR, DATE_MINUTE, DATE_SECOND,
	DATE_PERIOD, // 上午或下午
	DATE_ELEMENT_COUNT
} DateElement;

Sint64 date_to_days(const SDL_DateTime *date);              // 从 1970-01-01 开始的天数
void date_set_days(SDL_DateTime *date, Sint64 days);        // 只改变年、月、日
int date_compare_days(const SDL_DateTime *a, const SDL_DateTime *b); // 只比较日期，小于、等于、大于 0
int date_compare(const SDL_DateTime *a, const SDL_DateTime *b);
// 与 NSCalendar 的 dateByAddingUnit: 相同，会进位。改变月和年时，那个月没有这一天的话停在最后一天。
void date_add(SDL_DateTime *date, DateElement element, int amount);
void date_clamp_day(SDL_DateTime *date);
// 限制在 min 和 max 之间，没有的不限制。
void date_constrain(SDL_DateTime *date, const SDL_DateTime *min, const SDL_DateTime *max);
void date_get_now(SDL_DateTime *date); // 现在的本地时间
