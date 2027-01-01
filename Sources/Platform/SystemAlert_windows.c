#include "SystemAlert.h"
#include "Foundation/utils.h"
#define WIN32_LEAN_AND_MEAN
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00
#endif
#include <windows.h>
#include <commctrl.h>

// 任务对话框只在新版的 comctl32 中，需要清单文件。应用可能没有，借用 shell32.dll 中的一份。
enum { SHELL_MANIFEST = 124, FIRST_BUTTON = 1000, TICK_TIMER = 1, TICK_INTERVAL = 16 };
typedef HRESULT (WINAPI *TaskDialogProc)(const TASKDIALOGCONFIG *config, int *button, int *radio, BOOL *verified);

typedef struct Running {
	const SystemAlert *alert;
	HWND window;
	int first; // 第一个按钮的编号
	bool closed; // 由应用关闭
	struct Running *outer;
} Running;
static Running *running; // 可以一个接着一个打开

static wchar_t *create_wide(const char *text) {
	const int count = text ? MultiByteToWideChar(CP_UTF8, 0, text, -1, NULL, 0) : 0;
	wchar_t *wide = count > 0 ? SDL_malloc((size_t)count * sizeof *wide) : NULL;
	if (wide) MultiByteToWideChar(CP_UTF8, 0, text, -1, wide, count);
	return wide;
}

static HANDLE create_context(void) {
	wchar_t folder[MAX_PATH];
	const UINT length = GetSystemDirectoryW(folder, MAX_PATH);
	if (!length || length >= MAX_PATH) return INVALID_HANDLE_VALUE;
	const ACTCTXW info = {
		.cbSize = sizeof info, .dwFlags = ACTCTX_FLAG_RESOURCE_NAME_VALID | ACTCTX_FLAG_ASSEMBLY_DIRECTORY_VALID,
		.lpSource = L"shell32.dll", .lpAssemblyDirectory = folder, .lpResourceName = MAKEINTRESOURCEW(SHELL_MANIFEST)
	};
	return CreateActCtxW(&info);
}

static void CALLBACK tick(HWND window, UINT message, UINT_PTR timer, DWORD time) {
	(void)window;
	(void)message;
	(void)timer;
	(void)time;
	if (running && running->alert->tick) running->alert->tick();
}

static HRESULT CALLBACK handle(HWND window, UINT notification, WPARAM wparam, LPARAM lparam, LONG_PTR data) {
	(void)wparam;
	(void)lparam;
	Running *dialog = (Running *)data;
	if (notification == TDN_CREATED) {
		dialog->window = window;
		SetTimer(window, TICK_TIMER, TICK_INTERVAL, tick);
	} else if (notification == TDN_DESTROYED) {
		KillTimer(window, TICK_TIMER);
		dialog->window = NULL;
	}
	return S_OK;
}

static bool run(TaskDialogProc show, SDL_Window *parent, const SystemAlert *alert) {
	TASKDIALOG_BUTTON *buttons = SDL_calloc((size_t)SDL_max(alert->button_count, 1), sizeof *buttons);
	wchar_t *title = create_wide(alert->title), *message = create_wide(alert->message);
	wchar_t *suppression = create_wide(alert->suppression && !*alert->suppression ? prefers_chinese() ? "不再询问" : "Don't ask again" : alert->suppression);
	wchar_t *caption = create_wide(parent ? SDL_GetWindowTitle(parent) : "");
	bool ok = buttons && title, cancels = false;
	for (int i = 0; ok && i < alert->button_count; i++) {
		buttons[i].nButtonID = alert->buttons[i].is_cancel && !cancels ? IDCANCEL : FIRST_BUTTON + i; // 按 Esc 等于 IDCANCEL
		cancels |= alert->buttons[i].is_cancel;
		buttons[i].pszButtonText = create_wide(alert->buttons[i].title);
		ok = buttons[i].pszButtonText;
	}
	Running dialog = {.alert = alert, .outer = running};
	TASKDIALOGCONFIG config = {
		.cbSize = sizeof config, .dwFlags = TDF_POSITION_RELATIVE_TO_WINDOW | TDF_SIZE_TO_CONTENT, .pszWindowTitle = caption, .pszMainInstruction = title, .pszContent = message,
		.cButtons = (UINT)alert->button_count, .pButtons = buttons, .pszVerificationText = suppression, .pfCallback = handle, .lpCallbackData = (LONG_PTR)&dialog,
		.hwndParent = parent ? SDL_GetPointerProperty(SDL_GetWindowProperties(parent), SDL_PROP_WINDOW_WIN32_HWND_POINTER, NULL) : NULL
	};
	if (cancels || alert->button_count == 1) config.dwFlags |= TDF_ALLOW_DIALOG_CANCELLATION;
	config.pszMainIcon = alert->style == SYSTEM_ALERT_CRITICAL ? TD_ERROR_ICON : alert->style == SYSTEM_ALERT_INFORMATIONAL ? TD_INFORMATION_ICON : TD_WARNING_ICON;
	if (ok) config.nDefaultButton = dialog.first = buttons[0].nButtonID;
	// 会造成损失的不作为默认按钮，与 macOS 相同。
	for (int i = 0; ok && i < alert->button_count && alert->buttons[0].is_destructive; i++) if (!alert->buttons[i].is_destructive) {
		config.nDefaultButton = buttons[i].nButtonID;
		break;
	}
	int pressed = 0, index = -1;
	BOOL verified = FALSE;
	if (ok) {
		running = &dialog;
		ok = SUCCEEDED(show(&config, &pressed, NULL, &verified));
		running = dialog.outer;
	}
	for (int i = 0; ok && !dialog.closed && i < alert->button_count; i++) if (buttons[i].nButtonID == pressed) index = i;
	for (int i = 0; buttons && i < alert->button_count; i++) SDL_free((void *)buttons[i].pszButtonText);
	SDL_free(buttons);
	SDL_free(title);
	SDL_free(message);
	SDL_free(suppression);
	SDL_free(caption);
	if (ok) alert->completion(alert->context, index, verified);
	return ok;
}

bool system_alert_show(SDL_Window *parent, const SystemAlert *alert) {
	const char *driver = SDL_GetCurrentVideoDriver();
	if (!driver || SDL_strcmp(driver, "windows") != 0) return false;
	const HANDLE context = create_context();
	ULONG_PTR cookie = 0;
	const bool active = context != INVALID_HANDLE_VALUE && ActivateActCtx(context, &cookie);
	const HMODULE library = active ? LoadLibraryW(L"comctl32.dll") : NULL;
	const TaskDialogProc show = library ? (TaskDialogProc)(void (*)(void))GetProcAddress(library, "TaskDialogIndirect") : NULL;
	const bool ok = show && run(show, parent, alert);
	if (library) FreeLibrary(library);
	if (active) DeactivateActCtx(0, cookie);
	if (context != INVALID_HANDLE_VALUE) ReleaseActCtx(context);
	return ok;
}

void system_alert_close(const void *context) {
	for (Running *dialog = running; dialog; dialog = dialog->outer) {
		if (dialog->alert->context != context || !dialog->window) continue;
		dialog->closed = true;
		SendMessageW(dialog->window, TDM_CLICK_BUTTON, (WPARAM)dialog->first, 0); // 没有“取消”的不能直接关闭
	}
}
