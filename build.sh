#!/bin/bash
# 交叉编译 Windows x64 原生版：编辑器 + 打包器 + 单文件安装程序
set -e
cd "$(dirname "$0")"

CXX=x86_64-w64-mingw32-g++
RC=x86_64-w64-mingw32-windres

FLAGS="-municode -O2 -s -mwindows -std=c++17 -finput-charset=UTF-8 -fexec-charset=UTF-8 \
       -static -static-libgcc -static-libstdc++"
LIBS="-lcomctl32 -lcomdlg32 -lole32 -luuid -lshell32 -lshlwapi -lgdi32 -luser32 -ladvapi32"

echo "[1/8] 资源 update.rc"
$RC -c 65001 -i update.rc -o update_res.o

echo "[2/8] 链接 CppUpdate.exe"
$CXX $FLAGS update.cpp update_res.o -o CppUpdate.exe $LIBS -lwininet -lversion -lws2_32

echo "[3/8] 资源 editor.rc"
$RC -c 65001 -i editor.rc -o editor_res.o

echo "[4/8] 链接 CppEditor.exe"
$CXX $FLAGS editor.cpp editor_res.o -o CppEditor.exe $LIBS 2>&1 | grep -v 'UNICODE\|^ \|^$' || true

echo "[5/8] 资源 pack.rc"
$RC -c 65001 -i pack.rc -o pack_res.o

echo "[6/8] 链接 CppPack.exe"
$CXX $FLAGS pack.cpp pack_res.o -o CppPack.exe $LIBS 2>&1 | grep -v 'UNICODE\|^ \|^$' || true

echo "[7/8] 资源 setup.rc（内嵌编辑器 + 打包器 + 更新器 + 编译器）"
$RC -c 65001 -i setup.rc -o setup_res.o

echo "[8/8] 链接 CppEditor-Setup.exe"
$CXX $FLAGS setup.cpp setup_res.o -o CppEditor-Setup.exe $LIBS 2>&1 | grep -v 'UNICODE\|^ \|^$' || true

ls -la CppEditor.exe CppPack.exe CppUpdate.exe CppEditor-Setup.exe