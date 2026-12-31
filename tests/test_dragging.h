#pragma once
#include "View/Dragging.h"
#include "test_window_backdrop.h"

// 记录收到的回调，如 "E" 进入、"U" 移动、"X" 离开、"P" 松开、"D" 结束。
typedef struct DropRecord {
	char calls[64];
	const View *view;
	DragOperation answer, allowed;
	bool accepts;
	DragTypes types;
	int items;
	char content[128];
	SDL_FPoint location;
	const View *source;
} DropRecord;

static DropRecord drop;

static void record_drop(View *view, const DraggingInfo *info, char call) {
	size_t length = SDL_strlen(drop.calls);
	if (length + 1 < sizeof drop.calls && !(call == 'U' && length && drop.calls[length - 1] == 'U')) {
		drop.calls[length] = call;
		drop.calls[length + 1] = 0;
	}
	drop.view = view;
	drop.allowed = info->source_operations;
	drop.types = info->types;
	drop.items = info->item_count;
	drop.location = dragging_info_get_location(info, view);
	drop.source = info->source;
	const DraggingItem *item = info->items;
	const char *content = !item ? "" : item->file ? item->file : item->url ? item->url : item->text;
	SDL_strlcpy(drop.content, content, sizeof drop.content);
}

static DragOperation SDLCALL drop_entered(View *view, const DraggingInfo *info) {
	record_drop(view, info, 'E');
	return drop.answer;
}

static DragOperation SDLCALL drop_updated(View *view, const DraggingInfo *info) {
	record_drop(view, info, 'U');
	return drop.answer;
}

static void SDLCALL drop_exited(View *view, const DraggingInfo *info) {
	record_drop(view, info, 'X');
}

static bool SDLCALL drop_perform(View *view, const DraggingInfo *info) {
	record_drop(view, info, 'P');
	return drop.accepts;
}

static void SDLCALL drop_ended(View *view, const DraggingInfo *info) {
	record_drop(view, info, 'D');
}

static const DraggingDestination text_destination = {
	.types = DRAG_TYPE_TEXT, .entered = drop_entered, .updated = drop_updated, .exited = drop_exited, .perform = drop_perform, .ended = drop_ended
};
static const DraggingDestination any_destination = {
	.types = DRAG_TYPE_TEXT | DRAG_TYPE_FILE | DRAG_TYPE_URL, .entered = drop_entered, .updated = drop_updated, .exited = drop_exited, .perform = drop_perform, .ended = drop_ended
};
static const ViewResponder text_responder = {.dragging_destination = &text_destination};
static const ViewResponder any_responder = {.dragging_destination = &any_destination};

static struct { const View *view; DragOperation operation; int count; } drag_ended;

static void SDLCALL source_ended(View *view, SDL_FPoint location, DragOperation operation) {
	(void)location;
	drag_ended.view = view;
	drag_ended.operation = operation;
	drag_ended.count++;
}

static DraggingItem dragged_item;
static DraggingSource drag_source;
static bool drag_begun;

static void SDLCALL begin_drag(GestureRecognizer *pan) {
	if (pan->state == GESTURE_BEGAN) drag_begun = view_begin_dragging_session(pan->view, &dragged_item, 1, &drag_source);
	else assert(false); // 开始之后不再收到
}

typedef struct DragStage {
	View root, card, box, inner;
} DragStage;

// 上面是可以拖动的 card，下面的 box 接收全部内容，其中的 inner 只接收文字。
static void drag_stage_init(DragStage *stage) {
	init_colored_box(&stage->root, 200, 200);
	init_colored_box(&stage->card, 40, 40);
	init_colored_box(&stage->box, 200, 100);
	init_colored_box(&stage->inner, 50, 50);
	stage->root.spacing = 20;
	stage->box.responder = &any_responder;
	stage->inner.responder = &text_responder;
	view_add_pan_gesture(&stage->card, begin_drag);
	view_add_subview(&stage->root, &stage->card);
	view_add_subview(&stage->root, &stage->box);
	view_add_subview(&stage->box, &stage->inner);
	view_layout(&stage->root);
	assert(stage->box.y == 60 && stage->inner.y == 60);
	SDL_zero(drop);
	SDL_zero(drag_ended);
	drop.answer = DRAG_OPERATION_MOVE;
	drop.accepts = true;
	dragged_item = (DraggingItem){.text = "你好"};
	drag_source = (DraggingSource){.within_application = DRAG_OPERATION_MOVE | DRAG_OPERATION_COPY, .ended = source_ended};
	drag_begun = false;
}

