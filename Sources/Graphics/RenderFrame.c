#include "SystemColor.h"
#include "RendererInternal.h"

typedef struct {
	float origin[2], size[2]; // 当前渲染目标在窗口中的位置和大小，逻辑坐标
	Uint32 first_instance, _pad;
} ScreenUniform;

// 对应 Metal 中的 FrameUniform。
typedef struct {
	float scale[2];        // 物理像素到逻辑坐标
	float origin[2];       // 当前渲染目标在窗口中的位置
	Uint32 mask;
	float opacity;
	float group_origin[2]; // 离屏组在窗口中的位置
	float content_headroom, display_headroom;
	float wide, _pad;
} FrameUniform;
_Static_assert(sizeof(FrameUniform) == 48, "FrameUniform layout");

void renderer_draw_quad(Renderer *r, const RenderFrame *frame, SDL_GPUGraphicsPipeline *pipeline, SDL_GPUTexture *texture,
		Uint32 vertices, SDL_FRect target, Uint32 mask) {
	const SDL_Rect *region = &frame->region;
	ScreenUniform screen = {
		.origin = {((float)region->x - target.x) / target.w, ((float)region->y - target.y) / target.h},
		.size = {(float)region->w / target.w, (float)region->h / target.h},
		.first_instance = vertices
	};
	FrameUniform uniform = {
		.scale = {frame->unit.x, frame->unit.y}, .origin = {(float)region->x, (float)region->y}, .mask = mask,
		.content_headroom = 1, .display_headroom = r->headroom, .wide = r->deep_color
	};
	SDL_PushGPUVertexUniformData(frame->cmd, 0, &screen, sizeof screen);
	SDL_PushGPUFragmentUniformData(frame->cmd, 0, &uniform, sizeof uniform);
	SDL_BindGPUGraphicsPipeline(frame->pass, pipeline);
	SDL_BindGPUVertexStorageBuffers(frame->pass, 0, &r->text_buffer, 1);
	SDL_BindGPUFragmentStorageBuffers(frame->pass, 0, (SDL_GPUBuffer *[]){r->clip_buffer, r->gradient_buffer}, 2);
	SDL_BindGPUFragmentSamplers(frame->pass, 0, &(SDL_GPUTextureSamplerBinding){texture, r->shared->text_sampler}, 1);
	SDL_DrawGPUPrimitives(frame->pass, 6, 1, 0, 0);
}

// 从画好的 page 得到模糊后的形状，颜色为白色。其中每个组四周都留有空白，整张一起模糊不会互相影响。
static bool render_shadow(Renderer *r, RenderFrame *frame, const GroupPage *page) {
	const Blur *blur = &r->list.groups[page->first - 1].shadow.blur;
	int level = SDL_min(1, blur->levels);
	SDL_Rect region = {0, 0, page->width >> level, page->height >> level};
	SDL_FRect whole = {0, 0, (float)region.w, (float)region.h};
	// 从全白开始，只保留有内容的部分，内容的颜色就不会影响阴影。
	if (!renderer_begin_pass(frame, page->steps[0], region, 1, (SDL_FColor){1, 1, 1, 1})) return false;
	renderer_draw_quad(r, frame, r->shared->pipelines[1][DRAW_IMAGE_MASK], page->texture, blur->first_vertex, whole, 0);
	renderer_end_pass(frame);
	SDL_GPUTexture *source = blur_shrink(blur, r, frame, page->steps, page->width, page->height);
	return source && blur_render(blur, r, frame, source, page->steps, page->width, page->height);
}

// 与着色器中的 GlassUniform 对应。
typedef struct {
	SDL_FColor tint;
	float saturation, darkest, brightest, prepares;
} GlassUniform;

static bool render_glass_step(Renderer *r, RenderFrame *frame, SDL_GPUTexture *source, SDL_GPUTexture *target, SDL_Rect region, GlassUniform uniform) {
	if (!renderer_begin_pass(frame, target, region, 1, (SDL_FColor){0})) return false;
	SDL_PushGPUFragmentUniformData(frame->cmd, 0, &uniform, sizeof uniform);
	SDL_BindGPUGraphicsPipeline(frame->pass, r->shared->glass_pipeline);
	SDL_BindGPUVertexStorageBuffers(frame->pass, 0, &r->text_buffer, 1);
	SDL_BindGPUFragmentStorageBuffers(frame->pass, 0, (SDL_GPUBuffer *[]){r->clip_buffer, r->gradient_buffer}, 2);
	SDL_BindGPUFragmentSamplers(frame->pass, 0, &(SDL_GPUTextureSamplerBinding){source, r->shared->text_sampler}, 1);
	SDL_DrawGPUPrimitives(frame->pass, 3, 1, 0, 0);
	renderer_end_pass(frame);
	return true;
}

