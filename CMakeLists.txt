# 支持 macOS、Linux 和 Windows，需要 SDL3 3.4、SDL3_ttf 和 SDL3_image。
#   macOS：brew install sdl3 sdl3_ttf sdl3_image
#   Linux：另外需要 libfontconfig-dev。发行版自带的 SDL3 较旧时，从源码安装
#   Windows：下载 SDL 官方的 devel 包，用 -DCMAKE_PREFIX_PATH=路径1;路径2;路径3 指定
cmake_minimum_required(VERSION 3.24)
project(app C)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
set(CMAKE_C_STANDARD 11)

find_package(SDL3 3.4 REQUIRED)
find_package(SDL3_ttf REQUIRED)
find_package(SDL3_image REQUIRED)

# MARK: ---库---
# 每个文件夹的用途见 README.md。这里是所有平台共用的源文件。
# 需要系统接口的功能放在 Sources/Platform，在下面各平台的部分添加，三个平台都要有实现。
add_library(
	orielui STATIC
	Sources/Foundation/CallbackContext.c
	Sources/Foundation/DateMath.c
	Sources/Foundation/math.c
	Sources/Foundation/StringPool.c
	Sources/Foundation/utils.c
	Sources/Platform/FontAccess.c
	Sources/Platform/Hyphenation.c
	Sources/Platform/SystemClipboard.c
	Sources/Platform/SystemDate.c
	Sources/Platform/SystemImage.c
	Sources/Platform/WakeEvent.c
	Sources/Text/AttributedText.c
	Sources/Text/Bidi.c
	Sources/Text/Emoji.c
	Sources/Text/Font.c
	Sources/Text/FontFile.c
	Sources/Text/LineBreak.c
	Sources/Text/TextBoundary.c
	Sources/Text/TextContentStorage.c
	Sources/Text/TextHTML.c
	Sources/Text/TextImport.c
	Sources/Text/TextLayout.c
	Sources/Text/TextLayoutManager.c
	Sources/Text/TextLayoutWorker.c
	Sources/Text/TextRTF.c
	Sources/Text/TextSearch.c
	Sources/Text/TextSelection.c
	Sources/Text/TextTable.c
	Sources/Graphics/Blur.c
	Sources/Graphics/Filter.c
	Sources/Graphics/Glass.c
	Sources/Graphics/Gradient.c
	Sources/Graphics/ImageLoader.c
	Sources/Graphics/ImageSlices.c
	Sources/Graphics/Material.c
	Sources/Graphics/Path.c
	Sources/Graphics/RenderCapture.c
	Sources/Graphics/RenderFilter.c
	Sources/Graphics/RenderFrame.c
	Sources/Graphics/Renderer.c
	Sources/Graphics/SystemColor.c
	Sources/Graphics/Transform.c
	Sources/View/AccessibilityTree.c
	Sources/View/Animation.c
	Sources/View/Application.c
	Sources/View/Cursor.c
	Sources/View/EventMonitor.c
	Sources/View/Responder.c
	Sources/View/ToolTip.c
	Sources/View/TouchInput.c
	Sources/View/ImageDraw.c
	Sources/View/PathDraw.c
	Sources/View/TextDraw.c
	Sources/View/TextLayoutDraw.c
	Sources/View/View.c
	Sources/View/Dragging.c
	Sources/View/ViewCapture.c
	Sources/View/ViewDraw.c
	Sources/View/ViewEvent.c
	Sources/View/ViewLayout.c
	Sources/View/ViewState.c
	Sources/View/ViewTransform.c
	Sources/View/Window.c
	Sources/Controls/Alert.c
	Sources/Controls/AttributedLabel.c
	Sources/Controls/Box.c
	Sources/Controls/BrowserView.c
	Sources/Controls/Button.c
	Sources/Controls/ButtonMark.c
	Sources/Controls/CalendarView.c
	Sources/Controls/ClockView.c
	Sources/Controls/ColorDrag.c
	Sources/Controls/ColorFavoritesView.c
	Sources/Controls/ColorGrid.c
	Sources/Controls/ColorImageView.c
	Sources/Controls/ColorNames.c
	Sources/Controls/ColorPaletteView.c
	Sources/Controls/ColorPanel.c
	Sources/Controls/ColorPencilView.c
	Sources/Controls/ColorPicker.c
	Sources/Controls/ColorWell.c
	Sources/Controls/ColumnTableView.c
	Sources/Controls/ComboBox.c
	Sources/Controls/Control.c
	Sources/Controls/ControlDraw.c
	Sources/Controls/DatePicker.c
	Sources/Controls/Disclosure.c
	Sources/Controls/FilePanel.c
	Sources/Controls/FindBar.c
	Sources/Controls/GlassEffectView.c
	Sources/Controls/GridLayout.c
	Sources/Controls/GridView.c
	Sources/Controls/Image.c
	Sources/Controls/OutlineView.c
	Sources/Controls/PathControl.c
	Sources/Controls/Popover.c
	Sources/Controls/PopUpButton.c
	Sources/Controls/ProgressIndicator.c
	Sources/Controls/Reorder.c
	Sources/Controls/Label.c
	Sources/Controls/LevelIndicator.c
	Sources/Controls/MainMenu.c
	Sources/Controls/Menu.c
	Sources/Controls/MenuSource.c
	Sources/Controls/ScrollView.c
	Sources/Controls/SearchField.c
	Sources/Controls/SecureTextField.c
	Sources/Controls/SegmentedControl.c
	Sources/Controls/Shape.c
	Sources/Controls/Slider.c
	Sources/Controls/SplitView.c
	Sources/Controls/Stepper.c
	Sources/Controls/Switch.c
	Sources/Controls/TabView.c
	Sources/Controls/TableView.c
	Sources/Controls/TextEditing.c
	Sources/Controls/TextField.c
	Sources/Controls/TextHistory.c
	Sources/Controls/TextSpelling.c
	Sources/Controls/TextSubstitution.c
	Sources/Controls/TextView.c
	Sources/Controls/TokenField.c
	Sources/Controls/Toolbar.c
)
target_include_directories(orielui PUBLIC "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/Sources>" "$<INSTALL_INTERFACE:include/OrielUI>")
target_link_libraries(orielui PUBLIC SDL3::SDL3 SDL3_ttf::SDL3_ttf SDL3_image::SDL3_image)

