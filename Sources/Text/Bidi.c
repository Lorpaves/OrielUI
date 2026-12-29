#include "Bidi.h"

typedef enum BidiClass { L, R, AL, EN, ES, ET, AN, CS, NSM, BN, NI, LRI, RLI, FSI, PDI } BidiClass;
#include "BidiTable.h"

enum { MAX_DEPTH = 125, MAX_BRACKETS = 63 }; // 标准规定的上限

// 去掉隔离内容和控制符之后，同一层的一个字符。
typedef struct Item {
	int index;  // 在段落中的位置
	int pair;   // 左括号对应的右括号，0 表示没有
	Uint8 class, original;
} Item;

typedef struct Bidi {
	const Uint32 *codepoints;
	Uint8 *classes, *levels;
	Item *items; // 每一层依次使用
} Bidi;

static BidiClass get_class(Uint32 cp) {
	int low = 0, high = (int)SDL_arraysize(BIDI_RANGES) - 1;
	while (low <= high) {
		int middle = (low + high) / 2;
		if (cp < BIDI_RANGES[middle].first) high = middle - 1;
		else if (cp > BIDI_RANGES[middle].last) low = middle + 1;
		else return BIDI_RANGES[middle].class;
	}
	return L;
}

bool bidi_is_right_to_left(Uint32 cp) {
	if (cp < 0x590) return false;
	BidiClass class = get_class(cp);
	return class == R || class == AL || class == AN || class == RLI;
}

static bool is_isolate(BidiClass class) {
	return class == LRI || class == RLI || class == FSI;
}

// 隔离符 start 对应的结束位置，没有结束符时为 end。
static int find_isolate_end(const Bidi *bidi, int start, int end) {
	int depth = 1;
	for (int i = start + 1; i < end; i++) {
		if (is_isolate(bidi->classes[i])) depth++;
		else if (bidi->classes[i] == PDI && --depth == 0) return i;
	}
	return end;
}

// 第一个有方向的字符是否从右向左，跳过隔离的内容。
static bool starts_right_to_left(const Bidi *bidi, int start, int end) {
	for (int i = start; i < end; i++) {
		BidiClass class = bidi->classes[i];
		if (class == L) return false;
		if (class == R || class == AL) return true;
		if (is_isolate(class)) i = find_isolate_end(bidi, i, end);
	}
	return false;
}

// MARK: ---Rules---
// W1–W7：确定数字、附加符号和数字周围标点的类别。
static void resolve_weak(Item *items, int count, BidiClass edge) {
	BidiClass previous = edge;
	for (int i = 0; i < count; i++) { // W1
		if (items[i].class == NSM) items[i].class = previous;
		bool isolate = is_isolate(items[i].class) || items[i].class == PDI;
		if (isolate) items[i].class = NI;
		previous = items[i].class;
	}
	BidiClass strong = edge;
	for (int i = 0; i < count; i++) { // W2、W3
		BidiClass class = items[i].class;
		if (class == L || class == R || class == AL) strong = class;
		if (class == EN && strong == AL) items[i].class = AN;
	}
	for (int i = 0; i < count; i++) {
		if (items[i].class == AL) items[i].class = R;
	}
	for (int i = 1; i + 1 < count; i++) { // W4
		BidiClass class = items[i].class, before = items[i - 1].class;
		if (before != items[i + 1].class) continue;
		if ((before == EN && (class == ES || class == CS)) || (before == AN && class == CS)) items[i].class = before;
	}
	for (int i = 0; i < count; i++) { // W5、W6
		if (items[i].class == ET) {
			int end = i;
			while (end < count && items[end].class == ET) end++;
			bool number = (i > 0 && items[i - 1].class == EN) || (end < count && items[end].class == EN);
			for (; i < end; i++) items[i].class = number ? EN : NI;
			i--;
		} else if (items[i].class == ES || items[i].class == CS) {
			items[i].class = NI;
		}
	}
	strong = edge;
	for (int i = 0; i < count; i++) { // W7
		if (items[i].class == L || items[i].class == R) strong = items[i].class;
		if (items[i].class == EN && strong == L) items[i].class = L;
	}
}

// 返回与左括号对应的右括号，不是左括号时返回 0。
static Uint32 get_closing_bracket(Uint32 cp) {
	static const Uint16 pairs[][2] = {
		{'(', ')'}, {'[', ']'}, {'{', '}'}, {0x2045, 0x2046}, {0x207D, 0x207E}, {0x208D, 0x208E},
		{0x2329, 0x3009}, {0x3008, 0x3009}, {0xFF08, 0xFF09}, {0xFF3B, 0xFF3D}, {0xFF5B, 0xFF5D},
		{0xFF5F, 0xFF60}, {0xFF62, 0xFF63}
	};
	if (cp < 0x80 && cp != '(' && cp != '[' && cp != '{') return 0;
	for (size_t i = 0; i < SDL_arraysize(pairs); i++) {
		if (pairs[i][0] == cp) return pairs[i][1];
	}
	// 其余的括号都是左右相邻的编号，左侧为偶数。
	bool even_pairs = (cp >= 0x2308 && cp <= 0x230B) || (cp >= 0x2768 && cp <= 0x2775) || (cp >= 0x27E6 && cp <= 0x27EF) ||
		(cp >= 0x2E22 && cp <= 0x2E29) || (cp >= 0x300A && cp <= 0x3011) || (cp >= 0x3014 && cp <= 0x301B) ||
		(cp >= 0xFE59 && cp <= 0xFE5E);
	if (even_pairs && cp < 0xFE59) return cp % 2 == 0 ? cp + 1 : 0;
	if (even_pairs) return cp % 2 == 1 ? cp + 1 : 0;
	if ((cp >= 0x2983 && cp <= 0x2998) || cp == 0x27C5 || cp == 0x29FC) {
		if (cp == 0x298D) return 0x2990; // 这两对交叉排列
		if (cp == 0x298F) return 0x298E;
		return cp % 2 == 1 || cp == 0x29FC ? cp + 1 : 0;
	}
	return cp == 0x29D8 || cp == 0x29DA ? cp + 1 : 0;
}

