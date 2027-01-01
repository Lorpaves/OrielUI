import OrielUI

/// 一个窗口和一个按钮，只显示 viewModel 的内容，把点击转交给它。
@MainActor final class CounterWindow {
	private let viewModel: CounterViewModel
	private let window: UnsafeMutablePointer<Window>
	private let button: UnsafeMutablePointer<Button>

	init?(viewModel: CounterViewModel) {
		guard let window = window_create(viewModel.windowTitle, 320, 160, WindowStyle(WINDOW_STYLE_TITLED | WINDOW_STYLE_RESIZABLE)),
			let button = button_create(viewModel.buttonTitle), let content = window_get_content_view(window) else { return nil }
		self.viewModel = viewModel
		self.window = window
		self.button = button
		view_set_padding(content, EdgeInset(top: 20, bottom: 20, left: 20, right: 20))
		view_add_subview(content, button_as_view(button))
		view_release(button_as_view(button)) // 由窗口持有
		// 按钮多持有一份 viewModel，销毁时归还。
		button_set_action(button, { _, context in
			guard let context else { return }
			MainActor.assumeIsolated { Unmanaged<CounterViewModel>.fromOpaque(context).takeUnretainedValue().click() }
		}, Unmanaged.passRetained(viewModel).toOpaque(), { Unmanaged<CounterViewModel>.fromOpaque($0!).release() })
		viewModel.onChange = { [weak self] in self?.render() }
	}

	func show() { window_make_key_and_order_front(window) }
	func performClick() { button_perform_click(button) }
	var title: String { String(cString: button_get_title(button)) + " / " + String(cString: SDL_GetWindowTitle(window.pointee.handle)) }

	private func render() {
		button_set_title(button, viewModel.buttonTitle)
		window_set_title(window, viewModel.windowTitle)
	}
}
