#include "SystemTextMenu.h"

bool system_text_menu_is_available(void) {
	return false;
}

SystemTextChanges system_text_menu_take_changes(void) {
	return (SystemTextChanges){0};
}

void system_text_changes_destroy(SystemTextChanges *changes) {
	*changes = (SystemTextChanges){0};
}