static void get_glass_size(const GlassItem *glass, int *width, int *height) {
	const Blur *blur = &glass->blur;
	int size = 1 << blur->levels;
	*width = (glass->region.w + blur->margin * 2 + size - 1) / size * size;
	*height = (glass->region.h + blur->margin * 2 + size - 1) / size * size;
}

// 读不到桌面的内容，先在透出桌面的地方画上不透明的颜色，毛玻璃和液态玻璃才不会变黑。
static void fill_window_backdrops(Renderer *r, RenderFrame frame, const GlassItem *glass, float ratio) {
	bool transformed = glass->group && r->list.groups[glass->group - 1].in_transform; // 坐标与窗口不同
	if (!r->list.window_backdrop_count || transformed) return;
	SDL_FPoint unit = {frame.width / (float)frame.viewport.w / ratio, frame.height / (float)frame.viewport.h / ratio};
	float x = (float)(glass->region.x - glass->blur.margin) * ratio, y = (float)(glass->region.y - glass->blur.margin) * ratio;
	ScreenUniform screen = {.origin = {x * unit.x, y * unit.y}, .size = {(float)frame.region.w * unit.x, (float)frame.region.h * unit.y}};
	FrameUniform uniform = {.scale = {unit.x, unit.y}, .origin = {x, y}, .content_headroom = 1, .display_headroom = r->headroom, .wide = r->deep_color};
	SDL_Rect inside = {
		(int)((float)glass->blur.margin * ratio), (int)((float)glass->blur.margin * ratio),
		(int)SDL_ceilf((float)glass->region.w * ratio), (int)SDL_ceilf((float)glass->region.h * ratio)
	};
	SDL_SetGPUScissor(frame.pass, &inside);
	SDL_PushGPUFragmentUniformData(frame.cmd, 0, &uniform, sizeof uniform);
	SDL_BindGPUGraphicsPipeline(frame.pass, r->shared->pipelines[1][DRAW_VIEW]);
	SDL_BindGPUVertexStorageBuffers(frame.pass, 0, &r->view_buffer, 1);
	SDL_BindGPUFragmentStorageBuffers(frame.pass, 0, (SDL_GPUBuffer *[]){r->clip_buffer, r->gradient_buffer}, 2);
	for (Uint32 i = 0; i < r->list.window_backdrop_count; i++) {
		screen.first_instance = r->list.window_backdrops[i].view;
		SDL_PushGPUVertexUniformData(frame.cmd, 0, &screen, sizeof screen);
		SDL_DrawGPUPrimitives(frame.pass, 6, 1, 0, 0);
	}
	SDL_SetGPUScissor(frame.pass, &frame.region);
}

