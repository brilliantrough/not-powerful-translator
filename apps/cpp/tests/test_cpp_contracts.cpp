#include "app/AppInstance.h"
#include "core/DictEngine.h"
#include "core/MarkdownRenderer.h"
#include "core/ocr/OcrBackend.h"
#include "app/Settings.h"
#include "core/engines/BasicEngine.h"
#include "core/engines/EngineRegistry.h"
#include "core/engines/OpenAIEngine.h"
#include "ui/UiTheme.h"
#include "app/UpdateManager.h"

#include <QApplication>
#include <QDir>
#include <QFile>
#include <QFont>
#include <QTemporaryDir>
#include <QTextBlock>
#include <QTextDocument>
#include <QTextFragment>
#include <cstdlib>
#include <iostream>

#define CHECK(cond, msg)                                                        \
    do {                                                                        \
        if (!(cond)) {                                                          \
            std::cerr << "FAIL [" << __LINE__ << "]: " << (msg) << std::endl;   \
            return 1;                                                           \
        }                                                                       \
    } while (0)

int main(int argc, char *argv[]) {
    UiTheme::configureHighDpi();
    QApplication app(argc, argv);
    UiTheme::applyAppTheme(app);

    // 1. UiTheme bundled KaTeX math fonts & per-class DirectWrite hinting overrides
    const QStringList bundledFonts = UiTheme::loadBundledFonts();
    CHECK(bundledFonts.contains("KaTeX_Main") && bundledFonts.contains("KaTeX_Math")
              && bundledFonts.contains("KaTeX_AMS"),
          "bundled KaTeX math fonts registered from Qt resources");
    for (const char *cls : {"QAbstractItemView", "QMenu", "QMenuBar", "QMessageBox", "QStatusBar"}) {
        CHECK(app.font(cls).hintingPreference() == QFont::PreferNoHinting,
              std::string("per-class font should keep PreferNoHinting: ") + cls);
    }

    // 2. UpdateManager version comparison, filename/URL sanitization & GitHub Release parsing
    CHECK(UpdateManager::normalizeVersion("v3.2.1-beta") == "3.2.1", "normalizeVersion");
    CHECK(UpdateManager::isNewerVersion("v3.2.1", "3.2.0"), "3.2.1 > 3.2.0");
    CHECK(UpdateManager::isNewerVersion("v4.0.0", "3.9.9"), "4.0.0 > 3.9.9");
    CHECK(!UpdateManager::isNewerVersion("v3.2.0", "3.2.0"), "equal is not newer");
    CHECK(!UpdateManager::isNewerVersion("v3.1.9", "3.2.0"), "older is not newer");

    CHECK(UpdateManager::sanitizeAssetFileName("not-powerful-translator-v3.3.0-win64-setup.exe")
              == "not-powerful-translator-v3.3.0-win64-setup.exe",
          "valid filename allowed");
    CHECK(UpdateManager::sanitizeAssetFileName("../evil-setup.exe").isEmpty(), "reject .. traversal");
    CHECK(UpdateManager::sanitizeAssetFileName("sub/dir/setup.exe").isEmpty(), "reject slash");
    CHECK(UpdateManager::sanitizeAssetFileName("sub\\setup.exe").isEmpty(), "reject backslash");
    CHECK(UpdateManager::sanitizeAssetFileName(QString::fromUtf8("setup\u2019;calc.exe")).isEmpty(),
          "reject unicode quote injection");
    CHECK(UpdateManager::isAllowedHttpsUrl(QUrl("https://github.com/a/b"), true), "allow github https");
    CHECK(!UpdateManager::isAllowedHttpsUrl(QUrl("http://github.com/a/b"), true), "reject http");
    CHECK(!UpdateManager::isAllowedHttpsUrl(QUrl("file:///C:/Windows/calc.exe"), true), "reject file scheme");
    CHECK(!UpdateManager::isAllowedHttpsUrl(QUrl("https://evil.example/a/b"), true), "reject non-github htmlUrl");

    const QByteArray fakeRelease = R"JSON({
        "tag_name": "v3.3.0",
        "name": "v3.3.0 Release",
        "body": "- Modern C++ Qt 6 UI\n- Auto updater",
        "html_url": "https://github.com/brilliantrough/not-powerful-translator/releases/tag/v3.3.0",
        "assets": [
            {
                "name": "not-powerful-translator-v3.3.0-win64-setup.exe",
                "browser_download_url": "https://example.invalid/setup.exe",
                "size": 14680064
            },
            {
                "name": "not-powerful-translator-v3.3.0-win64-portable.zip",
                "browser_download_url": "https://example.invalid/portable.zip",
                "size": 15728640
            },
            {
                "name": "not-powerful-translator-v3.3.0-linux-x86_64.AppImage",
                "browser_download_url": "https://example.invalid/app.AppImage",
                "size": 24000000
            },
            {
                "name": "not-powerful-translator-v3.3.0-linux-x86_64.tar.gz",
                "browser_download_url": "https://example.invalid/portable.tar.gz",
                "size": 22000000
            },
            {
                "name": "SHA256SUMS.txt",
                "browser_download_url": "https://example.invalid/SHA256SUMS.txt",
                "size": 256
            }
        ]
    })JSON";
    const ReleaseInfo rel = UpdateManager::parseGitHubRelease(fakeRelease);
    CHECK(rel.version == "3.3.0", "parsed release version");
    CHECK(rel.installerAsset.name == "not-powerful-translator-v3.3.0-win64-setup.exe", "picked installer asset");
    CHECK(rel.portableAsset.name == "not-powerful-translator-v3.3.0-win64-portable.zip", "picked portable asset");
    CHECK(rel.linuxAppImageAsset.name == "not-powerful-translator-v3.3.0-linux-x86_64.AppImage", "picked linux appimage");
    CHECK(rel.linuxPortableAsset.name == "not-powerful-translator-v3.3.0-linux-x86_64.tar.gz", "picked linux tarball");
    CHECK(rel.checksumAsset.name == "SHA256SUMS.txt", "picked checksum asset");
    CHECK(rel.preferredAssetForPlatform(true, false).name == rel.installerAsset.name, "win prefers setup.exe");
    CHECK(rel.preferredAssetForPlatform(false, true).name == rel.linuxAppImageAsset.name, "linux AppImage prefers AppImage");
    CHECK(rel.preferredAssetForPlatform(false, false).name == rel.linuxPortableAsset.name, "linux portable prefers tar.gz");
    CHECK(rel.hasDirectDownload(), "hasDirectDownload");

    const QByteArray fakeSums =
        "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef  not-powerful-translator-v3.3.0-win64-setup.exe\n"
        "fedcba9876543210fedcba9876543210fedcba9876543210fedcba9876543210 *not-powerful-translator-v3.3.0-win64-portable.zip\n";
    CHECK(UpdateManager::parseSha256ForFile(fakeSums, "not-powerful-translator-v3.3.0-win64-setup.exe")
              == "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef",
          "parseSha256 setup");
    CHECK(UpdateManager::parseSha256ForFile(fakeSums, "not-powerful-translator-v3.3.0-win64-portable.zip")
              == "fedcba9876543210fedcba9876543210fedcba9876543210fedcba9876543210",
          "parseSha256 portable");

    // 3. YoudaoDictEngine parsing (English, suggest, miss)
    const QByteArray fakeYoudao = R"JSON({
        "ec": {
            "exam_type": ["CET4", "TOEFL"],
            "word": {
                "return-phrase": "ephemeral",
                "ukphone": "ɪˈfemərəl",
                "usphone": "ɪˈfemərəl",
                "trs": [
                    {"pos": "adj.", "tran": "短暂的，转瞬即逝的"}
                ]
            }
        },
        "phrs": {
            "phrs": [
                {"headword": "ephemeral nature", "translation": "短暂的本质"}
            ]
        },
        "blng_sents_part": {
            "sentence-pair": [
                {"sentence": "Fame is <b>ephemeral</b>.", "sentence-translation": "名声转瞬即逝。"}
            ]
        }
    })JSON";
    const DictEntry entry = YoudaoDictEngine::parseYoudaoPayload(fakeYoudao, "ephemeral");
    CHECK(entry.found, "youdao english found");
    CHECK(entry.headword == "ephemeral", "headword");
    CHECK(entry.senses.size() == 1 && entry.senses.first().pos == "adj.", "sense pos");
    CHECK(entry.phrases.size() == 1, "phrases count");
    CHECK(entry.examples.size() == 1 && entry.examples.first().src == "Fame is ephemeral.", "stripped html example");

    const DictEntry miss = YoudaoDictEngine::parseYoudaoPayload("{}", "zzzznonexistent");
    CHECK(!miss.found, "empty payload is miss");

    const QByteArray fakeSuggest = R"JSON({
        "data": {
            "entries": [
                {"entry": "ephemeral", "explain": "adj. 短暂的"},
                {"entry": "ephemera", "explain": "n. 短期事物"}
            ]
        }
    })JSON";
    const auto suggs = YoudaoDictEngine::parseSuggestPayload(fakeSuggest);
    CHECK(suggs.size() == 2 && suggs.first().word == "ephemeral", "suggest parsing");

    const QUrl ukUrl = YoudaoDictEngine::buildPronunciationUrl("hello world", 1);
    const QUrl usUrl = YoudaoDictEngine::buildPronunciationUrl("hello world", 2);
    CHECK(ukUrl.scheme() == "https" && ukUrl.host() == "dict.youdao.com" && ukUrl.path() == "/dictvoice",
          "youdao voice base url");
    CHECK(ukUrl.query().contains("type=1") && usUrl.query().contains("type=2"), "uk/us voice types");
    CHECK(ukUrl.toEncoded().contains("audio=hello%20world"), "voice audio query encoded");

    // 4. Settings canonical path, legacy migration, OpenAI Base URL rule & unknown field preservation
    const QString defaultSettingsPath = QString::fromStdString(Settings::resolve_default_settings_file());
    const QString legacySettingsPath = QString::fromStdString(Settings::resolve_legacy_settings_file());
    CHECK(defaultSettingsPath.endsWith(QStringLiteral("/not-powerful-translator/settings.json")),
          "canonical settings path uses kebab-case directory without spaces");
    CHECK(legacySettingsPath.endsWith(QStringLiteral("/not powerful translator/settings.json")),
          "legacy settings path preserved for migration");

    QTemporaryDir tmp;
    CHECK(tmp.isValid(), "temp dir valid");
    const std::string migLegacy = (tmp.path() + "/not powerful translator/settings.json").toStdString();
    const std::string migTarget = (tmp.path() + "/not-powerful-translator/settings.json").toStdString();
    CHECK(!Settings::migrate_legacy_settings_if_needed(migTarget, migLegacy),
          "no migration when neither legacy nor target exists");
    Settings::SETTINGS_FILE = migLegacy;
    CHECK(Settings::save_settings({{"OPENAI_API_KEY", "sk-migrated"}, {"UNKNOWN_KEEP", 42}}),
          "seed legacy settings");
    CHECK(Settings::migrate_legacy_settings_if_needed(migTarget, migLegacy),
          "migrate legacy settings when target missing");
    CHECK(QFile::exists(QString::fromStdString(migLegacy)), "legacy file kept as backup after migration");
    Settings::SETTINGS_FILE = migTarget;
    Settings::first_flag = true;
    Settings::read_settings();
    CHECK(Settings::OPENAI_API_KEY == "sk-migrated" && Settings::data["UNKNOWN_KEEP"] == 42,
          "migrated settings preserve api key and unknown fields");
