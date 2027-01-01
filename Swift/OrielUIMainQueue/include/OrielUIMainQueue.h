#pragma once

// 让 OrielUI 的主循环执行 libdispatch 主队列中的任务，包括 Swift 的 MainActor。只供 OrielUIMainActor 使用，在主线程调用。
// macOS 的主循环本来就会执行，这时什么也不做。可以重复调用。失败时返回 false。
_Bool orielui_main_queue_start(void);
