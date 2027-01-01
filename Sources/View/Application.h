#pragma once
#include "Window.h"

// 主循环和应用的状态，用法与 NSApplication 相同：
//
//	static void SDLCALL launch(void *context) {
//		(void)context;
//		Window *window = window_create("OrielUI", 480, 300, WINDOW_STYLE_TITLED | WINDOW_STYLE_RESIZABLE);
//		view_add_subview(window->content_view, &button.base);
//		window_make_key_and_order_front(window);
//	}
//
//	int main(int argc, char **argv) {
//		static const ApplicationDelegate delegate = {.did_finish_launching = launch};
//		return application_run(&delegate);
//	}
//
// 菜单见 Controls/MainMenu.h，退出用其中的 application_terminate。

// 都可以省略。
typedef struct ApplicationDelegate {
	void *context; // 借用至 application_run 返回，传给每个方法，无需全局变量
	void (SDLCALL *did_finish_launching)(void *context);  // 在这里打开窗口、设置主菜单
	bool (SDLCALL *should_terminate)(void *context);      // 选择“退出”时，返回 false 则不退出，如还有没有保存的内容
	void (SDLCALL *will_terminate)(void *context);        // 窗口还没有关闭
	// 关闭最后一个窗口之后是否退出。没有设置时按系统的习惯，macOS 为 false，仍然可以从菜单中新建窗口，其他系统为 true。
	bool (SDLCALL *should_terminate_after_last_window_closed)(void *context);
	void (SDLCALL *did_become_active)(void *context);     // 应用的某个窗口开始接收键盘，以及全部不再接收
	void (SDLCALL *did_resign_active)(void *context);
	// 点击程序坞中的图标，或者再次打开应用，只有 macOS 有。返回 true 时由系统处理，即恢复最小化的窗口。
	// 没有打开的窗口时，一般在这里新建一个。
	bool (SDLCALL *should_handle_reopen)(bool has_visible_windows, void *context);
	void (SDLCALL *open_file)(const char *path, void *context); // 从访达等地方用这个应用打开文件，每个文件调用一次
	// 在交给窗口之前处理 SDL 的事件，如应用自己的 SDL_EVENT_USER。返回 true 时不再处理。
	bool (SDLCALL *handle_event)(const SDL_Event *event, void *context);
} ApplicationDelegate;

// 初始化 SDL 和字体，调用 did_finish_launching，然后处理事件、更新和绘制全部窗口，直到退出。
// 返回之前关闭并销毁全部窗口。返回值用作 main 的返回值，delegate 为借用。
int application_run(const ApplicationDelegate *delegate);

// 在主线程执行 method(context)，与 performSelectorOnMainThread:withObject:waitUntilDone: 的 wait 为 false 时相同。
// 可以在任何线程调用，其他线程得到结果之后用它更新界面，视图和窗口只能在主线程使用：
//
//	application_perform_on_main_thread(show_result, result, free);
//
// 回到主循环之后按调用的顺序执行，在主线程中调用时也一样，所以里面可以增删视图。打开系统的菜单时等到它关闭。
// 每次调用都转交一份 context，执行之后，以及退出时还没有执行的，都会在主线程调用 destroy_context。
// 内存不足时返回 false，这时立即调用 destroy_context。
bool application_perform_on_main_thread(void (SDLCALL *method)(void *context), void *context, void (SDLCALL *destroy_context)(void *context));

Window *application_get_key_window(void); // 正在接收键盘的窗口，没有激活时为 NULL。全部窗口见 window_get_first
bool application_is_active(void);

// MARK: ---自己写主循环---
// 主循环由自己编写，但是另外的窗口使用 window_create 创建时，在主循环中调用这两个，方法与 view_handle_event 和 view_update 相同：
//
//	while (SDL_PollEvent(&event)) {
//		if (application_send_event(&event)) continue;
//		dirty |= view_handle_event(&root, &event);
//	}
//	dirty |= view_update(&root, now, &next);
//	application_update_windows(now, &next);
//
// 返回 true 时事件属于 window_create 创建的窗口，不需要再处理。
bool application_send_event(const SDL_Event *event);
// 更新和绘制 window_create 创建的全部窗口，并销毁已经关闭的。需要更早更新时减小 next。
void application_update_windows(Uint64 now, Uint64 *next);
