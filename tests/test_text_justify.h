#pragma once
#include "test_rich_text.h"

// 每个字的位置由 NSTextLayoutManager 得到。
static void test_justified_text(void) {
	static const struct { const char *text; float width; int count; float x[32]; } samples[] = {
		{"The quick brown fox jumps over the lazy dog and runs away.", 150, 20, {0, 8.5, 16.6, 24.3, 31.3, 42.8, 50.9, 54.7, 62.5, 69.8, 76.8, 88.4, 93.8, 101.8, 112.2, 120, 127, 135.2, 143.1, 150}},
		{"全部都是中文的一段文字没有任何空格和标点符号所以只能拉开字距来对齐", 150, 12, {0, 13.3, 27, 40.7, 54.4, 68.1, 81.9, 95.6, 109.3, 123, 136.7, 150}},
		{"中文 English 混排 test 文字在一行里面还有更多的内容", 190, 24, {0, 12.9, 25.8, 30.08, 38.45, 45.96, 53.81, 57.02, 60.16, 66.89, 74.46, 78.74, 92.34, 105.24, 109.52, 114.82, 122.12, 128.82, 133.43, 137.71, 151.31, 164.21, 177.11, 190.01}},
		{"全部中文，标点。「引号」！也要看看怎么处理它们的间距", 190, 8, {0, 13.29, 26.97, 40.65, 54.33, 68.58, 81.87, 95.55}},
		{"nnnn nnnn nnnn nnnnnnnnnnnnnnnnnnnnnnnnnn", 110, 15, {0, 7.51, 15.02, 22.53, 30.04, 36.8, 47.49, 55, 62.51, 70.02, 76.78, 87.47, 94.98, 102.49, 110}},
		{"nnnn nnnn nnnn nnnnnnnnnnnnnnnnnnnnnnnnnn", 140, 15, {0, 9, 19.48, 29.96, 38.96, 46.53, 59.52, 70, 80.48, 89.48, 97.05, 110.04, 120.52, 131, 140}},
		{"nnnn nnnn nnnn nnnnnnnnnnnnnnnnnnnnnnnnnn", 170, 15, {0, 9.39, 20.66, 31.93, 41.32, 54.63, 73.75, 85.02, 96.29, 105.68, 118.99, 138.11, 149.38, 160.65, 170.04}},
		{"中文 ill 中文 mmm wwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwww", 150, 14, {0, 14.56, 29.12, 36.78, 45.66, 52.19, 57.06, 64.72, 83.36, 97.92, 105.58, 122.56, 137.12, 150.02}}
	};
	TextContentStorage *storage = text_content_storage_create();
	TextLayoutManager *manager = text_layout_manager_create(storage, font_manager_get_font(13, FONT_WEIGHT_REGULAR));
	for (size_t i = 0; i < SDL_arraysize(samples); i++) {
		AttributedText *text = attributed_text_create(samples[i].text);
		attributed_text_set_paragraph(text, STRING_RANGE_ALL, (ParagraphStyle){.alignment = TEXT_ALIGN_JUSTIFIED});
		text_content_storage_set_text(storage, text);
		attributed_text_destroy(text);
		text_layout_manager_set_container(manager, (TextContainer){.width = samples[i].width});
		const TextLineFragment line = text_layout_manager_get_line(manager, 0, 0);
		size_t offset = 0;
		const float tolerance = 1; // 标点两边的分配略有不同，还有取整的误差
		for (int k = 0; k < samples[i].count && uses_system_font(); k++) {
			const float x = text_layout_manager_get_x(manager, &line, offset);
			if (!is_close(x, samples[i].x[k], tolerance)) fprintf(stderr, "  %zu 第 %d 个字 %g，应为 %g\n", i, k, (double)x, (double)samples[i].x[k]);
			assert(is_close(x, samples[i].x[k], tolerance));
			offset = text_layout_manager_step(manager, offset, false);
		}
		assert(line.x == 0 && is_close(line.width, samples[i].width, 0.01f));
		// 最后一行不拉开。
		const TextLineFragment last = text_layout_manager_get_line(manager, 0, SDL_MAX_SINT32);
		assert(last.index > 0 && !last.wraps && last.width < samples[i].width);
	}
	// 附件随文字移动，换行符之前的一行也不拉开。
	AttributedText *text = attributed_text_create("one ");
	SDL_Surface *image = SDL_CreateSurface(10, 10, SDL_PIXELFORMAT_RGBA32);
	attributed_text_append_attachment(text, (TextAttachment){.image = image}, (TextStyle){0});
	SDL_DestroySurface(image);
	attributed_text_append(text, " two three\nshort", (TextStyle){0});
	attributed_text_set_paragraph(text, STRING_RANGE_ALL, (ParagraphStyle){.alignment = TEXT_ALIGN_JUSTIFIED});
	text_content_storage_set_text(storage, text);
	attributed_text_destroy(text);
	text_layout_manager_set_container(manager, (TextContainer){.width = 90});
	SDL_FRect rect;
	const TextLineFragment first = text_layout_manager_get_line(manager, 0, 0);
	assert(text_layout_manager_get_attachment_rect(manager, 4, &rect) && rect.x > 30 && is_close(rect.x + rect.w / 2, (text_layout_manager_get_x(manager, &first, 4) + text_layout_manager_get_x(manager, &first, 7)) / 2, 8));
	assert(text_layout_manager_get_line(manager, 1, 0).width < 60);
	text_layout_manager_release(manager);
	text_content_storage_release(storage);
	printf("PASS: %s\n", __func__);
}
