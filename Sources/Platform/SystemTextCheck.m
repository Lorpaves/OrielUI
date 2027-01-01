#import <AppKit/AppKit.h>
#include "SystemTextCheck.h"

static size_t get_bytes(NSString *string, NSRange range) {
	return [[string substringWithRange:range] lengthOfBytesUsingEncoding:NSUTF8StringEncoding];
}

// 文字很短或者大部分是中文时，再试拼写检查现在的语言。
static NSString *find_correction(NSSpellChecker *checker, NSString *string, NSRange range, NSOrthography *orthography, int document) {
	NSString *const language = orthography.dominantLanguage;
	NSString *found = language && ![language isEqualToString:@"und"] ? [checker correctionForWordRange:range inString:string language:language inSpellDocumentWithTag:document] : nil;
	return found ? found : [checker correctionForWordRange:range inString:string language:checker.language inSpellDocumentWithTag:document];
}

int system_text_check(const char *text, size_t length, size_t from, size_t to, Uint32 types, int document, SystemTextCheck **checks) {
	static const struct { SystemTextCheckType type; NSTextCheckingType system; } pairs[] = {
		{SYSTEM_TEXT_CHECK_QUOTES, NSTextCheckingTypeQuote}, {SYSTEM_TEXT_CHECK_DASHES, NSTextCheckingTypeDash}, {SYSTEM_TEXT_CHECK_REPLACEMENTS, NSTextCheckingTypeReplacement},
		{SYSTEM_TEXT_CHECK_LINKS, NSTextCheckingTypeLink}, {SYSTEM_TEXT_CHECK_CORRECTIONS, NSTextCheckingTypeSpelling},
		{SYSTEM_TEXT_CHECK_CORRECTIONS, NSTextCheckingTypeCorrection} // 如单独的 i 换成 I
	};
	*checks = NULL;
	@autoreleasepool {
		NSString *string = [[NSString alloc] initWithBytes:text length:length encoding:NSUTF8StringEncoding];
		if (!string) return 0;
		NSSpellChecker *checker = NSSpellChecker.sharedSpellChecker;
		NSTextCheckingTypes wanted = 0;
		for (size_t i = 0; i < SDL_arraysize(pairs); i++) if (types & pairs[i].type) wanted |= pairs[i].system;
		NSOrthography *orthography;
		NSArray<NSTextCheckingResult *> *results = [checker checkString:string range:NSMakeRange(0, string.length) types:wanted options:nil inSpellDocumentWithTag:document orthography:&orthography wordCount:NULL];
		SystemTextCheck *list = results.count ? SDL_calloc(results.count, sizeof *list) : NULL;
		int count = 0;
		size_t bytes = 0, last = 0; // last 为前一项的末尾，同一个词可能有两种结果
		NSUInteger at = 0; // 前面的已经换算过
		for (NSTextCheckingResult *result in results) {
			const NSRange range = result.range;
			if (!list || range.location < at || NSMaxRange(range) > string.length) continue;
			bytes += get_bytes(string, NSMakeRange(at, range.location - at));
			at = range.location;
			const size_t size = get_bytes(string, range);
			if (bytes >= to || bytes + size <= from || bytes < last) continue;
			NSString *replacement = nil;
			SystemTextCheckType type = 0;
			for (size_t i = 0; i < SDL_arraysize(pairs); i++) if (result.resultType == pairs[i].system) type = pairs[i].type;
			if (type == SYSTEM_TEXT_CHECK_LINKS) replacement = result.URL.absoluteString;
			else if (result.resultType == NSTextCheckingTypeSpelling) replacement = find_correction(checker, string, range, orthography, document);
			else replacement = result.replacementString;
			if (!type || !replacement.length || [replacement isEqualToString:[string substringWithRange:range]]) continue;
			last = bytes + size;
			list[count++] = (SystemTextCheck){type, bytes, size, SDL_strdup(replacement.UTF8String)};
		}
		*checks = list;
		return count;
	}
}
