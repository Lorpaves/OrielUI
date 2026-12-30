#include "RendererInternal.h"

// 组画完之后的处理：输入一张纹理，输出一张同样大小的纹理，之后与普通的组没有区别。

// 与着色器中的 FilterUniform 对应。
typedef struct {
	float rows[3][4], opacity, _pad[3];
} FilterUniform;
_Static_assert(sizeof(FilterUniform) == 64, "FilterUniform layout");

bool render_list_set_filter(RenderList *list, RenderGroup *group, const FilterEffect *effect, float scale, int *margin) {
	LayerFilter *filters = render_list_reserve(list->filters, list->filter_count + 1, &list->filter_capacity, sizeof(LayerFilter));
	if (!filters) return false;
	list->filters = filters;
	LayerFilter *filter = &filters[list->filter_count];
	float sigma = effect->blur * scale;
	*filter = (LayerFilter){.effect = *effect, .blurs = sigma > 0.1f, .first_vertex = list->vertex_count};
	TextVertex *vertices = render_list_add_vertices(list, 6);
	if (!vertices) return false;
	render_set_unit_quad(vertices, (SDL_FColor){1, 1, 1, 1});
	if (filter->blurs && !blur_init(&filter->blur, list, sigma * sigma, blur_get_levels(sigma), true)) return false;
	*margin = filter->blurs ? filter->blur.margin : 0;
	group->filter = ++list->filter_count;
	return true;
}

static const LayerFilter *get_filter(const Renderer *r, const GroupPage *page) {
	return &r->list.filters[r->list.groups[page->first - 1].filter - 1];
}

bool filter_prepare(Renderer *r, GroupPage *page) {
	const LayerFilter *filter = get_filter(r, page);
	if (!renderer_prepare_float_pipelines(r)) return false;
	if (filter_changes_color(&filter->effect)) renderer_prepare_filter_pipeline(r);
	if (filter->blurs && !blur_prepare(&filter->blur, r, page->width, page->height, page->steps)) return false;
	page->result = renderer_acquire_target(r, RENDER_FLOAT_FORMAT, page->width, page->height);
	return page->result != NULL;
}

bool filter_render(Renderer *r, RenderFrame *frame, const GroupPage *page) {
	const LayerFilter *filter = get_filter(r, page);
	const Blur *blur = &filter->blur;
	SDL_GPUTexture *source = page->texture;
	if (filter->blurs) {
		int level = SDL_min(1, blur->levels);
		if (!blur_draw_step(blur, r, frame, source, page->steps[0], page->width >> level, page->height >> level, NULL, false)) return false;
		source = blur_shrink(blur, r, frame, page->steps, page->width, page->height);
		source = source ? blur_render(blur, r, frame, source, page->steps, page->width, page->height) : NULL;
		if (!source) return false;
	}
	if (!renderer_begin_pass(frame, page->result, (SDL_Rect){0, 0, page->width, page->height}, 1, (SDL_FColor){0})) return false;
	FilterUniform uniform = {.opacity = filter->effect.opacity};
	SDL_memcpy(uniform.rows, filter->effect.matrix, sizeof uniform.rows);
	SDL_PushGPUFragmentUniformData(frame->cmd, 1, &uniform, sizeof uniform);
	// 只模糊，或者这个平台没有 fs_filter 时，颜色不变。
	bool recolors = r->shared->filter_pipeline && filter_changes_color(&filter->effect);
	renderer_draw_quad(r, frame, recolors ? r->shared->filter_pipeline : r->shared->pipelines[1][DRAW_IMAGE], source, filter->first_vertex,
		(SDL_FRect){0, 0, (float)page->width, (float)page->height}, 0);
	renderer_end_pass(frame);
	return true;
}
