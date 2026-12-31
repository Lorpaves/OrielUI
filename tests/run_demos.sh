#!/usr/bin/env bash
# 依次运行每个演示，确认能正常显示、不会中途退出，并保存屏幕截图。
# 用法：tests/run_demos.sh 程序 截图目录
# 三个平台都可以用，Windows 上在 Git Bash 中运行。
app=$1
output=$2
mkdir -p "$output"
failed=0

take_screenshot() {
	case $(uname -s) in
		Darwin) screencapture -x "$1" ;;
		Linux) import -window root "$1" ;;
		*) powershell -NoProfile -Command '
			Add-Type -AssemblyName System.Windows.Forms, System.Drawing
			$screen = [System.Windows.Forms.SystemInformation]::VirtualScreen
			$image = New-Object System.Drawing.Bitmap $screen.Width, $screen.Height
			$graphics = [System.Drawing.Graphics]::FromImage($image)
			$graphics.CopyFromScreen($screen.Location, [System.Drawing.Point]::Empty, $screen.Size)
			$image.Save("'"$(cygpath -m "$PWD/$1")"'")' ;;
	esac
}

for demo in render scroll table shape effect glass review controls input text animate; do
	"$app" --$demo > "$output/$demo.log" 2>&1 &
	pid=$!
	sleep 6
	if kill -0 $pid 2> /dev/null; then
		take_screenshot "$output/$demo.png" || echo "::warning::$demo 截图失败"
		kill $pid
		wait $pid 2> /dev/null
		echo "$demo 正常"
	else
		wait $pid
		echo "::error::$demo 中途退出，代码 $?"
		cat "$output/$demo.log"
		failed=1
	fi
done
exit $failed
