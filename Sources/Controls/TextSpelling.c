#include "TextSpelling.h"
#include "Platform/WakeEvent.h"

#define CHECK_DELAY SDL_MS_TO_NS(300)
#define CHECK_LIMIT SDL_MS_TO_NS(1000)
#define REQUEST_LENGTH (16 * 1024) // 一次最多检查多少字节

// 正在后台检查的，结果回来之前 TextSpelling 可能已经销毁，所以各持有一份引用。
typedef struct SpellingRequest {
	SDL_AtomicInt references, done;
	StringRange *words, *grammar; // 同一块内存
	int count, grammar_count;
} SpellingRequest;

typedef struct RangeList {
	StringRange *ranges; // 从前到后，互相不重叠
	int count, capacity;
} RangeList;

struct TextSpelling {
	RangeList words, grammar, checked; // 拼错的词、语法问题，以及已经检查过的范围
	bool checks_grammar;
	SpellingRequest *request;
	StringRange requested;    // 修改内容之后跟着移动，已经无效时长度为 0
	int document;
	Uint64 wait_start, wait_last; // 从什么时候开始等待，以及最近一次修改。0 为没有
	bool edited;      // 下次更新时重新计时
	size_t typed;     // 最近一次输入的末尾
	StringRange skipped; // 光标所在的词拼错了，还没有标出来
	Uint32 version;   // 学习新的词之后，与 latest_version 不同
	bool unavailable;
};

static Uint32 latest_version;

static const TextSpellingProvider system_provider = {system_spelling_request, system_spelling_copy_guesses, system_spelling_ignore, system_spelling_learn};
static const TextSpellingProvider *provider = &system_provider;

void text_spelling_set_provider(const TextSpellingProvider *new_provider) {
	provider = new_provider ? new_provider : &system_provider;
}

// MARK: ---范围---
static size_t get_end(StringRange range) {
	return range.start + range.length;
}

static bool insert_range(RangeList *list, int index, StringRange range) {
	if (list->count == list->capacity) {
		const int capacity = SDL_max(16, list->capacity * 2);
		StringRange *grown = SDL_realloc(list->ranges, (size_t)capacity * sizeof *grown);
		if (!grown) return false;
		list->ranges = grown;
		list->capacity = capacity;
	}
	SDL_memmove(list->ranges + index + 1, list->ranges + index, (size_t)(list->count - index) * sizeof range);
	list->ranges[index] = range;
	list->count++;
	return true;
}

static void remove_range(RangeList *list, int index) {
	SDL_memmove(list->ranges + index, list->ranges + index + 1, (size_t)(--list->count - index) * sizeof *list->ranges);
}

// 第一个末尾在 offset 之后的。
static int find_index(const RangeList *list, size_t offset) {
	int start = 0, end = list->count;
	while (start < end) {
		const int middle = (start + end) / 2;
		if (get_end(list->ranges[middle]) <= offset) start = middle + 1;
		else end = middle;
	}
	return start;
}

// 去掉 range，可能把一个分成两个。
static void subtract_range(RangeList *list, StringRange range) {
	for (int i = find_index(list, range.start); i < list->count && list->ranges[i].start < get_end(range);) {
		const StringRange old = list->ranges[i];
		remove_range(list, i);
		if (get_end(old) > get_end(range)) insert_range(list, i, (StringRange){get_end(range), get_end(old) - get_end(range)});
		if (old.start < range.start && insert_range(list, i, (StringRange){old.start, range.start - old.start})) i++;
		if (get_end(old) > get_end(range)) break;
	}
}

static void add_range(RangeList *list, StringRange range) {
	size_t start = range.start, end = get_end(range);
	int index = find_index(list, start ? start - 1 : 0);
	while (index < list->count && list->ranges[index].start <= end) { // 连在一起的合成一个
		start = SDL_min(start, list->ranges[index].start);
		end = SDL_max(end, get_end(list->ranges[index]));
		remove_range(list, index);
	}
	insert_range(list, index, (StringRange){start, end - start});
}

static bool covers(const RangeList *list, StringRange range) {
	const int index = find_index(list, range.start);
	return index < list->count && list->ranges[index].start <= range.start && get_end(list->ranges[index]) >= get_end(range);
}

// old 换成 new 之后，后面的跟着移动。碰到修改处的去掉，keeps_parts 为真时留下没有修改的部分。
static void shift_ranges(RangeList *list, StringRange old, StringRange new, bool keeps_parts) {
	int kept = 0;
	for (int i = 0; i < list->count; i++) {
		StringRange range = list->ranges[i];
		if (range.start > get_end(old) || (keeps_parts && range.start >= get_end(old))) {
			range.start = range.start - old.length + new.length;
		} else if (get_end(range) >= old.start && !(keeps_parts && get_end(range) <= old.start)) {
			if (!keeps_parts) continue;
			const size_t start = SDL_min(range.start, new.start), end = get_end(range) > get_end(old) ? get_end(range) - old.length + new.length : get_end(new);
			range = (StringRange){start, end - start};
			if (!range.length) continue;
		}
		list->ranges[kept++] = range;
	}
	list->count = kept;
}

