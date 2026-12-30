#!/bin/sh
# 把 view_shader.hlsl 编译成 Vulkan 和 D3D12 使用的二进制，写入 view_shader_spirv.h 和 view_shader_dxil.h。
# 只有修改了着色器才需要运行，平时编译项目直接使用这两个头文件。
#
# 需要 glslc（macOS：brew install shaderc，Debian：apt install glslc）和
# dxc 1.8.2505 以上（https://github.com/microsoft/DirectXShaderCompiler/releases）。
# 不在 PATH 中时用环境变量 GLSLC、DXC 指定。macOS 没有现成的 dxc，可以在 Linux 容器中运行：
# DXC="docker run --rm -v $PWD/Sources/Graphics/Shaders:/work -w /work 镜像 dxc" Sources/Graphics/Shaders/compile.sh
set -e
cd "$(dirname "$0")"
shaders="vs_view fs_view vs_view_shadow fs_view_shadow vs_text fs_text fs_image vs_group fs_group fs_present fs_glass fs_liquid fs_inner_shadow fs_blend fs_filter"
output=$(mktemp -d .compile.XXXXXX) # 放在当前目录并使用相对路径，容器里的 dxc 才能访问
trap 'rm -rf "$output"' EXIT

defines() {
	printf -- '-D%s' "$(echo "$1" | tr '[:lower:]' '[:upper:]')"
	case $1 in vs_*) printf ' -DVERTEX' ;; esac
	case $1 in fs_text | fs_image | fs_group | fs_present | fs_glass | fs_liquid | fs_blend | fs_filter) printf ' -DHAS_TEXTURE' ;; esac
}

# 参数：输出的头文件、数组名称的前缀、二进制文件的扩展名
write_header() {
	{
		echo "// 由 Sources/Graphics/Shaders/compile.sh 生成，不要手动修改。"
		echo "#pragma once"
		for name in $shaders; do
			echo "_Alignas(16) static const unsigned char $2_$name[] = {"
			od -An -v -tu1 "$output/$name.$3" | awk '{ line = ""; for (i = 1; i <= NF; i++) line = line $i ","; print line }'
			echo "};"
		done
	} > "$output/header"
	mv "$output/header" "$1"
}

for name in $shaders; do
	case $name in vs_*) stage=vertex ;; *) stage=fragment ;; esac
	${GLSLC:-glslc} -x hlsl -fshader-stage=$stage -fentry-point=main --target-env=vulkan1.0 -O $(defines $name) \
		view_shader.hlsl -o "$output/$name.spv"
done
write_header view_shader_spirv.h spirv spv

for name in $shaders; do
	case $name in vs_*) profile=vs_6_0 ;; *) profile=ps_6_0 ;; esac
	${DXC:-dxc} -T $profile -E main -O3 $(defines $name) view_shader.hlsl -Fo "$output/$name.dxil"
done
write_header view_shader_dxil.h dxil dxil
