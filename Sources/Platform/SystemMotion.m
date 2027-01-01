#import <AppKit/AppKit.h>
#include "SystemMotion.h"

bool system_prefers_reduced_motion(void) {
	const char *hint = SDL_GetHint("CVIEW_REDUCE_MOTION");
	return hint ? SDL_strcmp(hint, "0") != 0 : NSWorkspace.sharedWorkspace.accessibilityDisplayShouldReduceMotion;
}