static BidiClass get_strong(const Item *item) {
	if (item->class == L) return L;
	return item->class == R || item->class == EN || item->class == AN ? R : NI;
}

static void set_bracket(Item *items, int count, int i, BidiClass class) {
	items[i].class = class;
	while (++i < count && items[i].original == NSM) items[i].class = class;
}

// N0：成对的括号使用同一个方向，并尽量与括号内的文字或段落一致。
static void resolve_brackets(const Bidi *bidi, Item *items, int count, BidiClass direction) {
	struct { Uint32 closing; int item; } stack[MAX_BRACKETS];
	int depth = 0;
	for (int i = 0; i < count; i++) {
		if (items[i].class != NI) continue;
		Uint32 cp = bidi->codepoints[items[i].index], closing = get_closing_bracket(cp);
		if (closing) {
			if (depth == MAX_BRACKETS) break;
			stack[depth].closing = closing;
			stack[depth++].item = i;
			continue;
		}
		if (cp == 0x232A) cp = 0x3009;
		for (int k = depth - 1; k >= 0; k--) {
			if (stack[k].closing != cp) continue;
			items[stack[k].item].pair = i;
			depth = k;
			break;
		}
	}
	BidiClass before = direction;
	for (int i = 0; i < count; i++) {
		if (items[i].pair) {
			bool same = false, opposite = false;
			for (int k = i + 1; k < items[i].pair && !same; k++) {
				BidiClass strong = get_strong(&items[k]);
				same = strong == direction;
				opposite |= strong != NI && !same;
			}
			if (same || opposite) {
				BidiClass class = !same && before != direction ? before : direction;
				set_bracket(items, count, items[i].pair, class);
				set_bracket(items, count, i, class);
			}
		}
		BidiClass strong = get_strong(&items[i]);
		if (strong != NI) before = strong;
	}
}

// N1、N2：空格和标点两侧方向相同时随两侧，否则随所在的层。
static void resolve_neutral(Item *items, int count, BidiClass direction) {
	BidiClass before = direction;
	for (int i = 0; i < count; i++) {
		BidiClass strong = get_strong(&items[i]);
		if (strong != NI) {
			before = strong;
			continue;
		}
		int end = i;
		while (end < count && get_strong(&items[end]) == NI) end++;
		BidiClass after = end < count ? get_strong(&items[end]) : direction;
		for (; i < end; i++) items[i].class = before == after ? before : direction;
		i--;
	}
}

// 计算 [start, end) 的层级，其中隔离的内容作为一个整体参与外层，再单独计算。
static void resolve_range(Bidi *bidi, int start, int end, int level) {
	BidiClass direction = level % 2 ? R : L;
	Item *items = bidi->items;
	int count = 0;
	for (int i = start; i < end; i++) {
		BidiClass class = bidi->classes[i];
		if (class == BN) continue;
		items[count++] = (Item){.index = i, .class = (Uint8)class, .original = (Uint8)class};
		if (is_isolate(class)) i = find_isolate_end(bidi, i, end) - 1;
	}
	resolve_weak(items, count, direction);
	resolve_brackets(bidi, items, count, direction);
	resolve_neutral(items, count, direction);

	// I1、I2。控制符没有宽度，随前一个字符，不会把文字分开。
	for (int i = start; i < end; i++) bidi->levels[i] = (Uint8)level;
	for (int i = 0; i < count; i++) {
		BidiClass class = items[i].class;
		int added = level % 2 ? class != R : class == R ? 1 : class == L ? 0 : 2;
		bidi->levels[items[i].index] = (Uint8)(level + added);
	}
	for (int i = start + 1; i < end; i++) {
		if (bidi->classes[i] == BN) bidi->levels[i] = bidi->levels[i - 1];
	}

	for (int i = start; i < end; i++) {
		BidiClass class = bidi->classes[i];
		if (!is_isolate(class)) continue;
		int close = find_isolate_end(bidi, i, end);
		bool right = class == RLI || (class == FSI && starts_right_to_left(bidi, i + 1, close));
		int inner = right ? (level + 1) | 1 : (level + 2) & ~1;
		if (inner <= MAX_DEPTH) resolve_range(bidi, i + 1, close, inner);
		i = close - 1;
	}
}

int bidi_get_levels(const Uint32 *codepoints, int count, Uint8 *levels) {
	Bidi bidi = {.codepoints = codepoints, .levels = levels};
	bidi.classes = SDL_malloc((size_t)count + 1);
	bidi.items = SDL_malloc(((size_t)count + 1) * sizeof(Item));
	int base = -1;
	if (bidi.classes && bidi.items) {
		for (int i = 0; i < count; i++) bidi.classes[i] = (Uint8)get_class(codepoints[i]);
		base = starts_right_to_left(&bidi, 0, count);
		resolve_range(&bidi, 0, count, base);
	}
	SDL_free(bidi.classes);
	SDL_free(bidi.items);
	return base;
}
