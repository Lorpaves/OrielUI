#include "SystemMotion.h"
#ifdef SDL_PLATFORM_WINDOWS
#include <windows.h>
#endif

bool system_prefers_reduced_motion(void) {
	const char *hint = SDL_GetHint("ORIELUI_REDUCE_MOTION");
	if (hint) return SDL_strcmp(hint, "0") != 0;
#ifdef SDL_PLATFORM_WINDOWS
	BOOL animates = TRUE;
	return SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &animates, 0) && !animates;
#else
	return false;
#endif
}
