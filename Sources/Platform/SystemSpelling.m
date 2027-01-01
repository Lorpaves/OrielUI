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

bool system_spelling_request(const char *text, size_t length, const char *language, int document, SystemSpellingHandler done, void *context) {
	@autoreleasepool {
		NSString *string = [[NSString alloc] initWithBytes:text length:length encoding:NSUTF8StringEncoding];
		if (!string) return false;
		NSSpellChecker *checker = NSSpellChecker.sharedSpellChecker;
		NSMutableDictionary *options = [NSMutableDictionary dictionary];
		if (language) options[NSTextCheckingOrthographyKey] = [NSOrthography defaultOrthographyForLanguage:@(language)];
		[checker requestCheckingOfString:string range:NSMakeRange(0, string.length) types:NSTextCheckingTypeSpelling options:options inSpellDocumentWithTag:document
			completionHandler:^(NSInteger sequence, NSArray<NSTextCheckingResult *> *results, NSOrthography *orthography, NSInteger word_count) {
			SystemSpellingRange *ranges = results.count ? SDL_malloc(results.count * sizeof *ranges) : NULL;
			int count = 0;
			NSUInteger at = 0; // 前面的已经换算过
			size_t bytes = 0;
			for (NSTextCheckingResult *result in results) {
				const NSRange range = result.range;
				if (!ranges || result.resultType != NSTextCheckingTypeSpelling || range.location < at || NSMaxRange(range) > string.length) continue;
				bytes += get_bytes(string, NSMakeRange(at, range.location - at));
				const size_t size = get_bytes(string, range);
				ranges[count++] = (SystemSpellingRange){bytes, size};
				bytes += size;
				at = NSMaxRange(range);
			}
			done(context, ranges, count);
			SDL_free(ranges);
		}];
		return true;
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