// 把后面现在的画面取到 target，大小为原来的 ratio 倍。这时没有正在进行的 pass。
static bool capture_glass(Renderer *r, RenderFrame *frame, const GlassItem *glass, SDL_GPUTexture *canvas, SDL_GPUTexture *target, float ratio) {
	const Blur *blur = &glass->blur;
	int width, height;
	get_glass_size(glass, &width, &height);
	SDL_FRect inside = {(float)blur->margin * ratio, (float)blur->margin * ratio, (float)glass->region.w * ratio, (float)glass->region.h * ratio};
	if (!renderer_begin_pass(frame, target, (SDL_Rect){0, 0, (int)((float)width * ratio), (int)((float)height * ratio)}, 1, (SDL_FColor){0})) return false;
	fill_window_backdrops(r, *frame, glass, ratio);
	renderer_draw_quad(r, frame, r->shared->pipelines[1][DRAW_IMAGE], canvas, glass->first_vertex, inside, 0);
	// 再加上所在的组中已经画好的部分，从外到里。中间有旋转或缩放时，外面的组坐标不同，不包括它们。
	Uint32 chain[32];
	int count = 0;
	for (Uint32 k = glass->group; k && count < (int)SDL_arraysize(chain); k = r->list.groups[k - 1].parent) {
		chain[count++] = k;
		if (r->list.groups[k - 1].transformed) break;
	}
	SDL_Rect clip = {(int)inside.x, (int)inside.y, (int)SDL_ceilf(inside.w), (int)SDL_ceilf(inside.h)};
	SDL_SetGPUScissor(frame->pass, &clip);
	while (count > 0) {
		const RenderGroup *group = &r->list.groups[chain[--count] - 1];
		if (!group->page) continue;
		const GroupPage *page = &r->pages[group->page - 1];
		renderer_draw_quad(r, frame, r->shared->pipelines[1][DRAW_IMAGE], page->texture, blur->first_vertex, (SDL_FRect){
			inside.x + (float)(group->region.x - group->page_x - glass->region.x) * ratio,
			inside.y + (float)(group->region.y - group->page_y - glass->region.y) * ratio,
			(float)page->width * ratio, (float)page->height * ratio
		}, 0);
	}
	renderer_end_pass(frame);
	return true;
}

// 液态玻璃需要三张画面：清楚的、略微模糊的，以及在它的基础上继续模糊得到的磨砂的。
static bool render_liquid(Renderer *r, RenderFrame *frame, const GlassItem *glass, SDL_GPUTexture *canvas) {
	const Blur *blur = &glass->blur;
	const LiquidUniform *liquid = &glass->liquid;
	bool own = liquid->prepared <= 0; // 清楚的画面单独一张
	if (own && !capture_glass(r, frame, glass, canvas, glass->sharp, liquid->pixels >= 2 ? 0.5f : 1)) return false;
	if (glass->is_sharp) return true;
	int width, height;
	get_glass_size(glass, &width, &height);
	if (!capture_glass(r, frame, glass, canvas, glass->steps[0], blur->levels ? 0.5f : 1)) return false;
	SDL_GPUTexture *source = blur_shrink(blur, r, frame, glass->steps, width, height), *converted = glass->steps[SDL_max(blur->levels, 1) + 3];
	int small_width = width >> blur->levels, small_height = height >> blur->levels;
	if (!source || !render_glass_step(r, frame, source, converted, (SDL_Rect){0, 0, small_width, small_height}, (GlassUniform){.prepares = 1})) return false;
	SDL_GPUTexture *soft = blur_render(blur, r, frame, converted, glass->steps, width, height);
	return soft && blur_draw_step(&glass->frost, r, frame, soft, glass->frost_steps[0], small_width, small_height, glass->frost.taps, false) &&
		blur_draw_step(&glass->frost, r, frame, glass->frost_steps[0], glass->frost_steps[1], small_width, small_height, glass->frost.taps, true);
}

// 折射、颜色和高光都在着色器中计算。
static void draw_liquid(Renderer *r, const RenderFrame *frame, const GlassItem *glass, const DrawCommand *command) {
	SDL_Rect clip;
	if (!SDL_GetRectIntersection(&command->clip, &frame->limit, &clip) || !SDL_GetRectIntersection(&clip, &glass->bounds, &clip)) return;
	clip.x -= frame->region.x;
	clip.y -= frame->region.y;
	SDL_SetGPUScissor(frame->pass, &clip);
	const SDL_Rect *region = &frame->region;
	SDL_FRect target;
	SDL_RectToFRect(&glass->bounds, &target);
	ScreenUniform screen = {
		.origin = {((float)region->x - target.x) / target.w, ((float)region->y - target.y) / target.h},
		.size = {(float)region->w / target.w, (float)region->h / target.h}, .first_instance = glass->blur.first_vertex
	};
	FrameUniform uniform = {.scale = {frame->unit.x, frame->unit.y}, .origin = {(float)region->x, (float)region->y}, .mask = command->mask, .display_headroom = 1, .wide = r->deep_color};
	SDL_PushGPUVertexUniformData(frame->cmd, 0, &screen, sizeof screen);
	SDL_PushGPUFragmentUniformData(frame->cmd, 0, &uniform, sizeof uniform);
	SDL_PushGPUFragmentUniformData(frame->cmd, 1, &glass->liquid, sizeof glass->liquid);
	SDL_BindGPUGraphicsPipeline(frame->pass, r->shared->liquid_pipelines[r->deep_color]);
	SDL_BindGPUVertexStorageBuffers(frame->pass, 0, &r->text_buffer, 1);
	SDL_BindGPUFragmentStorageBuffers(frame->pass, 0, (SDL_GPUBuffer *[]){r->clip_buffer, r->gradient_buffer}, 2);
	// 不用模糊时，着色器仍然会读取另外两张，再乘以 0。不能使用没有画过的纹理，其中可能有 NaN，乘以 0 还是 NaN，玻璃会变黑。
	SDL_GPUTexture *soft = glass->is_sharp ? glass->sharp : glass->steps[SDL_max(glass->blur.levels, 1) + 1];
	SDL_GPUTexture *frost = glass->is_sharp ? glass->sharp : glass->frost_steps[1];
	SDL_BindGPUFragmentSamplers(frame->pass, 0, (SDL_GPUTextureSamplerBinding[]){
		{glass->sharp, r->shared->text_sampler}, {soft, r->shared->text_sampler}, {frost, r->shared->text_sampler}
	}, 3);
	SDL_DrawGPUPrimitives(frame->pass, 6, 1, 0, 0);
}

