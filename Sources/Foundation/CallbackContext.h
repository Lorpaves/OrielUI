#pragma once
#include <SDL3/SDL.h>

// 交给回调的上下文和它的释放函数，由菜单、手势等共用。调用回调之前先 retain，
// 回调中替换、清除上下文，或者销毁使用它的菜单和视图时，等到回调返回之后才释放。只在 UI 线程使用。
typedef struct CallbackContext CallbackContext;

void *callback_context_get_value(const CallbackContext *context); // context 为 NULL 时返回 NULL
CallbackContext *callback_context_retain(CallbackContext *context);
void callback_context_release(CallbackContext *context);
// 把 *slot 换成新的上下文，再释放旧的。value 和 destroy 都为 NULL 时清空。内存不足时立即释放 value，*slot 为 NULL。
void callback_context_replace(CallbackContext **slot, void *value, void (SDLCALL *destroy)(void *value));
