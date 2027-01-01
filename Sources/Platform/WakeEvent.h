#pragma once
#include <SDL3/SDL.h>

// 用来唤醒主循环的事件，没有内容，收到时忽略。可以在任何线程调用。
Uint32 wake_event_get_type(void);
void wake_event_push(void);
