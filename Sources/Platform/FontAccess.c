#include "FontAccess.h"

static SDL_SpinLock lock;

TTF_Font *font_open(SDL_PropertiesID props) {
	SDL_LockSpinlock(&lock);
	TTF_Font *font = TTF_OpenFontWithProperties(props);
	SDL_UnlockSpinlock(&lock);
	return font;
}

TTF_Font *font_open_path(const char *path, float size) {
	SDL_LockSpinlock(&lock);
	TTF_Font *font = TTF_OpenFont(path, size);
	SDL_UnlockSpinlock(&lock);
	return font;
}

TTF_Font *font_copy(TTF_Font *font) {
	SDL_LockSpinlock(&lock);
	TTF_Font *copy = TTF_CopyFont(font);
	SDL_UnlockSpinlock(&lock);
	return copy;
}

void font_close(TTF_Font *font) {
	if (!font) return;
	SDL_LockSpinlock(&lock);
	TTF_CloseFont(font);
	SDL_UnlockSpinlock(&lock);
}
