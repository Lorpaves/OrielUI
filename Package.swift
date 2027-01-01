// swift-tools-version: 6.0
// 让 Swift 使用 OrielUI：import OrielUI 之后就是 Sources/OrielUI.h 中的全部接口。
// 需要先安装 SDL3、SDL3_ttf 和 SDL3_image，见 README.md。源文件与 CMakeLists.txt 保持一致，增删 Platform 中的文件时两边都要改。
import PackageDescription

// 所有平台共用的，以及各个平台自己的。
var platform = ["FontAccess.c", "Hyphenation.c", "SystemClipboard.c", "SystemDate.c", "SystemImage.c", "WakeEvent.c"]
var linkerSettings: [LinkerSetting] = []
var cSettings: [CSetting] = [.headerSearchPath(".")]
var libraries: [Target.Dependency] = ["CSDL3", "CSDL3TTF", "CSDL3Image"]
var targets: [Target] = []

#if os(macOS)
platform += ["SystemDate_mac.c", "SystemText_mac.c", "FontOutline_mac.c"]
platform += [
	"ScrollGesture", "FrameClock", "SystemAccessibility", "SystemAlert", "SystemApplication", "SystemFocus", "SystemGlass", "SystemBackdrop", "SystemClipboard", "SystemColorSampler", "SystemDrag", "SystemFilePanel",
	"SystemMenu", "SystemMotion", "SystemMouse", "SystemPanel", "SystemPopup", "SystemSheet", "SystemSpelling", "SystemSearch", "SystemTextCheck", "SystemTextMenu", "SystemToolbar", "SystemWindow", "TouchpadGesture",
].map { $0 + ".m" }
linkerSettings = ["AppKit", "Carbon", "CoreFoundation", "CoreGraphics", "CoreText", "ImageIO", "QuartzCore", "UniformTypeIdentifiers"].map { .linkedFramework($0) }
#else
platform += [
	"ScrollGesture", "FrameClock", "SystemApplication", "SystemFocus", "SystemGlass", "SystemBackdrop", "SystemColorSampler", "SystemDrag", "SystemFilePanel", "SystemMotion", "SystemMouse", "SystemPanel",
	"SystemPopup", "SystemSheet", "SystemSpelling", "SystemSearch", "SystemTextCheck", "SystemTextMenu", "SystemToolbar", "TouchpadGesture", "SystemText_icu",
].map { $0 + ".c" }
#if os(Windows)
platform += ["SystemAccessibility", "SystemAlert", "SystemClipboard", "SystemDate", "SystemSpelling", "SystemText", "SystemMenu"].map { $0 + "_windows.c" }
linkerSettings = ["advapi32", "ole32", "oleaut32", "uiautomationcore"].map { .linkedLibrary($0) }
#else
platform += ["SystemAccessibility_linux.c", "SystemAlert.c", "SystemMenu.c", "SystemDate_linux.c", "SystemSpelling_linux.c", "SystemText_linux.c"]
linkerSettings = [.linkedLibrary("m")]
libraries.append("CFontconfig")
targets.append(.systemLibrary(name: "CFontconfig", path: "Swift/CFontconfig", pkgConfig: "fontconfig", providers: [.apt(["libfontconfig-dev"])]))
#endif
#endif

linkerSettings += ["SDL3", "SDL3_ttf", "SDL3_image"].map { .linkedLibrary($0) } // C 的源文件不会自动链接模块中的库

targets += [
	.systemLibrary(name: "CSDL3", path: "Swift/CSDL3", pkgConfig: "sdl3", providers: [.brew(["sdl3"])]),
	.systemLibrary(name: "CSDL3TTF", path: "Swift/CSDL3TTF", pkgConfig: "sdl3-ttf", providers: [.brew(["sdl3_ttf"])]),
	.systemLibrary(name: "CSDL3Image", path: "Swift/CSDL3Image", pkgConfig: "sdl3-image", providers: [.brew(["sdl3_image"])]),
	.target(
		name: "OrielUI", dependencies: libraries, path: "Sources",
		exclude: ["compile.sh", "embed.cmake", "view_shader.hlsl", "view_shader_mac.metal"].map { "Graphics/Shaders/" + $0 },
		sources: ["Foundation", "Text", "Graphics", "View", "Controls"] + platform.map { "Platform/" + $0 },
		publicHeadersPath: ".", cSettings: cSettings, linkerSettings: linkerSettings
	),
	.target(name: "OrielUIMainQueue", dependencies: ["OrielUI"], path: "Swift/OrielUIMainQueue"),
	.target(name: "OrielUIMainActor", dependencies: ["OrielUI", "OrielUIMainQueue"], path: "Swift/OrielUIMainActor"),
	.executableTarget(name: "SwiftDemo", dependencies: ["OrielUI", "OrielUIMainActor"], path: "Examples/SwiftDemo"),
]

let package = Package(
	name: "OrielUI",
	platforms: [.macOS(.v14)],
	products: [
		.library(name: "OrielUI", targets: ["OrielUI"]),
		.library(name: "OrielUIMainActor", targets: ["OrielUIMainActor"]),
	],
	targets: targets,
	cLanguageStandard: .c11
)
