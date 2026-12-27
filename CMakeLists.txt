cmake_minimum_required(VERSION 4.5)
project(app)
find_package(SDL3 3.4 REQUIRED)
find_package(SDL3_ttf REQUIRED)
find_package(SDL3_image REQUIRED)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)


add_executable(
	app 
	tests/tests.h
	main.c
	Button.c 
	Focus.c
	TextField.c
	Label.c
	Image.c
	ImageLoader.c
	SystemImage.c
	Emoji.c
	LineBreak.c
	Bidi.c
	SystemText.c
	TextLayout.c
	View.c
	ScrollView.c
	Font.c
	FontFile.c
	utils.c
	math.c
)
target_link_libraries(app PRIVATE SDL3::SDL3 SDL3_ttf::SDL3_ttf SDL3_image::SDL3_image)
if(APPLE)
	# SystemImage.c 补充 SDL_image 不支持的格式
	target_link_libraries(app PRIVATE "-framework ImageIO" "-framework CoreGraphics" "-framework CoreFoundation")
	# SystemText.c 查找其他语言的字体
	target_link_libraries(app PRIVATE "-framework CoreText")
	# 触控板手势、屏幕节拍和键盘导航设置需要使用系统接口
	enable_language(OBJC)
	target_sources(app PRIVATE ScrollGesture.m FrameClock.m SystemFocus.m)
	set_source_files_properties(ScrollGesture.m FrameClock.m SystemFocus.m PROPERTIES COMPILE_OPTIONS -fobjc-arc)
	target_link_libraries(app PRIVATE "-framework AppKit" "-framework QuartzCore")
else()
	target_sources(app PRIVATE ScrollGesture.c FrameClock.c SystemFocus.c)
endif()

target_sources(app PRIVATE Renderer.c tests/render_demo.c)
target_compile_definitions(app PRIVATE VIEW_SHADER_PATH="${CMAKE_CURRENT_SOURCE_DIR}/shaders/view_shader_mac.metal")
