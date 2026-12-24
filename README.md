# 不太全能的翻译

桌面阅读辅助工具：手动输入或划词翻译，支持置顶、极简窗口；Python 版另有截图 OCR 翻译。

一套产品设计，Python 与 C++ 分别实现。Windows 11 为主要使用平台，Linux 使用各语言的同一套源码；系统输入、选区和截图按平台适配。

| 应用 | 技术基线 | 当前功能 |
| --- | --- | --- |
| [Python](apps/python/README.md) | Python 3.13、PySide6 6.12、Widgets | Google、DeepL、百度、OpenAI-compatible；流式输出、划词、截图 OCR |
| [C++](apps/cpp/README.md) | C++17、Qt 6.12、Widgets、CMake | Google、百度、OpenAI-compatible；流式输出、手动翻译、划词、极简模式、截图预览与保存；OCR 尚未接入 |

两版功能还未完全对齐。共用源码不等于共用安装包，Windows、Linux 须分别构建和验收；Wayland 的划词、热键和截图不能仅靠升级 Qt 保证可用。

两版截图在 Windows/X11 采用逐屏冻结画面和单屏取区，在 Wayland/XWayland 使用系统 Screenshot Portal；取区界面由桌面后端提供。支持 Esc/右键取消，Qt 选区还支持方向键与 Enter，不做跨屏拖选。截图不再自动写入工作目录，图片由用户主动保存，既有截图资料保留。Windows 混合 DPI、HDR 与原生 Wayland 授权仍需实机验收。

两版 HTTP 与 OpenAI SSE 均使用 Qt Network 异步请求，不再依赖 requests 或 CPR/libcurl，也不再自行创建网络工作线程。新请求取消同方向的旧请求，关闭窗口时中止在途网络；输入监听和 Python OCR/图像处理仍保留后台执行。

## 启动与构建

所有命令从仓库根目录执行，详细依赖与 Windows 命令见各应用 README。

```bash
# Python：先按应用说明建立 apps/python/.venv 并生成 UI/资源
apps/python/.venv/bin/python apps/python/main.py

# C++：将路径替换为本机 Qt 6.12 SDK
cmake -S apps/cpp -B build/cpp -G Ninja \
  -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH="$HOME/Qt/6.12.0/gcc_64"
cmake --build build/cpp --parallel 4
build/cpp/not-powerful-translator
```

Python 保留当前工作目录中的 `settings.json`，因此从根目录启动可继续使用原配置。C++ Windows 配置仍位于 `%USERPROFILE%/AppData/Roaming/not powerful translator/settings.json`；Linux 位于 `${XDG_CONFIG_HOME:-~/.config}/not powerful translator/settings.json`。两版配置格式不同，不直接互换，目录重组不搬迁或覆盖旧配置。

## 工程检查

仓库根目录提供统一离线门禁 `scripts/check`：

```bash
scripts/check
```

- 自定义静态边界与仓库卫生检查位于 `scripts/checks/`（`check_boundaries.py`、`check_repo_hygiene.py`），配合 `ruff` 覆盖依赖隔离、截图层解耦、跨平台头文件隔离与双版 OCR 目录同步。
- 离线回归测试位于 `tests/checks/`（静态检查器正反例）与 `tests/python/`（OpenAI 地址规则、SSE 分帧、配置保留与预留 OCR 后端边界）。
- `scripts/check` 同时在独立的 `build/check` 目录验证 C++ Release 编译（可通过 `QT_PREFIX` 覆盖默认 `$HOME/Qt/6.12.0/gcc_64`），末尾明确列报未覆盖的实机/在线跳过项。

## 历史版本

Python 源码原在 `main`，C++ 源码从 `cpp@352049c` 引入；原分支、标签及 Release 保留。`v3.0.0` 为历史 Python 发布，`v3.1.0` 为历史 C++ 发布，不代表后者已完整取代前者，也不是本次 Qt6 重构后的安装包。