static void press_and_drag(View *root, float x, float y) {
	send_mouse(root, SDL_EVENT_MOUSE_BUTTON_DOWN, 10, 10);
	send_mouse(root, SDL_EVENT_MOUSE_MOTION, 12, 12);
	assert(!drag_begun);
	send_mouse(root, SDL_EVENT_MOUSE_MOTION, x, y);
	assert(drag_begun);
}

static void test_drag_local(void) {
	DragStage stage;
	drag_stage_init(&stage);
	View *root = &stage.root;
	// 不在按住时不能开始。
	bool begun = view_begin_dragging_session(&stage.card, &dragged_item, 1, &drag_source);
	assert(!begun);

	// 最里面的一个接收，移动后换成外面的，再离开。
	press_and_drag(root, 20, 70);
	assert(drop.view == &stage.inner && SDL_strcmp(drop.calls, "E") == 0 && drop.types == DRAG_TYPE_TEXT && drop.source == &stage.card && SDL_strcmp(drop.content, "你好") == 0);
	assert(drop.allowed == (DRAG_OPERATION_MOVE | DRAG_OPERATION_COPY) && drop.location.x == 20 && drop.location.y == 70);
	send_mouse(root, SDL_EVENT_MOUSE_MOTION, 30, 80);
	assert(SDL_strcmp(drop.calls, "EU") == 0);
	send_mouse(root, SDL_EVENT_MOUSE_MOTION, 100, 80);
	assert(drop.view == &stage.box && SDL_strcmp(drop.calls, "EUXE") == 0);
	send_mouse(root, SDL_EVENT_MOUSE_MOTION, 100, 20);
	assert(SDL_strcmp(drop.calls, "EUXEX") == 0);
	// 松开的位置没有经过移动时也会先进入。
	send_mouse(root, SDL_EVENT_MOUSE_BUTTON_UP, 100, 100);
	assert(SDL_strcmp(drop.calls, "EUXEXEUPD") == 0 && drag_ended.count == 1 && drag_ended.view == &stage.card && drag_ended.operation == DRAG_OPERATION_MOVE);
	// 之后恢复正常。
	send_mouse(root, SDL_EVENT_MOUSE_MOTION, 100, 100);
	assert(drag_ended.count == 1 && SDL_strcmp(drop.calls, "EUXEXEUPD") == 0);

	view_destroy(root);
	// 种类不相符时由外层的接收。
	drag_stage_init(&stage);
	dragged_item = (DraggingItem){.file = "/tmp/a.png"};
	press_and_drag(root, 20, 70);
	assert(drop.view == &stage.box && drop.types == DRAG_TYPE_FILE && SDL_strcmp(drop.content, "/tmp/a.png") == 0);
	send_mouse(root, SDL_EVENT_MOUSE_BUTTON_UP, 20, 70);
	assert(drag_ended.operation == DRAG_OPERATION_MOVE);

	view_destroy(root);
	// 只能是来源允许的操作。
	drag_stage_init(&stage);
	drop.answer = DRAG_OPERATION_LINK;
	press_and_drag(root, 20, 70);
	send_mouse(root, SDL_EVENT_MOUSE_BUTTON_UP, 20, 70);
	assert(SDL_strcmp(drop.calls, "EUD") == 0 && !drag_ended.count); // 先滑回去
	Uint64 next;
	view_update(root, SDL_NS_PER_SECOND, &next);
	view_update(root, SDL_NS_PER_SECOND + SDL_MS_TO_NS(200), &next);
	assert(drag_ended.count == 1 && drag_ended.operation == DRAG_OPERATION_NONE);

	view_destroy(root);
	// 接收的一方没有完成。
	drag_stage_init(&stage);
	drop.accepts = false;
	press_and_drag(root, 20, 70);
	send_mouse(root, SDL_EVENT_MOUSE_BUTTON_UP, 20, 70);
	view_update(root, SDL_NS_PER_SECOND, &next);
	view_update(root, SDL_NS_PER_SECOND + SDL_MS_TO_NS(200), &next);
	assert(SDL_strcmp(drop.calls, "EUPD") == 0 && drag_ended.operation == DRAG_OPERATION_NONE);

	view_destroy(root);
	// 按住的键限制操作。
	drag_stage_init(&stage);
#ifdef SDL_PLATFORM_APPLE
	SDL_SetModState(SDL_KMOD_LALT);
#else
	SDL_SetModState(SDL_KMOD_LCTRL);
#endif
	drop.answer = DRAG_OPERATION_MOVE | DRAG_OPERATION_COPY;
	press_and_drag(root, 20, 70);
	assert(drop.allowed == DRAG_OPERATION_COPY);
	send_mouse(root, SDL_EVENT_MOUSE_BUTTON_UP, 20, 70);
	SDL_SetModState(SDL_KMOD_NONE);
	assert(drag_ended.operation == DRAG_OPERATION_COPY);
	view_destroy(root);
	printf("PASS: %s\n", __func__);
}