if(APPLE)
	# SystemImage.c 补充 SDL_image 不支持的格式
	target_link_libraries(orielui PRIVATE "-framework ImageIO" "-framework CoreGraphics" "-framework CoreFoundation")
	# SystemText_mac.c 查找字体、分词，FontOutline_mac.c 提供苹方的字形，SystemDate_mac.c 读取日期的格式
	target_sources(orielui PRIVATE Sources/Platform/SystemDate_mac.c Sources/Platform/SystemText_mac.c Sources/Platform/FontOutline_mac.c)
	target_link_libraries(orielui PRIVATE "-framework CoreText")
	# 触控板手势、屏幕节拍和键盘导航设置需要使用系统接口
	enable_language(OBJC)
	set(objc_sources Sources/Platform/ScrollGesture.m Sources/Platform/FrameClock.m Sources/Platform/SystemAccessibility.m Sources/Platform/SystemAlert.m Sources/Platform/SystemApplication.m Sources/Platform/SystemFocus.m Sources/Platform/SystemGlass.m
		Sources/Platform/SystemBackdrop.m Sources/Platform/SystemClipboard.m Sources/Platform/SystemColorSampler.m Sources/Platform/SystemDrag.m Sources/Platform/SystemFilePanel.m Sources/Platform/SystemMenu.m
		Sources/Platform/SystemMotion.m Sources/Platform/SystemMouse.m Sources/Platform/SystemPanel.m Sources/Platform/SystemPopup.m Sources/Platform/SystemSheet.m Sources/Platform/SystemSpelling.m Sources/Platform/SystemSearch.m Sources/Platform/SystemTextCheck.m Sources/Platform/SystemTextMenu.m Sources/Platform/SystemToolbar.m Sources/Platform/SystemWindow.m Sources/Platform/TouchpadGesture.m)
	target_sources(orielui PRIVATE ${objc_sources})
	set_source_files_properties(${objc_sources} PROPERTIES COMPILE_OPTIONS -fobjc-arc)
	target_link_libraries(orielui PRIVATE "-framework AppKit" "-framework QuartzCore" "-framework Carbon" "-framework UniformTypeIdentifiers")

	# 把 Metal 着色器编进程序。Vulkan 和 D3D12 的已经生成好，见 Sources/Graphics/Shaders/compile.sh
	set(shaders "${CMAKE_CURRENT_SOURCE_DIR}/Sources/Graphics/Shaders")
	set(metal_source "${shaders}/view_shader_mac.metal")
	set(metal_header "${CMAKE_CURRENT_BINARY_DIR}/generated/view_shader_metal.h")
	add_custom_command(
		OUTPUT "${metal_header}"
		COMMAND "${CMAKE_COMMAND}" -DINPUT=${metal_source} -DOUTPUT=${metal_header} -DNAME=view_shader_metal
			-P "${shaders}/embed.cmake"
		DEPENDS "${metal_source}" "${shaders}/embed.cmake"
		VERBATIM
	)
	target_sources(orielui PRIVATE "${metal_header}")
	target_include_directories(orielui PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/generated")
else()
	target_sources(orielui PRIVATE
		Sources/Platform/ScrollGesture.c Sources/Platform/FrameClock.c Sources/Platform/SystemApplication.c Sources/Platform/SystemFocus.c
		Sources/Platform/SystemGlass.c Sources/Platform/SystemBackdrop.c Sources/Platform/SystemColorSampler.c Sources/Platform/SystemDrag.c Sources/Platform/SystemFilePanel.c Sources/Platform/SystemMotion.c Sources/Platform/SystemMouse.c Sources/Platform/SystemPanel.c Sources/Platform/SystemPopup.c Sources/Platform/SystemSheet.c Sources/Platform/SystemSpelling.c Sources/Platform/SystemSearch.c Sources/Platform/SystemTextCheck.c Sources/Platform/SystemTextMenu.c Sources/Platform/SystemToolbar.c Sources/Platform/TouchpadGesture.c Sources/Platform/SystemText_icu.c)
	if(WIN32)
		target_sources(orielui PRIVATE Sources/Platform/SystemAccessibility_windows.c Sources/Platform/SystemAlert_windows.c Sources/Platform/SystemClipboard_windows.c Sources/Platform/SystemDate_windows.c Sources/Platform/SystemSpelling_windows.c Sources/Platform/SystemText_windows.c Sources/Platform/SystemMenu_windows.c)
		target_link_libraries(orielui PRIVATE advapi32 ole32 oleaut32 uiautomationcore) # 读取主题色，检查拼写，读屏软件
	else()
		# 查找系统字体。Debian、Ubuntu：apt install libfontconfig-dev
		find_package(Fontconfig REQUIRED)
		target_sources(orielui PRIVATE Sources/Platform/SystemAccessibility_linux.c Sources/Platform/SystemAlert.c Sources/Platform/SystemDate_linux.c Sources/Platform/SystemSpelling_linux.c Sources/Platform/SystemText_linux.c Sources/Platform/SystemMenu.c)
		target_link_libraries(orielui PRIVATE Fontconfig::Fontconfig m)
	endif()
endif()

if(MSVC)
	target_compile_options(orielui PUBLIC /utf-8) # 源码和字符串都是 UTF-8
endif()

# MARK: ---安装---
# cmake --install build --prefix 路径。之后其他项目用 find_package(OrielUI) 和 target_link_libraries(应用 OrielUI::OrielUI)，Swift 用其中的 module.modulemap。
include(GNUInstallDirs)
set_target_properties(orielui PROPERTIES EXPORT_NAME OrielUI)
install(TARGETS orielui EXPORT OrielUITargets ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR})
install(DIRECTORY Sources/ DESTINATION include/OrielUI FILES_MATCHING PATTERN "*.h" PATTERN "module.modulemap" PATTERN "Shaders" EXCLUDE)
install(EXPORT OrielUITargets NAMESPACE OrielUI:: DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/OrielUI)
file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/OrielUIConfig.cmake" [[
include(CMakeFindDependencyMacro)
find_dependency(SDL3)
find_dependency(SDL3_ttf)
find_dependency(SDL3_image)
if(UNIX AND NOT APPLE)
	find_dependency(Fontconfig)
