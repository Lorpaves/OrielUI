#! /bin/bash

# using cmake?
cmake -S . -B build -DCMAKE_BUILD_TYPE=Debug
cmake --build build --parallel

# ./build/app --text      # 富文本（新）
# ./build/app --animate   # 动画（新）
# ./build/app --render    # 卡片和按钮
# ./build/app --scroll    # 滚动列表
# ./build/app --input     # 输入框


# ./build/app 
#
# if ! [ -f CMakeLists.txt ]; then 
# 	echo "CMakeLists not found."
# 	exit 0
# fi
# if [ -d build/ ]; then
# 	echo "build folder exists, recreate it."
# 	rm -r build/ && mkdir build
# else
# 	echo "Create build folder."
# 	mkdir build
# fi
#
# if [ -d build ]; then
# 	echo "Runing  'cmake ..'"
# 	cd build  && cmake .. 
# fi
# cd ../
#
#
# if [ -d build ]; then
# 	echo "Start building."
# 	cmake --build build
# fi
#
# echo "Done."
#
#