// 取出毛玻璃后面现在的画面，模糊并调整颜色。这时没有正在进行的 pass。
static bool render_glass(Renderer *r, RenderFrame *frame, const GlassItem *glass, SDL_GPUTexture *canvas) {
	if (glass->is_liquid) return render_liquid(r, frame, glass, canvas);
	const Blur *blur = &glass->blur;
	int width, height;
	get_glass_size(glass, &width, &height);
	if (!capture_glass(r, frame, glass, canvas, glass->steps[0], blur->levels ? 0.5f : 1)) return false;
	SDL_GPUTexture *source = blur_shrink(blur, r, frame, glass->steps, width, height);
	SDL_Rect region = {0, 0, width >> blur->levels, height >> blur->levels};
	SDL_GPUTexture *converted = glass->steps[SDL_max(blur->levels, 1) + 3];
	if (source && r->shared->glass_pipeline) {
		if (!render_glass_step(r, frame, source, converted, region, (GlassUniform){.prepares = 1})) return false;
		source = converted;
	}
	SDL_GPUTexture *blurred = source ? blur_render(blur, r, frame, source, glass->steps, width, height) : NULL;
	if (!blurred) return false;
	if (r->shared->glass_pipeline) return render_glass_step(r, frame, blurred, glass->texture, region, (GlassUniform){
		color_to_p3(glass->tint), glass->saturation, glass->darkest, glass->brightest, r->deep_color ? -1 : 0
	});
	// 没有 fs_glass 时不改变饱和度，只盖上颜色。边缘是半透明的，重复画几次就接近不透明，颜色不变。
	const SDL_FRect whole = {0, 0, (float)region.w, (float)region.h};
	if (!renderer_begin_pass(frame, converted, region, 1, (SDL_FColor){0})) return false;
	for (int i = 0; i < 10; i++) renderer_draw_quad(r, frame, r->shared->pipelines[1][DRAW_IMAGE], blurred, blur->first_vertex, whole, 0);
	renderer_end_pass(frame);
	const SDL_FColor *tint = &glass->tint;
	if (!renderer_begin_pass(frame, glass->texture, region, 1, (SDL_FColor){tint->r, tint->g, tint->b, 1})) return false;
	renderer_draw_quad(r, frame, r->shared->pipelines[1][DRAW_IMAGE], converted, glass->first_vertex + 12, whole, 0);
	renderer_end_pass(frame);
	return true;
}

