#!/bin/bash
# 把某个测试源文件编成可执行文件，复用 tatoterm 构建目录里的编译/链接参数。
#
# 不重新写一份编译参数：直接读 CMake 生成的 flags.make（defines/includes/flags）
# 与 link.txt（对象与库列表），把 main.cpp.o 换成测试自己的 main——这样链接的是
# **同一份**目标代码，不存在"测试里编的是另一份源码"这种假通过。
#
# **这是通用脚本**（不专属于某一套测试）：tools/assist-tests/ 与 tools/unit-tests/
# 都用它。脚本挪过位置（原来在 tools/assist-tests/ 下），所以仓库根目录按脚本自己
# 的位置推，别写死层级——挪一次就得改一处的那种写法正是这里踩过的（刚挪完就报
# "找不到 build/CMakeFiles/tatoterm.dir/link.txt"）。
#
# 前提：先跑过一次 cmake --build build（要那份 link.txt）。
#
# 用法：tools/build_against_app.sh <src.cpp> <输出可执行文件>
set -e
REPO_ROOT=$(cd "$(dirname "$0")/.." && pwd)
BUILD=${BUILD:-$REPO_ROOT/build}
DIR=$BUILD/CMakeFiles/tatoterm.dir
SRC=$1
OUT=$2
OBJ=${OUT}.o

if [ -z "$SRC" ] || [ -z "$OUT" ]; then
    echo "用法: $0 <src.cpp> <输出可执行文件>" >&2
    exit 2
fi
if [ ! -f "$DIR/link.txt" ]; then
    echo "找不到 $DIR/link.txt ——先跑 cmake --build build" >&2
    exit 2
fi

DEFINES=$(sed -n 's/^CXX_DEFINES = //p' "$DIR/flags.make")
INCLUDES=$(sed -n 's/^CXX_INCLUDES = //p' "$DIR/flags.make")
FLAGS=$(sed -n 's/^CXX_FLAGS = //p' "$DIR/flags.make")

# shellcheck disable=SC2086
c++ $DEFINES $INCLUDES $FLAGS -c "$SRC" -o "$OBJ" 2>&1 | grep -v "missing terminating" || true
if [ ! -f "$OBJ" ]; then
    echo "编译失败：$SRC" >&2
    exit 1
fi

sed -e 's#CMakeFiles/tatoterm.dir/src/main.cpp.o##' \
    -e "s#-o tatoterm#-o $OUT#" \
    -e "s#^/usr/bin/c++ #/usr/bin/c++ $OBJ #" \
    "$DIR/link.txt" > "$OUT.link.sh"
cd "$BUILD"
sh "$OUT.link.sh"
echo "已生成 $OUT"
