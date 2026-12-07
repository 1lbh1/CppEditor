# C++ 编辑器

纯 C++ / Win32 API 写的原生 Windows C/C++ 编辑器。不是 Python + PyInstaller 打包的壳，没有 Electron，没有第三方 UI 框架。

## 特性

- **实时行号**：跟随滚动、自动折行不错位，当前行高亮
- **自绘图标工具栏**：新建 / 打开 / 保存 / 编译 / 运行 / 打包 EXE / 打包 DLL / 查找 / 替换 / 设置，带悬停高亮
- **深浅两套主题 + 自定义配色 + 字号 12–42**（设置面板，存注册表 `HKCU\Software\CppEditor\Settings`）
- **查找 / 替换**：区分大小写、查找下一个、替换、全部替换
- **编辑增强**：自动缩进、括号引号成对补全、多行 Tab / Shift+Tab 整体缩进、Ctrl+滚轮缩放字号
- **编译与运行**：F7 编译、F5 编译并运行，输出区双击报错行直接跳到源码对应行
- **独立打包器**：点打包会另起 `CppPack.exe`，主窗口不卡；可选 EXE/DLL、静态/动态链接，带进度条、实时日志，每次打包单独生成日志文件
- **最近打开**：记住最近 5 个文件（文件 → 最近打开）
- **多开**：独立进程、无互斥，可同时开 5–6 个，实例之间数据不互通
- **绿色单文件**：静态链接 CRT，不依赖任何运行库 DLL

## 文件构成

| 文件 | 说明 |
| --- | --- |
| `CppEditor.exe` | 编辑器本体（约 560 KB，可当绿色版单独使用） |
| `CppPack.exe` | 打包器，需与编辑器放在同一目录 |
| `mingw64\` | 随包的 MinGW-w64 (GCC 16.2) 编译器，编辑器自动识别 |
| `CppEditor-Setup.exe` | 单文件安装程序：默认装到 `%LOCALAPPDATA%\Programs\CppEditor`，写注册表卸载项，建开始菜单与桌面快捷方式 |

## 构建

在 Linux 上用 mingw-w64 交叉编译（也可以直接在 Windows 的 MSYS2 里编）：

```bash
sudo apt install g++-mingw-w64-x86-64-posix
./build.sh
```

`build.sh` 分六步：`editor.rc` → `CppEditor.exe` → `pack.rc` → `CppPack.exe` → `setup.rc` → `CppEditor-Setup.exe`。

## 快捷键

`Ctrl+N` 新建　`Ctrl+O` 打开　`Ctrl+S` 保存　`Ctrl+Shift+S` 另存为
`Ctrl+F` 查找　`Ctrl+H` 替换　`F3` 查找下一个
`F7` 编译　`F5` 编译并运行　`F8` 打包 EXE　`Ctrl+,` 设置

## 说明

源码：`editor.cpp`（编辑器）、`pack.cpp`（打包器）、`setup.cpp`（安装程序）。
随包编译器为 [w64devkit](https://github.com/skeeto/w64devkit)（GCC 16.2），该版本不含 iconv，因此不支持 `-fexec-charset=GBK`；程序会自动探测并回退到 UTF-8 重新编译。

## 命令行

编辑器：

```bat
CppEditor.exe D:\code\hello.cpp        :: 直接打开文件
CppEditor.exe --uninstall                :: 自卸载（注册表里登记的就是这个）
```

打包器（不给 `--autostart` 就只打开窗口、填好参数）：

```bat
CppPack.exe --src D:\code\hello.cpp --type exe --mode static --name hello --autostart
```

`--type` 取 `exe` / `dll`，`--mode` 取 `static` / `dynamic`。打包结果落在源码旁的 `dist\` 目录，并同时生成一份 `名字_时间戳.log`。
