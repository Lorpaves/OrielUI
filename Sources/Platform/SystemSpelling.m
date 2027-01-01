#import <AppKit/AppKit.h>
#include "SystemSpelling.h"

// 分别为 UTF-16 的长度和 UTF-8 的字节数。
static size_t get_bytes(NSString *string, NSRange range) {
	return [string lengthOfBytesUsingEncoding:NSUTF8StringEncoding] ? [[string substringWithRange:range] lengthOfBytesUsingEncoding:NSUTF8StringEncoding] : 0;
}

int system_spelling_open_document(void) {
	return (int)[NSSpellChecker uniqueSpellDocumentTag];
}

void system_spelling_close_document(int document) {
	@autoreleasepool {
		[NSSpellChecker.sharedSpellChecker closeSpellDocumentWithTag:document];
	}
}

static int compare_ranges(const void *a, const void *b) {
	const SystemSpellingRange *left = a, *right = b;
	return left->start < right->start ? -1 : left->start > right->start;
}

bool system_spelling_request(const char *text, size_t length, const char *language, int document, bool grammar, SystemSpellingHandler done, void *context) {
	@autoreleasepool {
		NSString *string = [[NSString alloc] initWithBytes:text length:length encoding:NSUTF8StringEncoding];
		if (!string) return false;
		NSSpellChecker *checker = NSSpellChecker.sharedSpellChecker;
		NSMutableDictionary *options = [NSMutableDictionary dictionary];
		if (language) options[NSTextCheckingOrthographyKey] = [NSOrthography defaultOrthographyForLanguage:@(language)];
		[checker requestCheckingOfString:string range:NSMakeRange(0, string.length) types:NSTextCheckingTypeSpelling | (grammar ? NSTextCheckingTypeGrammar : 0) options:options inSpellDocumentWithTag:document
			completionHandler:^(NSInteger sequence, NSArray<NSTextCheckingResult *> *results, NSOrthography *orthography, NSInteger word_count) {
			NSMutableArray<NSValue *> *found = [NSMutableArray new];
			for (NSTextCheckingResult *result in results) if (result.resultType == NSTextCheckingTypeSpelling) [found addObject:[NSValue valueWithRange:result.range]];
			const NSUInteger spelling_count = found.count;
			for (NSTextCheckingResult *result in results) { // 一句话中的每个问题各有自己的范围，相对于这句话
				if (result.resultType != NSTextCheckingTypeGrammar) continue;
				for (NSDictionary *detail in result.grammarDetails) {
					NSRange range = [detail[NSGrammarRange] rangeValue];
					range.location += result.range.location;
					[found addObject:[NSValue valueWithRange:range]];
				}
			}
			SystemSpellingRange *ranges = found.count ? SDL_malloc(found.count * sizeof *ranges) : NULL;
			int count = 0;
			NSUInteger at = 0; // 前面的已经换算过
			size_t bytes = 0;
			for (NSUInteger i = 0; ranges && i < found.count; i++) {
				const NSRange range = found[i].rangeValue;
				if (!range.length || NSMaxRange(range) > string.length) continue;
				if (range.location < at) at = bytes = 0;
				bytes += get_bytes(string, NSMakeRange(at, range.location - at));
				at = range.location;
				ranges[count++] = (SystemSpellingRange){bytes, get_bytes(string, range), i >= spelling_count};
			}
			if (ranges) SDL_qsort(ranges, (size_t)count, sizeof *ranges, compare_ranges);
			done(context, ranges, count);
			SDL_free(ranges);
		}];
		return true;
	}
}

bool system_spelling_find_next(const char *text, size_t length, size_t from, int document, SystemSpellingRange *word) {
	@autoreleasepool {
		NSString *string = [[NSString alloc] initWithBytes:text length:length encoding:NSUTF8StringEncoding];
		NSString *before = [[NSString alloc] initWithBytes:text length:SDL_min(from, length) encoding:NSUTF8StringEncoding];
		if (!string || !before) return false;
		// 与画波浪线的方法相同，一段一段查找。checkSpellingOfString: 判断不出语言时会漏掉一些词。
		const NSUInteger start = before.length;
		const NSRange parts[] = {{start, string.length - start}, {0, start}}; // 到末尾之后从头继续
		for (int i = 0; i < 2; i++) {
			for (NSUInteger at = parts[i].location; at < NSMaxRange(parts[i]);) {
				const NSRange paragraph = [string paragraphRangeForRange:NSMakeRange(at, 0)];
				NSArray<NSTextCheckingResult *> *results = [NSSpellChecker.sharedSpellChecker checkString:string range:paragraph types:NSTextCheckingTypeSpelling options:nil inSpellDocumentWithTag:document orthography:NULL wordCount:NULL];
				for (NSTextCheckingResult *result in results) {
					const NSRange found = result.range;
					if (!found.length || found.location < at || found.location >= NSMaxRange(parts[i])) continue;
					*word = (SystemSpellingRange){get_bytes(string, NSMakeRange(0, found.location)), get_bytes(string, found), false};
					return true;
				}
				at = NSMaxRange(paragraph);
			}
		}
		return false;
	}
}

char **system_spelling_copy_guesses(const char *word, const char *language, int document, int *count) {
	*count = 0;
	@autoreleasepool {
		NSString *string = @(word);
		NSArray<NSString *> *guesses = [NSSpellChecker.sharedSpellChecker guessesForWordRange:NSMakeRange(0, string.length) inString:string language:language ? @(language) : nil inSpellDocumentWithTag:document];
		char **words = guesses.count ? SDL_calloc(guesses.count, sizeof *words) : NULL;
		for (NSString *guess in guesses) {
			if (words && guess.length) words[(*count)++] = SDL_strdup(guess.UTF8String);
		}
		return words;
	}
}

void system_spelling_ignore(const char *word, int document) {
	@autoreleasepool {
		[NSSpellChecker.sharedSpellChecker ignoreWord:@(word) inSpellDocumentWithTag:document];
	}
}

void system_spelling_learn(const char *word) {
	@autoreleasepool {
		[NSSpellChecker.sharedSpellChecker learnWord:@(word)];
	}
}
