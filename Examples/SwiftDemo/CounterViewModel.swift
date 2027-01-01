/// 计数和要显示的文字。Linux 和 Windows 上没有 Combine，不能用 @Published，改为用回调通知界面。
@MainActor final class CounterViewModel {
	// MARK: - Published
	private(set) var clicks = 0 { didSet { onChange?() } }
	private(set) var windowTitle = "你好，Swift" { didSet { onChange?() } }

	// MARK: - Public
	var onChange: (() -> Void)?
	var buttonTitle: String { clicks == 0 ? "点一下" : "点了 \(clicks) 次" }

	// MARK: - Private
	private var titleTask: Task<Void, Never>?

	deinit { titleTask?.cancel() }
}

extension CounterViewModel {
	// MARK: Public
	func click() {
		clicks += 1
		titleTask?.cancel()
		titleTask = Task { [weak self] in try? await self?.updateTitle() }
	}

	// MARK: Private
	/// 等待之后仍然在主线程。
	private func updateTitle() async throws {
		try await Task.sleep(for: .seconds(1))
		windowTitle = "一秒之前点了第 \(clicks) 次"
	}
}