// 预览图画在最上面，取消后滑回原来的位置。
static void test_drag_preview(void) {
	Renderer *r = create_offscreen(); // 没有显卡时不会生成图片的命令
	if (!r) {
		printf("SKIP: %s，没有可用的显卡\n", __func__);
		return;
	}
	DragStage stage;
	drag_stage_init(&stage);
	View *root = &stage.root;
	SDL_Surface *image = SDL_CreateSurface(20, 20, SDL_PIXELFORMAT_RGBA32);
	dragged_item.image = image;
	dragged_item.frame = (SDL_FRect){5, 6, 20, 20};
	view_prepare_draw(root, r);
	Uint32 commands = r->list.command_count;
	press_and_drag(root, 60, 30);
	SDL_DestroySurface(image); // 开始之后不再需要
	view_prepare_draw(root, r);
	assert(r->list.command_count == commands + 1 && r->list.commands[commands].kind == DRAW_IMAGE);
	const TextVertex *corner = &r->list.vertices[r->list.commands[commands].first];
	assert(corner->pos.x == 5 + 50 && corner->pos.y == 6 + 20); // 从按下的位置开始移动了多少
	bool changed = send_key(root, SDLK_ESCAPE, 0, false);
	assert(changed && !drag_ended.count);
	Uint64 next;
	view_update(root, SDL_NS_PER_SECOND, &next);
	assert(next == SDL_NS_PER_SECOND);
	view_update(root, SDL_NS_PER_SECOND + SDL_MS_TO_NS(75), &next);
	view_prepare_draw(root, r);
	corner = &r->list.vertices[r->list.commands[commands].first];
	assert(is_close(corner->pos.x, 5 + 25, 0.01f) && is_close(corner->pos.y, 6 + 10, 0.01f));
	view_update(root, SDL_NS_PER_SECOND + SDL_MS_TO_NS(160), &next);
	view_prepare_draw(root, r);
	assert(r->list.command_count == commands && drag_ended.count == 1 && drag_ended.operation == DRAG_OPERATION_NONE);
	// 松开之后不再有拖动。
	send_mouse(root, SDL_EVENT_MOUSE_BUTTON_UP, 60, 30);
	view_update(root, SDL_NS_PER_SECOND * 2, &next);
	assert(next == VIEW_UPDATE_NEVER);
	view_destroy(root);
	destroy_offscreen(r);
	printf("PASS: %s\n", __func__);
}

static View *doomed;

static bool SDLCALL perform_and_destroy(View *view, const DraggingInfo *info) {
	(void)view;
	(void)info;
	view_destroy(doomed);
	return true;
}

