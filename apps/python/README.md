# 全能翻译

> 本项目志在制作一个全能的翻译，现在由于功能不是很全，于是先把名字叫做不太全能的翻译。

这里是 Python 实现，使用 Python 3.13、PySide6 6.12 和 Qt Widgets。C++ 对应实现及仓库入口见[根目录说明](../../README.md)。

以下体积与发布包说明对应历史 v3.0.0，不代表当前 PySide6 版本的体积或验收结果。

目前支持 `Google DeepL Baidu OpenAI` 的翻译引擎。

## 引擎介绍

1. Google 翻译：需要科学上网，设置 Proxy，（默认引擎）
2. Baidu 翻译：不需要科学上网，需要去[百度官网](https://fanyi-api.baidu.com/)获取相应的API。
3. DeepL 翻译：也许需要科学上网
4. OpenAI 翻译：需要 API key。

## 简单使用

源码运行需按文末配置环境并生成 UI/资源。历史 PyInstaller 安装包不包含本次 Qt6 迁移。

直接在输入框中输入中/英文，**按下 Enter 键**进行翻译，可在输入框上方的输出框输出结果。要在输入框中按下回车可以使用 `Shift + Enter` 来代替。

支持划词翻译，但考虑到基本都是英文文献或者网页翻译成中文，所以就只支持了英文翻译成中文的划词翻译。该功能可手动关闭。

支持中文翻译结果直接复制到剪贴板中，该功能可手动关闭。

支持在任意显示器内截图翻译，不需要先把主窗口移到对应屏幕；本轮不做跨屏拖选。

## UI 介绍

这个界面做的相对简洁，总共可以看到四个框，为左右结构，上面两个框对应左边中文输入，右边英文输出，下面两个框对应左边英文输入，右边中文输出。**默认只展示英文输入到中文输出的两个框**，可在下拉框中更改。

### 按钮

1. 提供了 `Google`、`DeepL`、`Baidu` 和 `ChatGPT` 四个选项，在下拉框中选择即可
2. 截图翻译按钮，点击即可进行截图翻译
3. `Exit` 按钮则是对应退出程序。
4. 可选框 `界面置顶` ，勾选即可将界面进行置顶
5. 可选框 `启用划词`，默认勾选开启划词翻译
6. `复制中文` 按钮，点击复制英文翻译的中文

### 截图翻译功能

+ Windows/X11 点击截图后暂时隐藏主窗口，各屏冻结画面。拖动选择并松开确认；单击零面积不会开始 OCR，可重新选择。Esc 或右键取消并恢复主窗口。

+ Qt 选区可用方向键选择，Shift+方向键每次移动 10 个逻辑像素，Enter 确认；截图期间暂停划词，结束后恢复原状态。

+ Wayland/XWayland 通过系统 Screenshot Portal 授权与取图，具体选区/取消界面由桌面后端提供。系统未提供区域选择时，不保证与 Qt 取区相同；不绕过权限回退抓桌面。

+ OCR 默认 Tesseract，通过统一后端入口返回文字块、词坐标和置信度；回绘仍为 Pillow，计算在后台执行，文字块通过 Qt Network 异步翻译。无文字或失败时显示状态，不展示旧译图。

+ 完成后打开可滚动的原图/译图窗口，并在主窗口显示原文、译文；点击“切换原图 / 译图”查看结果，“保存当前图片…”显式保存当前 PNG。

+ 不再自动创建 `screenshot_image/<编号>/`，也不自动保存识别/翻译文本。OCR 所需临时图片在成功、失败或正常退出时清理；既有截图目录不搬迁、不删除。Portal 返回文件由桌面管理，应用不擅自删除。

+ 截图翻译仍以英文译中文为主，本轮没有更换 OCR 模型或重写回绘排版。

### OCR 后端设置

打开 `Menu → 打开统一设置菜单 → OCR 设置`，修改后点“应用”保存，下一次截图识别生效；正在执行的识别不切换后端。

- 本地 OCR：Tesseract、RapidOCR、RapidOCRLite、PaddleOCR、Windows OCR。
- 手动 API 增强：不使用、Google Cloud Vision、腾讯云 OCR、OpenAI 兼容视觉模型。

目前仅 Python Tesseract 已接入，其余均标为“预留”。可以选择并保存预留后端，但识别时会明确提示尚未接入，不自动改用其他后端。API 增强仅保存选择，尚无执行按钮或 API 调用，不上传图片；模型和服务凭据待实际接入时配置，不复用或覆盖翻译服务的密钥与 URL。

本轮只增加后端接口和设置；先预览再手动整图翻译、原图/译图选字仍未实现。

### 菜单栏选项

在 Operation 中设置了几个选项，分别为

1. `Auto Copy EN`：可选选项，选中即可自动翻译中文翻译成英文的输出结果，无需人为去复制，默认选中
2. `ChatGPT Stream`： 可选选项，使用 ChatGPT 引擎时是否采用流式输出，默认开启流式输出
3. `Cancel Mouse Backstage`： 可选选项，选中意味着在后台（最小化）时关闭鼠标划词翻译，默认选中

在 Settings 中设置了两个选项

1. `Proxy`： 手动设置代理，默认使用 http 代理，输入时只需要输入 `地址:端口` 即可
2. `Check Proxy`： 查看当前使用的代理，没有代理就是默认系统代理
3. `Modify Baidu API`： 更改百度翻译的 API，需要输入 `APPID` 和 `Key`

在 View 中设置了多个选项

1. `Font`： 用于设置字体，可单独设置中文和英文输入/输出框的字体，注意：打开会有几秒钟的卡顿
2. 其他选项： 暂无用处，保留选项

## 使用细节

使用过程中可执行程序会在当前目录下生成 `settings.json` 文件。用于记录和读取百度和 `OPENAI` 的 API 信息，以及代理信息。`settings.json` 中内容可自行更改，软件中也要相应接口进行更改

### OPENAI 翻译

在统一设置页配置 `service_settings.OPENAI_BASE_URL`、`OPENAI_API_KEY` 和 `OPENAI_MODEL`。地址优先读取新字段 `OPENAI_BASE_URL`，新字段为空时兼容 `OPENAI_API_BASE`；两者都支持同名环境变量，同名的非空配置优先于环境变量，新名称优先于旧名称。均未设置时使用 `https://api.openai.com/v1`。密钥仍通过应用设置配置。

地址填写提供商的完整 API 前缀，如 `https://api.openai.com/v1` 或 `https://example.com/compatible-mode/v1`。请求只在该路径后追加 `/chat/completions`，不自动补 `/v1`；末尾斜杠与 URL 查询参数会正确处理。编辑保存使用新字段，旧字段及其他既有配置保留。

### 百度翻译

在选择到 `Baidu` 的翻译引擎时，如果 `settings.json` 中没有 `BAIDU_APP_ID` 和 `BAIDU_KEY` 的记录，则会弹出窗口等待用户输入相关信息，输入完毕后点击 `Submit` 提交并将其记录在文件中。

### 截图翻译

Windows 下如果使用截图翻译功能，还需要配置 OCR 库，对应库下载链接在[这里](https://github.com/UB-Mannheim/tesseract/wiki)，需要将 tesseract-ocr 库安装好后到系统中添加到环境变量 `PATH` 中，默认为 `C:\Program Files\Tesseract-OCR`，随后便可进行截图翻译，截图翻译也支持四种类型的翻译。

Linux 下只需要执行如下命令安装依赖即可

```bash
sudo apt-get install tesseract-ocr libtesseract-dev
```


## 环境配置

HTTP 请求使用 PySide6 自带的 Qt Network，OpenAI 支持普通 JSON 和 SSE；不再安装 requests。网络取消和完成均通过信号回到界面，OCR 使用非流式请求，不改全局流式开关。10 秒无数据交换时中止请求；Google、DeepL、OpenAI 仅在尚无译文且网络失败或 HTTP 5xx 时最多尝试 3 次，不重放已输出的流。

以下命令都从仓库根目录执行。新环境放在 `apps/python/.venv`，不覆盖旧根目录 `.venv`；UI 和资源生成文件不进入版本控制，首次运行或修改 `.ui/.qrc` 后重新生成。

Linux：

```bash
uv venv --python 3.13 apps/python/.venv
uv pip install --python apps/python/.venv/bin/python -r apps/python/requirements.txt
apps/python/.venv/bin/pyside6-uic apps/python/mainwindow.ui -o apps/python/mainwindow_ui.py
apps/python/.venv/bin/pyside6-rcc apps/python/icon.qrc -o apps/python/icon_rc.py
apps/python/.venv/bin/python apps/python/main.py
```

Windows PowerShell：

```powershell
uv venv --python 3.13 apps/python/.venv
uv pip install --python apps/python/.venv/Scripts/python.exe -r apps/python/requirements.txt
apps/python/.venv/Scripts/pyside6-uic.exe apps/python/mainwindow.ui -o apps/python/mainwindow_ui.py
apps/python/.venv/Scripts/pyside6-rcc.exe apps/python/icon.qrc -o apps/python/icon_rc.py
apps/python/.venv/Scripts/python.exe apps/python/main.py
```

Linux 划词仍依赖 `xsel` 和 pynput 的 X11 路径；在 Wayland 下，原生应用与 XWayland 应用的互操作尚未验收。Wayland 截图需 PySide6.QtDBus、系统 `xdg-desktop-portal` 及适配桌面的后端，不需要 Qt Multimedia/FFmpeg；协议接入不等于真实授权和取区已验收。Tesseract 需加入 PATH，OCR 回绘还需要可被 Pillow 找到的中文字体，原有 `.ttc` 文件可继续放在仓库根目录。

打包仍需包含 Python、Qt Network/TLS 插件及适用的 TLS 运行库，截图还需 Tesseract、Pillow 和字体；替换 HTTP 库不等于只剩 Qt 动态库。退出时网络立即取消，既有输入监听器可能仍等待约 1 秒；正在执行的 OCR/回绘会先结束，Tesseract 单次识别超时为 30 秒。

启动会监听输入，翻译会把文本发送给所选服务；`log.txt` 仍可能留存选区或剪贴板正文，旧截图目录也保持原样。Windows 多屏混合 DPI、副屏负坐标、HDR、原生 Wayland 授权，以及真实划词、快捷键和在线翻译需在目标桌面单独验收。
