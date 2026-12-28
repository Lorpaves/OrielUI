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

# 所有平台共用的源文件。需要系统接口的功能放在下面各平台的部分，三个平台都要有实现。
add_executable(
	app 
	tests/tests.h
	main.c
	# example.c
	tests/render_demo.c
	Button.c 
	Focus.c
	TextField.c
	Label.c
	AttributedText.c
	Animation.c
	Image.c
	ImageLoader.c
	SystemImage.c
	Emoji.c
	LineBreak.c
	Bidi.c
	TextLayout.c
	View.c
	ScrollView.c
	Renderer.c
	Font.c
	FontFile.c
	utils.c
	math.c
)
target_link_libraries(app PRIVATE SDL3::SDL3 SDL3_ttf::SDL3_ttf SDL3_image::SDL3_image)

if(APPLE)
	# SystemImage.c 补充 SDL_image 不支持的格式
	target_link_libraries(app PRIVATE "-framework ImageIO" "-framework CoreGraphics" "-framework CoreFoundation")
	# SystemText_mac.c 查找字体、分词
	target_sources(app PRIVATE SystemText_mac.c)
	target_link_libraries(app PRIVATE "-framework CoreText")
	# 触控板手势、屏幕节拍和键盘导航设置需要使用系统接口
	enable_language(OBJC)
	target_sources(app PRIVATE ScrollGesture.m FrameClock.m SystemFocus.m)
	set_source_files_properties(ScrollGesture.m FrameClock.m SystemFocus.m PROPERTIES COMPILE_OPTIONS -fobjc-arc)
	target_link_libraries(app PRIVATE "-framework AppKit" "-framework QuartzCore")

	# 把 Metal 着色器编进程序。Vulkan 和 D3D12 的已经生成好，见 shaders/compile.sh
	set(metal_source "${CMAKE_CURRENT_SOURCE_DIR}/shaders/view_shader_mac.metal")
	set(metal_header "${CMAKE_CURRENT_BINARY_DIR}/generated/view_shader_metal.h")
	add_custom_command(
		OUTPUT "${metal_header}"
		COMMAND "${CMAKE_COMMAND}" -DINPUT=${metal_source} -DOUTPUT=${metal_header} -DNAME=view_shader_metal
			-P "${CMAKE_CURRENT_SOURCE_DIR}/shaders/embed.cmake"
		DEPENDS "${metal_source}" shaders/embed.cmake
		VERBATIM
	)
	target_sources(app PRIVATE "${metal_header}")
	target_include_directories(app PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/generated")
else()
	target_sources(app PRIVATE ScrollGesture.c FrameClock.c SystemFocus.c SystemText_icu.c)
	if(WIN32)
		target_sources(app PRIVATE SystemText_windows.c)
		target_link_libraries(app PRIVATE advapi32) # 读取主题色
		# 把 SDL 的 DLL 放到程序旁边，可以直接运行
		add_custom_command(TARGET app POST_BUILD
			COMMAND "${CMAKE_COMMAND}" -E copy_if_different $<TARGET_RUNTIME_DLLS:app> $<TARGET_FILE_DIR:app>
			COMMAND_EXPAND_LISTS)
	else()
		# 查找系统字体。Debian、Ubuntu：apt install libfontconfig-dev
		find_package(Fontconfig REQUIRED)
		target_sources(app PRIVATE SystemText_linux.c)
		target_link_libraries(app PRIVATE Fontconfig::Fontconfig m)
	endif()
endif()

if(MSVC)
	target_compile_options(app PRIVATE /utf-8) # 源码和字符串都是 UTF-8
endif()