// MARK: ---请求---
static void release_request(SpellingRequest *request) {
	if (!request || !SDL_AtomicDecRef(&request->references)) return;
	SDL_free(request->words);
	SDL_free(request);
}

static void finish_request(void *context, const SystemSpellingRange *ranges, int count) {
	SpellingRequest *request = context;
	request->words = count ? SDL_malloc((size_t)count * sizeof *request->words) : NULL;
	for (int pass = 0; request->words && pass < 2; pass++) { // 先是拼写，后面为语法
		if (pass) request->grammar = request->words + request->count;
		for (int i = 0; i < count; i++) {
			if (ranges[i].is_grammar != (pass == 1)) continue;
			const StringRange range = {ranges[i].start, ranges[i].length};
			if (pass) request->grammar[request->grammar_count++] = range;
			else request->words[request->count++] = range;
		}
	}
	SDL_SetAtomicInt(&request->done, 1);
	release_request(request);
	wake_event_push();
}

static void send_request(TextSpelling *spelling, const TextContentStorage *storage, StringRange range) {
	AttributedText *text = text_content_storage_copy(storage, range);
	SpellingRequest *request = text ? SDL_calloc(1, sizeof *request) : NULL;
	if (request) {
		const TextStyle style = text_content_storage_get_style(storage, range.start, NULL);
		SDL_SetAtomicInt(&request->references, 2);
		spelling->request = request;
		spelling->requested = range;
		if (!provider->request(attributed_text_get_string(text), attributed_text_get_length(text), style.attributes & TEXT_LANGUAGE ? style.language : NULL, spelling->document, spelling->checks_grammar, finish_request, request)) {
			spelling->unavailable = true;
			spelling->request = NULL;
			release_request(request);
			release_request(request);
		}
	}
	attributed_text_destroy(text);
}

// 用结果代替这一部分原来的，返回是否改变。
static bool take_request(TextSpelling *spelling, size_t caret) {
	SpellingRequest *request = spelling->request;
	const StringRange range = spelling->requested;
	bool changed = false;
	spelling->request = NULL;
	if (range.length) {
		int index = find_index(&spelling->words, range.start);
		for (int i = 0; i < request->count; i++) {
			const StringRange word = {range.start + request->words[i].start, request->words[i].length};
			if (caret == spelling->typed && caret >= word.start && caret <= get_end(word)) {
				spelling->skipped = word;
				continue;
			}
			while (index < spelling->words.count && spelling->words.ranges[index].start < word.start) remove_range(&spelling->words, index), changed = true;
			if (index < spelling->words.count && spelling->words.ranges[index].start == word.start && spelling->words.ranges[index].length == word.length) {
				index++;
				continue;
			}
			changed |= insert_range(&spelling->words, index++, word);
		}
		while (index < spelling->words.count && spelling->words.ranges[index].start < get_end(range)) remove_range(&spelling->words, index), changed = true;
		// 语法问题跟着整句话变化，直接换掉这一部分。正在输入的一句不标出来。
		const int before = spelling->grammar.count;
		shift_ranges(&spelling->grammar, range, range, false);
		changed |= spelling->grammar.count != before;
		for (int i = 0; i < request->grammar_count; i++) {
			const StringRange part = {range.start + request->grammar[i].start, request->grammar[i].length};
			if (caret == spelling->typed && caret >= part.start && caret <= get_end(part)) continue;
			changed |= insert_range(&spelling->grammar, find_index(&spelling->grammar, part.start), part);
		}
		add_range(&spelling->checked, range);
	}
	release_request(request);
	return changed;
}

// 看得见的段落中第一部分还没有检查的，几段连在一起时一起检查。
static StringRange find_unchecked(const TextSpelling *spelling, const TextContentStorage *storage, StringRange visible) {
	StringRange result = {0};
	const size_t length = text_content_storage_get_length(storage);
	for (size_t at = visible.start; at <= get_end(visible) && at < length;) {
		const TextElement element = text_content_storage_get_paragraph(storage, at);
		const StringRange range = element.range;
		if (!range.length) break;
		const bool checked = covers(&spelling->checked, range);
		if (!checked && !result.length) result = range;
		else if (!checked && result.length + range.length <= REQUEST_LENGTH) result.length += range.length;
		else if (result.length) break;
		at = get_end(range);
	}
	return result;
}

