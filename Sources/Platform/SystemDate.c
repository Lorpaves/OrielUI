#include "SystemDate.h"

const SystemDateFormat *system_date_get_format(void) {
	static SystemDateFormat format = {
		.date = "M/d/y", .joiner = " ", .time = "h:mm:ss a", .title = "MMM y", .am = "AM", .pm = "PM",
		.months = {"Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"},
		.weekdays = {"Su", "Mo", "Tu", "We", "Th", "Fr", "Sa"}
	};
	static bool loaded;
	if (!loaded) system_date_read_format(&format);
	loaded = true;
	return &format;
}