#ifndef Q_OS_WIN
    const QFileDevice::Permissions perms = QFile::permissions(QString::fromStdString(migTarget));
    CHECK((perms & (QFileDevice::ReadGroup | QFileDevice::WriteGroup | QFileDevice::ReadOther | QFileDevice::WriteOther)) == 0,
          "Linux settings.json restricted to owner-only permissions (0600)");
#endif
    // Target already exists -> must NOT overwrite with legacy content
    Settings::SETTINGS_FILE = migTarget;
    CHECK(Settings::save_settings({{"OPENAI_API_KEY", "sk-new-value"}}), "update target settings");
    CHECK(!Settings::migrate_legacy_settings_if_needed(migTarget, migLegacy),
          "migration skipped when target already exists");
    Settings::first_flag = true;
    Settings::read_settings();
    CHECK(Settings::OPENAI_API_KEY == "sk-new-value", "existing target settings not overwritten by legacy");

    Settings::SETTINGS_FILE = (tmp.path() + "/settings.json").toStdString();
    Settings::first_flag = true;
    Settings::data = {
        {"OPENAI_BASE_URL", "https://proxy.example.com/custom"},
        {"OPENAI_API_KEY", "sk-real-secret"},
        {"CUSTOM_UNKNOWN_KEY", "keep-me"}
    };
    CHECK(Settings::save_settings(Settings::data), "save initial settings");
    Settings::first_flag = true;
    Settings::read_settings();
    CHECK(Settings::OPENAI_BASE_URL == "https://proxy.example.com/custom", "no auto /v1");
    Settings::FONT_SIZE = 14;
    Settings::write_settings();
    CHECK(Settings::data.contains("CUSTOM_UNKNOWN_KEY") && Settings::data["CUSTOM_UNKNOWN_KEY"] == "keep-me",
          "preserve unknown key");
    CHECK(Settings::data["OPENAI_API_KEY"] == "sk-real-secret", "preserve api key");

    // Empty OPENAI_BASE_URL in settings.json must NOT be overwritten with env/default on read+write
    Settings::SETTINGS_FILE = (tmp.path() + "/settings_env.json").toStdString();
    Settings::first_flag = true;
    Settings::data = {{"OPENAI_BASE_URL", ""}, {"OPENAI_API_KEY", "sk-env-test"}};
    CHECK(Settings::save_settings(Settings::data), "save empty base url settings");
    qputenv("OPENAI_BASE_URL", "https://env.example.com/custom-api");
    Settings::first_flag = true;
    Settings::read_settings();
    CHECK(Settings::OPENAI_BASE_URL.empty(), "raw OPENAI_BASE_URL stays empty");
    CHECK(Settings::resolve_openai_base_url() == "https://env.example.com/custom-api", "env fallback resolves");
    Settings::write_settings();
    CHECK(Settings::data["OPENAI_BASE_URL"] == "", "write_settings does not bake env url into json");
    qunsetenv("OPENAI_BASE_URL");

    // BasicEngine::setProxy syncs Settings immediately
    BasicEngine::setProxy("127.0.0.1", 7890, false);
    CHECK(Settings::PROXY_FLAG && Settings::PROXY_ADDRESS == "127.0.0.1" && Settings::PROXY_PORT == 7890,
          "setProxy syncs Settings");
    BasicEngine::setProxy("", 0, true);
    CHECK(!Settings::PROXY_FLAG && Settings::PROXY_ADDRESS.empty() && Settings::PROXY_PORT == 0,
          "unset proxy syncs Settings");

    // 5. OCR backend catalog contract
    CHECK(Ocr::backends().size() == 8, "8 OCR backends synced with Python");
    CHECK(Ocr::backendInfo("tesseract") != nullptr && !Ocr::backendInfo("tesseract")->implemented,
          "C++ OCR stays reserved");

    // 6. Auto language direction detection & single-instance IPC codec
    CHECK(AppInstance::shouldTranslateEn2Zh("ubiquitous"), "English word -> en2zh");
    CHECK(AppInstance::shouldTranslateEn2Zh("Hello world, C++ 17!"), "English sentence -> en2zh");
    CHECK(!AppInstance::shouldTranslateEn2Zh("你好世界"), "Chinese -> zh2en");
    CHECK(!AppInstance::shouldTranslateEn2Zh("这个 Qt 界面很好看"), "Mostly Chinese with Qt -> zh2en");
    CHECK(AppInstance::shouldTranslateEn2Zh("Use 中文 rarely in an English sentence"), "Mostly English -> en2zh");

    const QByteArray ipcFrame = AppInstance::encodeCommand("translate", "hello\nworld");
    QString decodedCmd, decodedText;
    CHECK(AppInstance::decodeCommand(ipcFrame, decodedCmd, decodedText), "decode IPC frame");
    CHECK(decodedCmd == "translate" && decodedText == "hello\nworld", "roundtrip IPC command/text");
    CHECK(!AppInstance::decodeCommand("{invalid", decodedCmd, decodedText), "reject invalid IPC json");

    // 7. Selection bubble, translate hotkey & Markdown/prompt settings persistence
    Settings::SETTINGS_FILE = (tmp.path() + "/settings_bubble.json").toStdString();
    Settings::first_flag = true;
    Settings::data = {
        {"SHOW_SELECTION_BUBBLE", false},
        {"TRANSLATE_HOTKEY", "Alt+T"},
        {"MARKDOWN_RENDER", false},
        {"OPENAI_PROMPT_PRESET", "custom"},
        {"OPENAI_CUSTOM_PROMPT", "Keep \"quotes\" and LaTeX intact."}
    };
    CHECK(Settings::save_settings(Settings::data), "save bubble/markdown settings");
    Settings::first_flag = true;
    Settings::read_settings();
    CHECK(!Settings::SHOW_SELECTION_BUBBLE, "read SHOW_SELECTION_BUBBLE=false");
    CHECK(Settings::TRANSLATE_HOTKEY == "Alt+T", "read TRANSLATE_HOTKEY=Alt+T");
    CHECK(!Settings::MARKDOWN_RENDER, "read MARKDOWN_RENDER=false");
    CHECK(Settings::OPENAI_PROMPT_PRESET == "custom", "read OPENAI_PROMPT_PRESET");
    CHECK(Settings::OPENAI_CUSTOM_PROMPT == "Keep \"quotes\" and LaTeX intact.", "preserve quotes in custom prompt");

    // 8. Markdown + LaTeX math renderer & OpenAI prompt presets
    const QString mathDisplay = MarkdownRenderer::renderLatexToHtml(
        R"(\sum_{i=1}^{n} \frac{\alpha_i}{n} + \mathbb{R}^d)", true);
    CHECK(mathDisplay.contains("∑") && mathDisplay.contains("α") && mathDisplay.contains("ℝ"), "latex symbols rendered");
    CHECK(mathDisplay.contains("<table") && mathDisplay.contains("<sup>") && mathDisplay.contains("<sub>"),
          "display fraction table and scripts");

    const QString escapedMath = MarkdownRenderer::renderLatexToHtml("x < y & z > 0", false);
    CHECK(escapedMath.contains("&lt;") && escapedMath.contains("&amp;") && escapedMath.contains("&gt;"),
          "latex literal HTML escaped");

    const QString mdDoc = MarkdownRenderer::renderMarkdownDocument(
        "## 标题\n\n给定 **$x_i^2 + 123$** 且 $x > 0$，价格为 $10 或 $20，代码 `$a+b$ 中文`，字面量 NPTMATHINLINE0END。\n\n```cpp\n// 中文注释\nint a = 1;\n\nint b = 2;\n```\n\n$$\\begin{aligned} A &= \\begin{pmatrix} 1 & 2 \\\\ 3 & 4 \\end{pmatrix} \\end{aligned}$$\n\n未闭合 $$E = mc",
        "Noto Sans CJK SC",
        12.0);
    CHECK(mdDoc.contains("标题") && mdDoc.contains("<sub><i class=\"math-var\">i</i></sub>")
              && mdDoc.contains("<sup>2</sup>"),
          "markdown heading + inline math with KaTeX_Math italic variables");
    CHECK(mdDoc.contains("<i class=\"math-var\">x</i> &gt; 0") && !mdDoc.contains("$x > 0$"),
          "inline comparison math rendered");
    CHECK(mdDoc.contains("style=\"font-family:'KaTeX_Main'") && mdDoc.contains("'Cambria Math'")
              && !mdDoc.contains("style='font-family:'"),
          "math style uses KaTeX_Main with layered fallback");
    CHECK(mdDoc.contains("$10") && mdDoc.contains("$20"), "currency not treated as math");
    CHECK(mdDoc.contains("<code class=\"code-inline\">$a+b$ 中文</code>"),
          "inline code promoted to code-inline and protected from math parsing");
    CHECK(mdDoc.count("<pre class=\"code-block\"") == 1 && mdDoc.contains("// 中文注释\nint a = 1;\n\nint b = 2;"),
          "multi-line fenced code merged into one code-block preserving blank lines");
    CHECK(!mdDoc.contains("font-family:'Courier New'") && !mdDoc.contains("font-family:'monospace'"),
          "Qt raw fixed-font inline spans stripped");
    CHECK(mdDoc.contains("NPTMATHINLINE0END"), "literal placeholder text preserved without collision");
    CHECK(mdDoc.contains("math-tbl") && mdDoc.contains("(") && mdDoc.contains("4") && !mdDoc.contains("\\begin{pmatrix}"),
          "nested heterogeneous aligned+pmatrix rendered without spreadsheet borders");
    CHECK(mdDoc.contains("未闭合 $$E = mc"), "unclosed streaming math stays readable");

    // Verify Qt QTextDocument actually keeps math & code font stacks on nested tags (no body fallback bug)
    QTextDocument parsedDoc;
    parsedDoc.setHtml(mdDoc);
    bool sawMathVar = false;
    bool sawMathDigit = false;
    bool sawInlineCode = false;
    bool sawCodeBlock = false;
    for (QTextBlock blk = parsedDoc.begin(); blk.isValid(); blk = blk.next()) {
        for (auto it = blk.begin(); !it.atEnd(); ++it) {
            const QTextFragment frag = it.fragment();
            if (!frag.isValid())
                continue;
            const QString txt = frag.text();
            const QStringList fams = frag.charFormat().fontFamilies().toStringList();
            if (txt == QStringLiteral("i") && frag.charFormat().fontItalic()) {
                CHECK(!fams.isEmpty() && fams.first() == QStringLiteral("KaTeX_Math"),
                      "subscript variable keeps KaTeX_Math instead of falling back to body UI font");
                sawMathVar = true;
            } else if (txt.contains(QStringLiteral("+ 123"))) {
                CHECK(!fams.isEmpty() && fams.first() == QStringLiteral("KaTeX_Main"),
                      "math digits keep KaTeX_Main");
                sawMathDigit = true;
            } else if (txt.contains(QStringLiteral("$a+b$ 中文"))) {
                CHECK(!fams.isEmpty() && fams.first() == QStringLiteral("Consolas")
                          && fams.contains(QStringLiteral("Microsoft YaHei UI"))
                          && fams.contains(QStringLiteral("Noto Sans CJK SC")),
                      "inline code uses Consolas with Chinese fallback stack");
                sawInlineCode = true;
            } else if (txt.contains(QStringLiteral("// 中文注释"))) {
                CHECK(!fams.isEmpty() && fams.first() == QStringLiteral("Consolas")
                          && fams.contains(QStringLiteral("Microsoft YaHei UI"))
                          && fams.contains(QStringLiteral("Noto Sans CJK SC")),
                      "code block uses Consolas with Chinese fallback stack");
                sawCodeBlock = true;
            }
        }
    }
    CHECK(sawMathVar && sawMathDigit && sawInlineCode && sawCodeBlock,
          "QTextDocument verified math variable, math digit, inline code, and code block fonts");

    const QString webPrompt = OpenAIEngine::buildSystemPrompt("en", "web_academic");
    CHECK(webPrompt.contains("LaTeX") && webPrompt.contains("Markdown") && webPrompt.contains("纵向"),
          "web_academic preset covers verticalized formulas and Markdown");
    const QString generalPrompt = OpenAIEngine::buildSystemPrompt("en", "general");
    CHECK(generalPrompt != webPrompt && generalPrompt.contains("Markdown"), "general preset distinct");
    CHECK(OpenAIEngine::buildSystemPrompt("en", "custom", "MY PROMPT") == "MY PROMPT", "custom preset honored");
    CHECK(OpenAIEngine::buildSystemPrompt("en", "custom", "   ") == webPrompt, "empty custom falls back to web_academic");

    const QStringList engIds = Engines::availableIds();
    CHECK(engIds == QStringList({"Google", "OpenAI", "Baidu"}), "engine registry ids match expected catalog");
    CHECK(Engines::findById("ChatGPT") != nullptr && Engines::findById("ChatGPT")->id == "OpenAI",
          "legacy ChatGPT engine name resolves to OpenAI");
    CHECK(Engines::createById("Google") != nullptr && Engines::createById("unknown") != nullptr,
          "engine registry creates valid instance with safe default fallback");
    const std::string savedOpenAiKey = Settings::OPENAI_API_KEY;
    const std::string savedBaiduId = Settings::BAIDU_APPID;
    const std::string savedBaiduKey = Settings::BAIDU_KEY;
    Settings::OPENAI_API_KEY = "sk-xxxxxxx";
    CHECK(!Engines::findById("OpenAI")->hasCredentials(), "placeholder OpenAI key rejected by registry");
    Settings::OPENAI_API_KEY = "   ";
    CHECK(!Engines::findById("OpenAI")->hasCredentials(), "blank OpenAI key rejected by registry");
    Settings::BAIDU_APPID = "   ";
    Settings::BAIDU_KEY = "key";
    CHECK(!Engines::findById("Baidu")->hasCredentials(), "blank Baidu appid rejected by registry");
    Settings::OPENAI_API_KEY = savedOpenAiKey;
    Settings::BAIDU_APPID = savedBaiduId;
    Settings::BAIDU_KEY = savedBaiduKey;

    std::cout << "PASS: all C++ offline contract checks" << std::endl;
    return 0;
}