bool text_spelling_update(TextSpelling *spelling, const TextContentStorage *storage, StringRange visible, size_t caret, Uint64 now, Uint64 *next) {
	bool changed = false, continues = false;
	if (spelling->unavailable) return false;
	if (spelling->version != latest_version) { // 学习了新的词
		spelling->version = latest_version;
		spelling->checked.count = 0;
		spelling->requested.length = 0;
	}
	if (spelling->skipped.length && caret != spelling->typed) { // 光标离开了刚刚输入的词
		subtract_range(&spelling->checked, text_content_storage_get_paragraph(storage, spelling->skipped.start).range);
		spelling->skipped.length = 0;
	}
	if (spelling->request) {
		if (!SDL_GetAtomicInt(&spelling->request->done)) return false; // 完成时会唤醒主循环
		changed = take_request(spelling, caret);
		continues = !spelling->edited;
	}
	const StringRange range = find_unchecked(spelling, storage, visible);
	if (!range.length) {
		spelling->wait_start = spelling->wait_last = 0;
		spelling->edited = false;
		return changed;
	}
	if (!spelling->wait_start) spelling->wait_start = now;
	if (!spelling->wait_last || spelling->edited) spelling->wait_last = now;
	spelling->edited = false;
	const Uint64 due = SDL_min(spelling->wait_last + CHECK_DELAY, spelling->wait_start + CHECK_LIMIT);
	if (!continues && now < due) {
		if (due < *next) *next = due;
		return changed;
	}
	spelling->wait_start = spelling->wait_last = 0;
	send_request(spelling, storage, range);
	if (spelling->request && SDL_GetAtomicInt(&spelling->request->done) && now < *next) *next = now; // 已经有结果
	return changed;
}

// MARK: ---修改---
void text_spelling_note_edit(TextSpelling *spelling, const TextContentStorage *storage, StringRange old, StringRange new) {
	shift_ranges(&spelling->words, old, new, false);
	shift_ranges(&spelling->grammar, old, new, false);
	shift_ranges(&spelling->checked, old, new, true);
	const StringRange first = text_content_storage_get_paragraph(storage, new.start).range, last = text_content_storage_get_paragraph(storage, get_end(new)).range;
	subtract_range(&spelling->checked, (StringRange){first.start, get_end(last) - first.start}); // 修改过的段落重新检查
	if (spelling->request && spelling->requested.start > get_end(old)) spelling->requested.start = spelling->requested.start - old.length + new.length;
	else if (spelling->request && get_end(spelling->requested) >= old.start) spelling->requested.length = 0;
	spelling->typed = get_end(new);
	spelling->skipped.length = 0;
	spelling->edited = true;
}

// MARK: ---词---
const StringRange *text_spelling_get_words(const TextSpelling *spelling, int *count) {
	*count = spelling->words.count;
	return spelling->words.ranges;
}

const StringRange *text_spelling_get_grammar(const TextSpelling *spelling, int *count) {
	*count = spelling->grammar.count;
	return spelling->grammar.ranges;
}

void text_spelling_set_checks_grammar(TextSpelling *spelling, bool checks_grammar) {
	if (spelling->checks_grammar == checks_grammar) return;
	spelling->checks_grammar = checks_grammar;
	spelling->grammar.count = spelling->checked.count = 0; // 重新检查
	spelling->requested.length = 0;
}

StringRange text_spelling_get_word_at(const TextSpelling *spelling, size_t offset) {
	const int index = find_index(&spelling->words, offset);
	const bool found = index < spelling->words.count && spelling->words.ranges[index].start <= offset;
	return found ? spelling->words.ranges[index] : (StringRange){0};
}

char **text_spelling_copy_guesses(const TextSpelling *spelling, const char *word, const char *language, int *count) {
	return provider->copy_guesses(word, language, spelling->document, count);
}

void text_spelling_ignore(TextSpelling *spelling, const char *word) {
	provider->ignore(word, spelling->document);
	spelling->checked.count = 0;
	spelling->requested.length = 0;
}

void text_spelling_learn(TextSpelling *spelling, const char *word) {
	(void)spelling;
	provider->learn(word);
	latest_version++;
}

// MARK: ---LifeCycle---
TextSpelling *text_spelling_create(void) {
	TextSpelling *spelling = SDL_calloc(1, sizeof *spelling);
	if (!spelling) return NULL;
	spelling->document = system_spelling_open_document();
	spelling->version = latest_version;
	spelling->typed = SIZE_MAX - 1;
	return spelling;
}

void text_spelling_destroy(TextSpelling *spelling) {
	if (!spelling) return;
	release_request(spelling->request);
	system_spelling_close_document(spelling->document);
	SDL_free(spelling->words.ranges);
	SDL_free(spelling->grammar.ranges);
	SDL_free(spelling->checked.ranges);
	SDL_free(spelling);
}

int text_spelling_get_document(const TextSpelling *spelling) {
	return spelling->document;
}