static DragOperation SDLCALL enter_and_destroy(View *view, const DraggingInfo *info) {
	(void)view;
	view_destroy(doomed);
	return info->source_operations;
}

// 途中销毁视图。
static void test_drag_destroy(void) {
	static const DraggingDestination performs = {.types = DRAG_TYPE_TEXT, .entered = drop_entered, .perform = perform_and_destroy, .ended = drop_ended};
	static const DraggingDestination enters = {.types = DRAG_TYPE_TEXT, .entered = enter_and_destroy, .exited = drop_exited};
	static const ViewResponder responders[] = {{.dragging_destination = &performs}, {.dragging_destination = &enters}};
	Uint64 next;
	for (int i = 0; i < 6; i++) {
		DragStage stage;
		drag_stage_init(&stage);
		View *targets[] = {&stage.inner, &stage.card, &stage.root};
		doomed = targets[i % 3];
		stage.inner.responder = &responders[i / 3];
		if (i < 3) {
			press_and_drag(&stage.root, 20, 70);
			send_mouse(&stage.root, SDL_EVENT_MOUSE_BUTTON_UP, 20, 70);
			assert(drag_ended.count == (doomed == &stage.inner));
		} else {
			send_mouse(&stage.root, SDL_EVENT_MOUSE_BUTTON_DOWN, 10, 10);
			send_mouse(&stage.root, SDL_EVENT_MOUSE_MOTION, 20, 70);
			if (doomed != &stage.root) send_mouse(&stage.root, SDL_EVENT_MOUSE_BUTTON_UP, 20, 70);
		}
		if (doomed != &stage.root) view_destroy(&stage.root);
		assert(!view_is_dragging());
	}
	// 滑回去的途中销毁。
	DragStage stage;
	drag_stage_init(&stage);
	press_and_drag(&stage.root, 100, 20);
	send_mouse(&stage.root, SDL_EVENT_MOUSE_BUTTON_UP, 100, 20);
	view_update(&stage.root, SDL_NS_PER_SECOND, &next);
	view_destroy(&stage.card);
	view_update(&stage.root, SDL_NS_PER_SECOND * 2, &next);
	assert(!drag_ended.count);
	view_destroy(&stage.root);
	printf("PASS: %s\n", __func__);
}

static void send_drop(View *root, SDL_EventType type, float x, float y, const char *data) {
	view_handle_event(root, &(SDL_Event){.drop = {.type = type, .x = x, .y = y, .data = data}});
}

// 从其他应用拖进来，使用 SDL 的事件。
static void test_drag_external(void) {
	DragStage stage;
	drag_stage_init(&stage);
	View *root = &stage.root;
	drop.answer = DRAG_OPERATION_COPY;
	send_drop(root, SDL_EVENT_DROP_BEGIN, 0, 0, NULL);
	send_drop(root, SDL_EVENT_DROP_POSITION, 20, 70, NULL);
	assert(drop.view == &stage.inner && drop.items == 0 && !drop.source && drop.types == (DRAG_TYPE_TEXT | DRAG_TYPE_FILE)); // 还不知道内容
	send_drop(root, SDL_EVENT_DROP_POSITION, 100, 20, NULL);
	assert(SDL_strcmp(drop.calls, "EX") == 0);
	send_drop(root, SDL_EVENT_DROP_COMPLETE, 100, 20, NULL); // 离开窗口
	assert(SDL_strcmp(drop.calls, "EX") == 0);

	// 两个文件，inner 不接收，换成外面的。
	send_drop(root, SDL_EVENT_DROP_BEGIN, 0, 0, NULL);
	send_drop(root, SDL_EVENT_DROP_POSITION, 20, 70, NULL);
	send_drop(root, SDL_EVENT_DROP_FILE, 20, 70, "/a/1.txt");
	send_drop(root, SDL_EVENT_DROP_FILE, 20, 70, "/a/2.txt");
	assert(drop.view == &stage.inner);
	send_drop(root, SDL_EVENT_DROP_COMPLETE, 20, 70, NULL);
	assert(SDL_strcmp(drop.calls, "EXEXEPD") == 0 && drop.view == &stage.box && drop.items == 2 && drop.types == DRAG_TYPE_FILE && SDL_strcmp(drop.content, "/a/1.txt") == 0);

	// 分成几行的文字合并成一项。
	SDL_zero(drop.calls);
	send_drop(root, SDL_EVENT_DROP_POSITION, 20, 70, NULL);
	send_drop(root, SDL_EVENT_DROP_TEXT, 20, 70, "第一行");
	send_drop(root, SDL_EVENT_DROP_TEXT, 20, 70, "第二行");
	send_drop(root, SDL_EVENT_DROP_COMPLETE, 20, 70, NULL);
	assert(drop.view == &stage.inner && drop.items == 1 && SDL_strcmp(drop.content, "第一行\n第二行") == 0);
	view_destroy(root);
	printf("PASS: %s\n", __func__);
}

