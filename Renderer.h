#pragma once
#include <SDL3/SDL_gpu.h>
#include <SDL3/SDL_video.h>
#include <SDL3_ttf/SDL_ttf.h>

// 与 view_shader_mac.metal 中的 ViewIn、ViewShadowIn 一一对应。
typedef struct {
	_Alignas(16) float rect[4];
	float color[4];
	float corner_radius[4];
	float border_color[4];
	float z, border_width, opacity, _pad;
} ViewInstance;

typedef struct {
	_Alignas(16) float rect[4];
	float blur_radius;
	_Alignas(8) float offset[2];
	float color[4];
	float opacity, z;
	_Alignas(16) float corner_radius[4];
	float _pad;
} ShadowInstance;

typedef struct {
	_Alignas(16) SDL_FPoint pos;
	SDL_FPoint uv;
	SDL_FColor color;
} TextVertex;

typedef enum { DRAW_VIEW, DRAW_SHADOW, DRAW_TEXT } DrawKind;

typedef struct {
	DrawKind kind;
	Uint32 first; // 视图、阴影用实例下标，文字用顶点下标
	Uint32 count;
	SDL_GPUTexture *atlas; // 由 SDL_ttf 持有
	SDL_Rect clip;         // 文字内容区，单位为物理像素
} DrawCommand;

// 由 Renderer 持有并复用。实例按类型存储，命令保留树的绘制顺序。
typedef struct {
	ViewInstance *views;
	ShadowInstance *shadows;
	TextVertex *vertices;
	TTF_Text **lines; // 保持图集引用，直到下一次构建
	Uint32 vertex_count, vertex_capacity;
	Uint32 line_count, line_capacity;
	DrawCommand *commands;
	Uint32 view_count, shadow_count, command_count;
	Uint32 view_capacity, shadow_capacity, command_capacity;
} RenderList;

typedef struct Renderer {
	SDL_GPUDevice *device;
	SDL_Window *window;

	// 渲染管线
	SDL_GPUGraphicsPipeline *view_pipline;
	SDL_GPUGraphicsPipeline *shadow_pipline;
	SDL_GPUGraphicsPipeline *text_pipeline;
	SDL_GPUSampler *text_sampler;
	TTF_TextEngine *text_engine;
	struct RenderFont *fonts;

	// GPU实例数据
	SDL_GPUBuffer *view_buffer;
	SDL_GPUBuffer *shadow_buffer;
	SDL_GPUBuffer *text_buffer;

	// CPU到GPU的数据传输
	SDL_GPUTransferBuffer *transfer_buffer;

	RenderList list;

	// 当前提交的数据，默认取自 list，也可以借用外部实例数组。
	const ViewInstance *views;
	const ShadowInstance *shadows;

	Uint32 view_count;
	Uint32 shadow_count;

	// Buffer容量
	Uint32 view_capacity;
	Uint32 shadow_capacity;
	Uint32 text_capacity;

	// 脏标记
	bool view_dirty;
	bool shadow_dirty;
	bool text_dirty;
} Renderer;

Renderer *renderer_create(void);
bool renderer_init(Renderer *renderer, SDL_Window *window);
void renderer_deinit(Renderer *renderer);
void renderer_destory(Renderer *renderer);

// 资源与命令列表管理。Renderer 不依赖 View 或任何控件类型。
void renderer_reset_list(Renderer *renderer);
void renderer_finish_list(Renderer *renderer, bool success);
void *render_list_reserve(void *array, Uint32 required, Uint32 *capacity, size_t stride);
bool render_list_append(RenderList *list, DrawCommand command);
TTF_Font *renderer_get_font(Renderer *renderer, TTF_Font *source, float scale);

typedef struct RenderFrame {
	SDL_GPUCommandBuffer *cmd;
	SDL_GPURenderPass *pass;
	int width, height; // 逻辑尺寸
	SDL_Rect viewport; // 物理像素
} RenderFrame;

// 成功但 pass 为空表示本帧没有可用的窗口纹理，直接跳过。
bool renderer_begin_frame(Renderer *renderer, RenderFrame *frame);
bool renderer_end_frame(Renderer *renderer, RenderFrame *frame);
