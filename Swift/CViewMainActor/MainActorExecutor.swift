import CView
import CViewMainQueue
import Dispatch

/// 让 `MainActor` 的任务在 CView 的主循环中执行，三个平台的写法相同。
///
/// 在主线程调用 `application_run` 之前调用一次：
///
/// ```swift
/// MainActorExecutor.install()
/// application_run(&delegate)
/// ```
public enum MainActorExecutor {
	/// 失败时返回 `false`，如内存不足。
	@discardableResult public static func install() -> Bool { cview_main_queue_start() }
}