static void draw_glass(Renderer *r, const RenderFrame *frame, const DrawCommand *command) {
	for (Uint32 i = command->first; i < command->first + command->count; i++) {
		const GlassItem *glass = &r->list.glasses[i];
		if (glass->is_liquid) {
			draw_liquid(r, frame, glass, command);
			continue;
		}
		const Blur *blur = &glass->blur;
		int size = 1 << blur->levels;
		SDL_Rect clip;
		if (!SDL_GetRectIntersection(&command->clip, &frame->limit, &clip) || !SDL_GetRectIntersection(&clip, &glass->region, &clip)) continue;
		clip.x -= frame->region.x;
		clip.y -= frame->region.y;
		SDL_SetGPUScissor(frame->pass, &clip);
		SDL_FRect whole = {
			(float)(glass->region.x - blur->margin), (float)(glass->region.y - blur->margin),
			(float)((glass->region.w + blur->margin * 2 + size - 1) / size * size), (float)((glass->region.h + blur->margin * 2 + size - 1) / size * size)
		};
		renderer_draw_quad(r, frame, r->shared->pipelines[r->deep_color][DRAW_IMAGE], glass->texture, glass->first_vertex + 6, whole, command->mask);
	}
}

// 阴影在内容的下面。整张画到对应的位置，只显示属于 group 的部分。
static void draw_group_shadow(Renderer *r, const RenderFrame *frame, const RenderGroup *group, const DrawCommand *batch) {
	const GroupPage *page = &r->pages[group->page - 1];
	SDL_Rect target = group->region, clip;
	target.x += group->shadow.offset_x;
	target.y += group->shadow.offset_y;
	if (!SDL_GetRectIntersection(&batch->clip, &frame->limit, &clip) || !SDL_GetRectIntersection(&clip, &target, &clip)) return;
	clip.x -= frame->region.x;
	clip.y -= frame->region.y;
	SDL_SetGPUScissor(frame->pass, &clip);
	SDL_FRect whole = {(float)(target.x - group->page_x), (float)(target.y - group->page_y), (float)page->width, (float)page->height};
	renderer_draw_quad(r, frame, r->shared->pipelines[r->deep_color][DRAW_IMAGE], page->shadow, group->shadow.first_vertex, whole, batch->mask);
}

// 与着色器中的 BlendUniform 对应。
typedef struct {
	float origin[2], mode, _pad;
} BlendUniform;

static void draw_batch(Renderer *r, const RenderFrame *frame, DrawCommand batch) {
	SDL_GPUCommandBuffer *cmd = frame->cmd;
	SDL_GPURenderPass *pass = frame->pass;
	const RenderGroup *group = batch.kind == DRAW_GROUP ? &r->list.groups[batch.first] : NULL;
	if (!batch.count) return;
	if (group && !group->page) return;
	if (group && group->shadow.enabled) draw_group_shadow(r, frame, group, &batch);

	// 裁剪矩形使用窗口坐标，换算到当前渲染目标。
	SDL_Rect clip;
	if (!SDL_GetRectIntersection(&batch.clip, &frame->limit, &clip)) return;
	if (group && !group->transformed && !SDL_GetRectIntersection(&clip, &group->region, &clip)) return;
	clip.x -= frame->region.x;
	clip.y -= frame->region.y;
	SDL_SetGPUScissor(pass, &clip);

	const SDL_Rect *region = &frame->region;
	float scale_x = frame->unit.x, scale_y = frame->unit.y;
	ScreenUniform screen = {
		.origin = {(float)region->x * scale_x, (float)region->y * scale_y},
		.size = {(float)region->w * scale_x, (float)region->h * scale_y},
		.first_instance = group ? group->first_vertex : batch.first
	};
	SDL_PushGPUVertexUniformData(cmd, 0, &screen, sizeof screen);
	FrameUniform uniform = {
		.scale = {scale_x, scale_y},
		.origin = {(float)region->x, (float)region->y},
		.mask = batch.mask,
		.content_headroom = batch.headroom, .display_headroom = r->headroom, .wide = r->deep_color
	};
	if (group) {
		uniform.opacity = group->opacity;
		uniform.group_origin[0] = (float)(group->region.x - group->page_x);
		uniform.group_origin[1] = (float)(group->region.y - group->page_y);
	}
	SDL_PushGPUFragmentUniformData(cmd, 0, &uniform, sizeof uniform);

	SDL_GPUBuffer *buffer = r->text_buffer;
	SDL_GPUTextureSamplerBinding texture = {batch.texture, r->shared->text_sampler};
	Uint32 vertices = batch.count, instances = 1;
	if (batch.kind == DRAW_VIEW || batch.kind == DRAW_VIEW_ADD || batch.kind == DRAW_VIEW_ERASE || batch.kind == DRAW_SHADOW || batch.kind == DRAW_INNER_SHADOW) {
		// 每个批次的 instance_id 从 0 开始，Metal 通过 first_instance 定位到对应数组。
		buffer = batch.kind == DRAW_SHADOW ? r->shadow_buffer : r->view_buffer;
		vertices = 6;
		instances = batch.count;
	} else if (batch.kind == DRAW_IMAGE || batch.kind == DRAW_IMAGE_ADD || batch.kind == DRAW_IMAGE_MASK) {
		texture.sampler = r->shared->image_sampler;
	} else if (group) {
		texture.texture = r->pages[group->page - 1].result;
		vertices = group->transformed ? group->vertex_count : 3;
	}
	DrawKind kind = batch.kind;
	if (group && group->transformed) {
		kind = DRAW_IMAGE; // 旋转和缩放后需要过滤，与普通图片相同
		texture.sampler = r->shared->image_sampler;
	}
	SDL_GPUGraphicsPipeline *pipeline = r->shared->pipelines[r->deep_color][kind];
	SDL_GPUTextureSamplerBinding backdrop = {0};
	if (group && group->blend_mode && group->backdrop) {
		const GlassItem *behind = &r->list.glasses[group->backdrop - 1];
		pipeline = r->shared->blend_pipelines[r->deep_color];
		backdrop = (SDL_GPUTextureSamplerBinding){behind->texture, r->shared->text_sampler};
		BlendUniform blend = {.origin = {(float)behind->region.x, (float)behind->region.y}, .mode = (float)group->blend_mode};
		SDL_PushGPUFragmentUniformData(cmd, 1, &blend, sizeof blend);
	}
	if (!pipeline) return; // 没有这个平台的着色器
	SDL_BindGPUGraphicsPipeline(pass, pipeline);
	SDL_BindGPUVertexStorageBuffers(pass, 0, &buffer, 1);
	SDL_BindGPUFragmentStorageBuffers(pass, 0, (SDL_GPUBuffer *[]){r->clip_buffer, r->gradient_buffer}, 2);
	if (texture.texture) SDL_BindGPUFragmentSamplers(pass, 0, (SDL_GPUTextureSamplerBinding[]){texture, backdrop}, backdrop.texture ? 2 : 1);
	SDL_DrawGPUPrimitives(pass, vertices, instances, 0, 0);
}

