// 用 Swift 写的最小的应用：swift run SwiftDemo
import OrielUI
import OrielUIMainActor

@main @MainActor enum SwiftDemo {
	private static var counter: CounterWindow?

	static func main() {
		MainActorExecutor.install()
		var delegate = ApplicationDelegate()
		delegate.did_finish_launching = { _ in MainActor.assumeIsolated { SwiftDemo.launch() } }
		delegate.should_terminate_after_last_window_closed = { _ in true }
		_ = application_run(&delegate)
	}

	private static func launch() {
		counter = CounterWindow(viewModel: CounterViewModel())
		counter?.show()
		if CommandLine.arguments.contains("--check") { check() }
	}

	/// 自动点一下，打印结果再退出，用来检查能不能正常运行。
	private static func check() {
		Task {
			counter?.performClick()
			try? await Task.sleep(for: .seconds(1.5))
			print(counter?.title ?? "没有窗口")
			application_terminate(nil)
		}
	}
}
