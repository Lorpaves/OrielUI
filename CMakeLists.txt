cmake_minimum_required(VERSION 4.5)
project(app)
find_package(SDL3 3.4 REQUIRED) # Image 使用 3.4 新增的 SDL_LoadSurface
find_package(SDL3_ttf REQUIRED)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)


add_executable(
	app 
	tests/tests.h
	main.c
	Button.c 
	Label.c
	Image.c
	View.c
	Font.c
	utils.c
	math.c
)
target_link_libraries(app PRIVATE SDL3::SDL3 SDL3_ttf::SDL3_ttf)

target_sources(app PRIVATE Renderer.c tests/render_demo.c)
target_compile_definitions(app PRIVATE VIEW_SHADER_PATH="${CMAKE_CURRENT_SOURCE_DIR}/shaders/view_shader_mac.metal")
