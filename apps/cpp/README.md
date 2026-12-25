# C++ 实现

使用 C++17、Qt 6.12 Widgets、CMake 与 Ninja。源码由 `cpp@352049c` 引入，与 Python 对应实现共同维护，不是 Python 扩展模块。

## 功能与平台

- Google、百度、OpenAI-compatible 翻译；OpenAI 普通/流式输出；Enter 翻译、Shift+Enter 换行。
- 置顶、隐藏输入、极简模式、配置保存。
- Windows 保留原生鼠标监听与模拟复制划词；Linux 使用 Qt 主选区，桌面未提供该能力时禁用划词并显示原因。
- 区域截图、可滚动预览与手动保存 PNG；尚未接入 OCR/截图翻译。`src/platform/capture/ScreenCapture.cpp` 已进入默认构建。
- `Settings → OCR 设置…` 可选择并保存本地 OCR 与手动 API 增强后端；当前均为预留，不代表已能识别。

Linux 的主选区适配不等同于完整 Wayland 支持；两版功能差异见[仓库入口](../../README.md)。

## 构建

命令从仓库根目录执行。Qt SDK 需包含 Widgets、Svg、Network，Linux 另需 DBus；安装位置由构建参数提供。HTTP 与 SSE 使用 Qt Network，响应由 Qt JSON 解析，不再需要 CPR 或 libcurl。既有配置读写仍保留头文件库 nlohmann/json，优先使用已有 CMake 包，否则首次配置获取 3.12.0；它不引入运行时 DLL。

Linux：

```bash
cmake -S apps/cpp -B build/cpp -G Ninja \
  -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH="$HOME/Qt/6.12.0/gcc_64"
cmake --build build/cpp --parallel 4
build/cpp/not-powerful-translator
```

Windows：安装 MSVC 2022 x64 构建工具、Ninja 和对应的 Qt 6.12 Kit，在 **Developer PowerShell for VS 2022** 中执行；路径按实际安装位置调整。

```powershell
cmake -S apps/cpp -B build/cpp -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH="C:/Qt/6.12.0/msvc2022_64"
cmake --build build/cpp --parallel 4
& "C:/Qt/6.12.0/msvc2022_64/bin/windeployqt.exe" --release build/cpp/not-powerful-translator.exe
build/cpp/not-powerful-translator.exe
```

本机 Linux 编译不代替 Windows 编译和桌面验收。`windeployqt` 收集 Qt 运行依赖，不等于已经制作安装器；仍须确认 Qt Network 的 TLS 插件、适用的 TLS 运行库和目标机证书环境。

## 截图

点击“截图”后，Windows/X11 在每个显示器冻结画面，拖动选择并松开确认；也可用方向键选区、Shift+方向键加速、Enter 确认。Esc 或右键取消，零面积允许重选，不做跨屏拖选。截图期间暂停划词，结束后恢复主窗口及原划词开关。

Wayland/XWayland 通过 QtDBus 异步请求系统 Screenshot Portal；运行时需 `xdg-desktop-portal` 和适配桌面的后端。区域选择界面与能力由后端提供，取消/权限失败会返回主窗口，不绕过权限抓取桌面。没有引入 Qt Multimedia 或 FFmpeg；Windows 不依赖 QtDBus。

结果在内存中预览，“保存图片…”才写入 PNG；取消保存不写文件，写入使用 Qt 原子提交，不覆盖既有截图目录。当前 Linux 隔离取区、150% 缩放保存与 Portal 协议路径通过，Win11 混合 DPI/负坐标副屏、HDR 和真实 Wayland 授权仍待验收。

OCR 本地候选为 Tesseract、RapidOCR、RapidOCRLite、PaddleOCR、Windows OCR；手动 API 增强候选为 Google Cloud Vision、腾讯云 OCR、OpenAI 兼容视觉模型，默认不使用 API。选择后点“保存”即可持久化，取消不修改配置；当前截图继续仅预览/保存，不调用预留后端，不下载模型或上传图片。识别入口与文字块/词多边形结果定义在 `include/core/ocr/OcrBackend.h`；所有 C++ 识别实现仍未接入。

## 配置

Windows 保留旧路径 `%USERPROFILE%/AppData/Roaming/not powerful translator/settings.json`；Linux 使用 `${XDG_CONFIG_HOME:-~/.config}/not powerful translator/settings.json`。不与 Python 的分组 JSON 配置直接合并。

OCR 选择使用扁平字段 `OCR_BACKEND`、`OCR_ENHANCEMENT_BACKEND`；OCR 对话框只更新这两个字段，保留其他配置，写入使用 Qt 原子提交。尚不提供 OCR 服务凭据或模型参数。

在 Settings 菜单配置 API 和 HTTP 代理，在 View 菜单切换极简模式。OpenAI 地址优先读取 `OPENAI_BASE_URL`，为空时兼容旧 `OPENAI_API_BASE`；两者都支持同名环境变量，同名的非空配置优先于环境变量，新名称优先于旧名称。均未设置时使用 `https://api.openai.com/v1`，密钥仍通过应用设置配置。

新旧地址均按完整 API 前缀使用，如 `https://api.openai.com/v1` 或提供商的其他路径；请求只追加 `/chat/completions`，不自动补 `/v1`，末尾斜杠和查询参数会正确处理。旧 C++ 配置若只填了域名，需要自行补全提供商的 API 前缀。关闭时保存新字段，保留旧字段、密钥及未知 JSON 字段，不改写填写值。模型仍为 `gpt-3.5-turbo`；`ChatGPT Stream` 菜单控制普通或 SSE 请求。

请求由 Qt 事件循环驱动，不再使用 `ChildWorker/QThread`。同方向再次翻译会取消旧请求，关闭窗口确认后取消在途请求；流式文本按增量追加，失败保留已收到的文本并显示错误。10 秒无数据交换时中止；Google、OpenAI 仅在尚无译文且网络失败或 HTTP 5xx 时最多尝试 3 次，百度不自动重试。