// 组内的命令已经画到离屏纹理，遇到组时只叠加结果，跳过其中的命令。
static void draw_range(Renderer *r, const RenderFrame *frame, Uint32 begin, Uint32 end) {
	for (Uint32 i = begin; i < end;) {
		DrawCommand batch = r->list.commands[i];
		draw_batch(r, frame, batch);
		i = batch.kind == DRAW_GROUP ? r->list.groups[batch.first].end : i + 1;
	}
}

// 移动坐标，让 group->region 正好落在 page 中它的位置。
static void enter_group(RenderFrame *frame, const RenderGroup *group, const GroupPage *page) {
	frame->region = (SDL_Rect){group->region.x - group->page_x, group->region.y - group->page_y, page->width, page->height};
	frame->limit = group->region;
	frame->unit = (SDL_FPoint){1 / group->scale, 1 / group->scale};
}

// 画完一张之后，得到它的阴影，或者按滤镜处理。
static bool finish_page(Renderer *r, RenderFrame *frame, const GroupPage *page) {
	if (page->radius >= 0 && !render_shadow(r, frame, page)) return false;
	return page->result == page->texture || filter_render(r, frame, page);
}

static bool draw_groups(Renderer *r, RenderFrame *frame) {
	if (!renderer_prepare_groups(r, frame)) return false;
	if (!r->groups_dirty) return true;
	for (Uint32 i = 0; i < r->page_count; i++) {
		const GroupPage *page = &r->pages[i];
		if (r->list.groups[page->first - 1].has_glass) continue; // 由 draw_mixed 绘制
		if (!renderer_begin_pass(frame, page->texture, (SDL_Rect){0, 0, page->width, page->height}, 1, (SDL_FColor){0})) return false;
		for (Uint32 k = page->first; k; k = r->list.groups[k - 1].next_in_page) {
			const RenderGroup *group = &r->list.groups[k - 1];
			enter_group(frame, group, page);
			draw_range(r, frame, group->begin, group->end);
		}
		renderer_end_pass(frame);
		if (!finish_page(r, frame, page)) return false;
	}
	return true;
}

