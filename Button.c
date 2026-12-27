#include "Button.h"
#include "Label.h"
#include "View.h"
#include <stdlib.h>
#include "utils.h"

Button *button_init(char *title) {
	Button *btn = calloc(1, sizeof(Button));
	
	view_init(&btn->base);
	Label *label = label_create(title);
	view_add_subview(AS_VIEW(btn), AS_VIEW(label));

	return btn;
}
