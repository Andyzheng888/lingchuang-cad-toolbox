# Windows 源码构建

灵创 CAD 工具箱基于 LibreCAD 提交 `71fcaa977816ace3f566aa2371c323042c02bbae`。上游版权声明和组件许可保留在源码、`LICENSE` 及 `licenses/`。 [上游基线](https://github.com/LibreCAD/LibreCAD/commit/71fcaa977816ace3f566aa2371c323042c02bbae)

## 构建和运行

准备 Windows x64 的 MinGW-w64、同一运行库体系下的 Qt 6.8 系列、Qt Linguist Tools、Boost 头文件、CMake 3.28 或更新版本，以及 Ninja。使用 MSYS2 时，可在 UCRT64 环境中安装对应的 MinGW-w64 UCRT64 软件包。

```bash
git clone https://github.com/Andyzheng888/lingchuang-cad-toolbox.git
cd lingchuang-cad-toolbox
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTS=OFF -DCMAKE_PREFIX_PATH="$MSYSTEM_PREFIX"
cmake --build build
cmake --install build --prefix stage
./stage/bin/librecad.exe
```

`MSYSTEM_PREFIX` 是 MSYS2 UCRT64 的安装前缀。使用其他 Qt SDK 时，将其替换为对应 Qt 安装前缀，并在命令环境中选用与该 SDK 兼容的编译器。构建目录应保持独立，切换编译器或运行库体系时请使用新的构建目录。

## 便携包

`scripts/package-lingchuang-windows.py` 以 CMake 安装目录为输入，收集 Qt 插件和 DLL，并检查应用、Qt、编译器运行库的 CRT 是否兼容。脚本需要 Python 3.11 或更新版本、编译应用所用的 MinGW-w64 编译器，以及能读取 Windows x64 PE 文件的 `objdump`。Qt 工具包目录应包含 `bin/` 与 `plugins/`。如果发行版把 Qt 插件放在 `share/qt6/plugins/`，可将该目录内容复制到打包工作目录的 `plugins/`，将与其匹配的 DLL 放在该目录的 `bin/`。

```bash
python scripts/package-lingchuang-windows.py \
  --stage stage --qt-kit "$QT_KIT" \
  --compiler g++ --objdump objdump \
  --output dist/lingchuang-cad-toolbox-win-x64
```

先创建 `dist/`，然后将 `QT_KIT` 指向准备好的 Qt 打包目录。脚本生成 ZIP 和 SHA-256 校验文件。解压完整 ZIP 后运行 `LingChuangCAD.exe`。

## 预览版 r8

R13、R14 和 R2000 的 DWG 若包含受支持的 Windows 位图缩略图，加载窗口会显示文件上次保存的预览。图块展开和首屏绘制完成后即可在工作台操作图纸。其他 DWG 或没有可用缩略图的文件沿用阶段提示。

Windows 版读取大于 64 MiB 的上述格式时优先使用只读文件映射，以支持按图纸对象偏移访问。无法映射的文件使用已有文件读取器。在约 6 GiB 内存的 Windows 11 ARM64 虚拟机上，从新进程启动 x64 便携版，34.74 秒打开含 200 万条直线的 102,384,136 字节 AC1015 样本。Windows 在启动阶段曾短暂标记窗口未响应，进程随后出图。

部分自定义填充会出现在读取器的缺失图案记录中。该版本按名称从随包图库生成填充，图纸中独立保存的填充线定义尚未用于替代缺失图库资源。此类图纸的材料纹样和导出效果仍需单独核对。

## 预览版 r7

打开对话框默认同时列出 DWG 和 DXF。手动输入 DWG 路径时，程序会根据扩展名选择 DWG 读取器。

2026-12-06 更新 libdxfrw 的旧格式 DWG 读取和对象登记，调整图块中的填充处理、椭圆长度计算和实体属性存储。工作台在读取图元、展开图块和准备首屏时显示阶段与耗时。可在导入过程中取消，程序会关闭本次打开的文档。Windows 可执行程序继续使用随包引擎。

在 4 个逻辑处理器、约 6 GiB 内存的 Windows 11 ARM64 虚拟机上运行 x64 便携包。AC1015 的 50 万和 100 万条直线样本分别为 25,668,154 和 51,253,194 字节，从启动到首屏分别为 10.10 秒和 16.95 秒。文件体积相近的建筑图可能包含大量嵌套图块和填充，加载耗时与内存需要单独评估。

## 预览版 r5

2026-12-06 的修改包括中文工作台、应用和托盘资源、文字查找、选区测量与 CSV、并排看图、PDF 页面尺寸修正，以及 Windows UTF-8 路径和 DXF 头字段写入修复。Windows DXF 写入时保留固定换行字节，保证 `$HANDSEED` 回填到正确位置。

验收使用 Windows 11 ARM64 虚拟机的 x64 兼容能力，从最终 ZIP 解压打开真实 DWG，测量 72 个图元并导出 CSV，新增直线后另存并在新进程重开 DXF。另核对了 A4 PDF、1200 × 800 PNG 和原 DWG 的哈希值。验收结果适用于这批样本与测试环境。
