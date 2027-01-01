// macOS 以外的平台：在线程中检查，忽略的词由自己记录。
#include "SystemSpelling.h"
#include "SystemSpellingInternal.h"

typedef struct IgnoredWord {
	int document;
	char *word;
} IgnoredWord;

static IgnoredWord *ignored;
static int ignored_count, last_document;
static SDL_Mutex *mutex; // 保护 ignored，第一次使用时在主线程创建，一直保留

typedef struct SpellingJob {
	char *text, *language;
	size_t length;
	int document;
	SystemSpellingHandler done;
	void *context;
} SpellingJob;

int system_spelling_open_document(void) {
	if (!mutex) mutex = SDL_CreateMutex();
	return ++last_document;
}

void system_spelling_close_document(int document) {
	SDL_LockMutex(mutex);
	for (int i = ignored_count - 1; i >= 0; i--) {
		if (ignored[i].document != document) continue;
		SDL_free(ignored[i].word);
		ignored[i] = ignored[--ignored_count];
	}
	SDL_UnlockMutex(mutex);
}

static bool is_ignored(const char *word, size_t length, int document) {
	bool found = false;
	SDL_LockMutex(mutex);
	for (int i = 0; i < ignored_count && !found; i++) found = ignored[i].document == document && SDL_strlen(ignored[i].word) == length && SDL_strncmp(ignored[i].word, word, length) == 0;
	SDL_UnlockMutex(mutex);
	return found;
}

void system_spelling_ignore(const char *word, int document) {
	SDL_LockMutex(mutex);
	IgnoredWord *grown = SDL_realloc(ignored, (size_t)(ignored_count + 1) * sizeof *grown);
	if (grown) {
		ignored = grown;
		ignored[ignored_count] = (IgnoredWord){document, SDL_strdup(word)};
		ignored_count += ignored[ignored_count].word != NULL;
	}
	SDL_UnlockMutex(mutex);
}

static void free_job(SpellingJob *job) {
	SDL_free(job->text);
	SDL_free(job->language);
	SDL_free(job);
}

static int SDLCALL run_job(void *data) {
	SpellingJob *job = data;
	int count = 0, kept = 0;
	SystemSpellingRange *ranges = system_spelling_find(job->text, job->length, job->language, &count);
	for (int i = 0; i < count; i++) if (!is_ignored(job->text + ranges[i].start, ranges[i].length, job->document)) ranges[kept++] = ranges[i];
	job->done(job->context, ranges, kept);
	SDL_free(ranges);
	free_job(job);
	return 0;
}

bool system_spelling_request(const char *text, size_t length, const char *language, int document, bool grammar, SystemSpellingHandler done, void *context) {
	(void)grammar;
	if (!system_spelling_is_available()) return false;
	SpellingJob *job = SDL_calloc(1, sizeof *job);
	if (!job) return false;
	*job = (SpellingJob){.text = SDL_malloc(length + 1), .language = language ? SDL_strdup(language) : NULL, .length = length, .document = document, .done = done, .context = context};
	SDL_Thread *thread = NULL;
	if (job->text) {
		SDL_memcpy(job->text, text, length);
		job->text[length] = 0;
		thread = SDL_CreateThread(run_job, "spelling", job);
	}
	if (!thread) free_job(job);
	SDL_DetachThread(thread);
	return thread != NULL;
}

char **system_spelling_copy_guesses(const char *word, const char *language, int document, int *count) {
	(void)document;
	*count = 0;
	return system_spelling_is_available() ? system_spelling_suggest(word, language, count) : NULL;
}

bool system_spelling_find_next(const char *text, size_t length, size_t from, int document, SystemSpellingRange *word) {
	(void)text, (void)length, (void)from, (void)document, (void)word;
	return false;
}
