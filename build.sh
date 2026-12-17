#! /bin/bash

if ! [ -f CMakeLists.txt ]; then 
	echo "CMakeLists not found."
	exit 0
fi
if [ -d build/ ]; then
	echo "build folder exists, recreate it."
	rm -r build/ && mkdir build
else
	echo "Create build folder."
	mkdir build
fi

if [ -d build ]; then
	echo "Runing  'cmake ..'"
	cd build  && cmake .. 
fi
cd ../


if [ -d build ]; then
	echo "Start building."
	cmake --build build
fi

echo "Done."