endif()
include("${CMAKE_CURRENT_LIST_DIR}/OrielUITargets.cmake")
]])
install(FILES "${CMAKE_CURRENT_BINARY_DIR}/OrielUIConfig.cmake" DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/OrielUI)

# MARK: ---演示和测试---
# 不带参数时运行全部测试，带参数时运行演示，如 ./build/app --table
add_executable(app Examples/main.c Examples/control_demo.c Examples/render_demo.c Examples/review_demo.c Examples/window_demo.c)
target_link_libraries(app PRIVATE orielui)
if(APPLE)
	# 系统按应用声明的语言显示自己的文字，如右键菜单。没有打包成 .app 时，把 Info.plist 放进程序里
	target_link_options(app PRIVATE "LINKER:-sectcreate,__TEXT,__info_plist,${CMAKE_CURRENT_SOURCE_DIR}/Examples/Info.plist")
	set_target_properties(app PROPERTIES LINK_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/Examples/Info.plist")
endif()
if(WIN32)
	# 把 SDL 的 DLL 放到程序旁边，可以直接运行
	add_custom_command(TARGET app POST_BUILD
		COMMAND "${CMAKE_COMMAND}" -E copy_if_different $<TARGET_RUNTIME_DLLS:app> $<TARGET_FILE_DIR:app>
		COMMAND_EXPAND_LISTS)
endif()
