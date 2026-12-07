#!/bin/bash
# 交叉编译 Windows x64 原生版：编辑器 + 打包器 + 单文件安装程序
set -e
cd "$(dirname "$0")"

CXX=x86_64-w64-mingw32-g++
RC=x86_64-w64-mingw32-windres

FLAGS="-municode -O2 -s -mwindows -std=c++17 -finput-charset=UTF-8 -fexec-charset=UTF-8 \
       -static -static-libgcc -static-libstdc++"
LIBS="-lcomctl32 -lcomdlg32 -lole32 -luuid -lshell32 -lshlwapi -lgdi32 -luser32 -ladvapi32"

echo "[1/6] 资源 editor.rc"
$RC -c 65001 -i editor.rc -o editor_res.o

echo "[2/6] 链接 CppEditor.exe"
$CXX $FLAGS editor.cpp editor_res.o -o CppEditor.exe $LIBS

echo "[3/6] 资源 pack.rc"
$RC -c 65001 -i pack.rc -o pack_res.o

echo "[4/6] 链接 CppPack.exe"
$CXX $FLAGS pack.cpp pack_res.o -o CppPack.exe $LIBS

echo "[5/6] 资源 setup.rc（内嵌编辑器 + 打包器 + 编译器）"
$RC -c 65001 -i setup.rc -o setup_res.o

echo "[6/6] 链接 CppEditor-Setup.exe"
$CXX $FLAGS setup.cpp setup_res.o -o CppEditor-Setup.exe $LIBS

ls -la CppEditor.exe CppPack.exe CppEditor-Setup.exe