// 与 draw_range 相同，但其中有毛玻璃。遇到时暂停，用已经画好的部分得到模糊的画面，再接着画。
static bool draw_mixed(Renderer *r, RenderFrame *frame, SDL_GPUTexture *target, SDL_GPUTexture *canvas, Uint32 begin, Uint32 end) {
	for (Uint32 i = begin; i < end;) {
		DrawCommand command = r->list.commands[i];
		const RenderGroup *group = command.kind == DRAW_GROUP ? &r->list.groups[command.first] : NULL;
		if (command.kind == DRAW_BACKDROP || (group && (group->has_glass || group->blend_mode) && group->page)) {
			RenderFrame saved = *frame;
			renderer_end_pass(frame);
			bool ok = true;
			if (group && group->has_glass) {
				const GroupPage *page = &r->pages[group->page - 1];
				ok = renderer_begin_pass(frame, page->texture, (SDL_Rect){0, 0, page->width, page->height}, 1, (SDL_FColor){0});
				if (ok) enter_group(frame, group, page);
				ok = ok && draw_mixed(r, frame, page->texture, canvas, group->begin, group->end);
				if (ok) renderer_end_pass(frame);
				ok = ok && finish_page(r, frame, page);
			}
			if (group && group->blend_mode) {
				const GlassItem *behind = &r->list.glasses[group->backdrop - 1];
				ok = ok && capture_glass(r, frame, behind, canvas, behind->texture, 1);
			}
			for (Uint32 k = 0; ok && !group && k < command.count; k++) ok = render_glass(r, frame, &r->list.glasses[command.first + k], canvas);
			*frame = saved;
			frame->pass = NULL;
			if (!ok || !renderer_continue_pass(frame, target)) return false;
		}
		if (command.kind == DRAW_GLASS) draw_glass(r, frame, &command);
		else if (command.kind != DRAW_BACKDROP) draw_batch(r, frame, command);
		i = group ? group->end : i + 1;
	}
	return true;
}

bool renderer_draw_list(Renderer *r, RenderFrame *frame) {
	bool from_list = r->views == r->list.views && r->shadows == r->list.shadows &&
		r->view_count == r->list.view_count && r->shadow_count == r->list.shadow_count;
	if (from_list && !draw_groups(r, frame)) return false;

	const SDL_FColor clear = r->window ? (SDL_FColor){0.78f, 0.84f, 0.92f, 1.0f} : (SDL_FColor){0}; // 图片没有画到的地方是透明的
	SDL_GPUTexture *canvas = renderer_get_canvas(r, frame);
	if (!canvas || !renderer_begin_pass(frame, canvas, frame->viewport, 0, clear)) return false;
	if (from_list) {
		if (!r->list.glass_count) draw_range(r, frame, 0, r->list.command_count);
		else if (!draw_mixed(r, frame, canvas, canvas, 0, r->list.command_count)) return false;
	} else {
		// 手动传入的外部数组没有树的层级信息，保留原有绘制方式。
		draw_batch(r, frame, (DrawCommand){
			.kind = DRAW_SHADOW, .count = r->shadow_count, .clip = frame->viewport
		});
		draw_batch(r, frame, (DrawCommand){
			.kind = DRAW_VIEW, .count = r->view_count, .clip = frame->viewport
		});
	}
	renderer_end_pass(frame);
	return renderer_present(r, frame);
}

// 与这一帧一起提交，下面的桌面才会和挖出的洞对齐。
static void update_window_backdrops(Renderer *r) {
	int count = (int)r->list.window_backdrop_count;
	if (!r->window || (!count && !r->desktop.used)) return;
	SystemBackdrop backdrops[MAX_WINDOW_BACKDROPS];
	for (int i = 0; i < count; i++) backdrops[i] = r->list.window_backdrops[i].system;
	system_backdrop_update(r->window, backdrops, count);
	r->desktop.used = count > 0;
}

bool renderer_draw_frame(Renderer *r) {
	RenderFrame frame;
	if (!renderer_begin_frame(r, &frame)) return false;
	if (!frame.cmd) return true;
	bool ok = renderer_draw_list(r, &frame);
	update_window_backdrops(r);
	return renderer_end_frame(r, &frame, ok);
}
