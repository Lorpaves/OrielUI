#include "Renderer.h"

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
	float _pad[2];
} FrameUniform;
_Static_assert(sizeof(FrameUniform) == 48, "FrameUniform layout");

static void draw_batch(Renderer *r, const RenderFrame *frame, DrawCommand batch) {
	SDL_GPUCommandBuffer *cmd = frame->cmd;
	SDL_GPURenderPass *pass = frame->pass;
	const RenderGroup *group = batch.kind == DRAW_GROUP ? &r->list.groups[batch.first] : NULL;
	if (!batch.count) return;

	// 裁剪矩形使用窗口坐标，换算到当前渲染目标。
	SDL_Rect clip;
	if (!SDL_GetRectIntersection(&batch.clip, &frame->region, &clip)) return;
	if (group && !group->texture) return;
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
		.content_headroom = batch.headroom, .display_headroom = r->headroom
	};
	if (group) {
		uniform.opacity = group->opacity;
		uniform.group_origin[0] = (float)group->region.x;
		uniform.group_origin[1] = (float)group->region.y;
	}
	SDL_PushGPUFragmentUniformData(cmd, 0, &uniform, sizeof uniform);

	SDL_GPUBuffer *buffer = r->text_buffer;
	SDL_GPUTextureSamplerBinding texture = {batch.texture, r->text_sampler};
	Uint32 vertices = batch.count, instances = 1;
	if (batch.kind == DRAW_VIEW || batch.kind == DRAW_VIEW_ADD || batch.kind == DRAW_SHADOW) {
		// 每个批次的 instance_id 从 0 开始，Metal 通过 first_instance 定位到对应数组。
		buffer = batch.kind == DRAW_SHADOW ? r->shadow_buffer : r->view_buffer;
		vertices = 6;
		instances = batch.count;
	} else if (batch.kind == DRAW_IMAGE || batch.kind == DRAW_IMAGE_ADD) {
		texture.sampler = r->image_sampler;
	} else if (group) {
		texture.texture = group->texture;
		vertices = group->transformed ? 6 : 3;
	}
	DrawKind kind = batch.kind;
	if (group && group->transformed) {
		kind = DRAW_IMAGE; // 旋转和缩放后需要过滤，与普通图片相同
		texture.sampler = r->image_sampler;
	}
	SDL_BindGPUGraphicsPipeline(pass, r->pipelines[r->deep_color][kind]);
	SDL_BindGPUVertexStorageBuffers(pass, 0, &buffer, 1);
	SDL_BindGPUFragmentStorageBuffers(pass, 0, (SDL_GPUBuffer *[]){r->clip_buffer, r->gradient_buffer}, 2);
	if (texture.texture) SDL_BindGPUFragmentSamplers(pass, 0, &texture, 1);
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

static bool draw_groups(Renderer *r, RenderFrame *frame) {
	if (!renderer_prepare_groups(r, frame)) return false;
	if (!r->groups_dirty) return true;
	// 内层组的下标总是大于外层，倒序绘制可以保证内层先完成。
	for (Uint32 i = r->list.group_count; i-- > 0;) {
		const RenderGroup *group = &r->list.groups[i];
		if (!group->texture) continue;
		if (!renderer_begin_pass(frame, group->texture, group->region, group->scale, (SDL_FColor){0})) return false;
		draw_range(r, frame, group->begin, group->end);
		renderer_end_pass(frame);
	}
	return true;
}

static bool draw_frame(Renderer *r, RenderFrame *frame) {
	bool from_list = r->views == r->list.views && r->shadows == r->list.shadows &&
		r->view_count == r->list.view_count && r->shadow_count == r->list.shadow_count;
	if (from_list && !draw_groups(r, frame)) return false;

	const SDL_FColor clear = {0.78f, 0.84f, 0.92f, 1.0f};
	SDL_GPUTexture *canvas = renderer_get_canvas(r, frame);
	if (!canvas || !renderer_begin_pass(frame, canvas, frame->viewport, 0, clear)) return false;
	if (from_list) {
		draw_range(r, frame, 0, r->list.command_count);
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

bool renderer_draw_frame(Renderer *r) {
	RenderFrame frame;
	if (!renderer_begin_frame(r, &frame)) return false;
	if (!frame.cmd) return true;
	bool ok = draw_frame(r, &frame);
	return renderer_end_frame(r, &frame, ok);
}
