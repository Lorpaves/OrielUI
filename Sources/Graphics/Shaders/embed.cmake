# 把文本文件转换为 C 数组，让程序运行时不依赖源码目录。
# 用法：cmake -DINPUT=文件 -DOUTPUT=头文件 -DNAME=数组名称 -P embed.cmake
file(READ "${INPUT}" content HEX)
string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1," content "${content}")
string(REGEX REPLACE "(................................................................................)" "\\1\n" content "${content}")
file(WRITE "${OUTPUT}" "// 由 Sources/Graphics/Shaders/embed.cmake 生成，不要手动修改。\n#pragma once\nstatic const unsigned char ${NAME}[] = {\n${content}\n};\n")