// 停在边缘时自动滚动。数值与 NSClipView 的 _autoscrollForDraggingInfo:timeDelta: 的结果相同。
static void test_drag_autoscroll(void) {
	ScrollView scroll;
	View tall;
	scroll_view_init(&scroll);
	View *root = &scroll.base;
	root->sizing_rule_horizontal = root->sizing_rule_vertical = SIZING_RULE_FIXED;
	root->width = 300;
	root->height = 400;
	init_box(&tall, 300, 5000);
	view_add_subview(root, &tall);
	view_layout(root);
	const struct { float distance; double held; float moved; } known[] = {{4, 0, 8}, {4, 1, 15}, {8, 0, 6}, {8, 1, 11.25f}, {12, 1, 7.5f}, {16, 0, 2}, {16, 1, 2}, {20, 0, 0}, {30, 1, 0}};
	for (size_t i = 0; i < SDL_arraysize(known); i++) {
		scroll_view_scroll_to(&scroll, 0, 1000);
		double held = known[i].held;
		bool scrolled = root->responder->autoscroll(root, (SDL_FPoint){150, 400 - known[i].distance}, &held, 1);
		assert(scrolled == (known[i].moved > 0) && is_close(scroll_view_get_offset(&scroll).y, 1000 + known[i].moved, 0.01f));
		scroll_view_scroll_to(&scroll, 0, 1000);
		held = known[i].held;
		root->responder->autoscroll(root, (SDL_FPoint){150, known[i].distance}, &held, 1);
		assert(is_close(scroll_view_get_offset(&scroll).y, 1000 - known[i].moved, 0.01f));
	}
	// 已经到头时不再滚动。
	scroll_view_scroll_to(&scroll, 0, 0);
	double held = 0;
	bool scrolled = root->responder->autoscroll(root, (SDL_FPoint){150, 4}, &held, 1);
	assert(!scrolled);

	// 停留 0.4 秒后才开始，途中保持在同一个位置。
	SDL_zero(drop);
	drop.answer = DRAG_OPERATION_COPY;
	tall.responder = &any_responder;
	send_drop(root, SDL_EVENT_DROP_POSITION, 150, 396, NULL);
	Uint64 next, start = SDL_NS_PER_SECOND;
	view_update(root, start, &next);
	view_update(root, start + SDL_MS_TO_NS(390), &next);
	assert(scroll_view_get_offset(&scroll).y == 0);
	for (int i = 40; i < 140; i++) view_update(root, start + SDL_MS_TO_NS((Uint64)i * 10), &next);
	float moved = scroll_view_get_offset(&scroll).y; // 1 秒，每 0.05 秒 8 到 15
	assert(moved > 20 * 8 && moved < 20 * 15 && drop.location.y > 390 + moved);
	send_drop(root, SDL_EVENT_DROP_POSITION, 150, 200, NULL);
	view_update(root, start + SDL_NS_PER_SECOND * 2, &next);
	view_update(root, start + SDL_NS_PER_SECOND * 3, &next);
	assert(scroll_view_get_offset(&scroll).y == moved);
	send_drop(root, SDL_EVENT_DROP_COMPLETE, 0, 0, NULL);
	view_destroy(root);
	printf("PASS: %s\n", __func__);
}
