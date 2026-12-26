//
// Created by pzy123 on 4/15/2024.
//
#include "app/Settings.h"

#include <QDir>
#include <QFile>
#include <QSaveFile>
#include <QStandardPaths>
#include <algorithm>

#ifdef Q_OS_WIN
#include <Windows.h>
#include <ShlObj.h>
#endif

std::string Settings::PROXY_ADDRESS;
int Settings::PROXY_PORT = 0;
std::string Settings::OPENAI_BASE_URL;
std::string Settings::OPENAI_API_KEY;
std::string Settings::OPENAI_MODEL = "gpt-4o-mini";
std::string Settings::OPENAI_PROMPT_PRESET = "web_academic";
std::string Settings::OPENAI_CUSTOM_PROMPT;
std::string Settings::BAIDU_APPID;
std::string Settings::BAIDU_KEY;
bool Settings::first_flag = true;
json Settings::data = json::object();
bool Settings::PROXY_FLAG = false;
bool Settings::ON_TOP_FLAG = false;
bool Settings::MINIMAL_FLAG = false;
std::pair<int, int> Settings::SIZE = {840, 480};
std::string Settings::PREFFERED_ENGINE = "Google";
bool Settings::HIDE_INPUT_FLAG = false;
bool Settings::USE_SELECT_TEXT = true;
bool Settings::SHOW_SELECTION_BUBBLE = true;
bool Settings::AUTO_COPY_EN = true;
bool Settings::STREAM_OUTPUT = true;
bool Settings::MARKDOWN_RENDER = true;
int Settings::FONT_SIZE = 12;
std::string Settings::DICT_HOTKEY = "Alt+D";
std::string Settings::TRANSLATE_HOTKEY = "Alt+Q";
bool Settings::AUTO_CHECK_UPDATE = true;
std::string Settings::SKIPPED_UPDATE_VERSION;
std::string Settings::OCR_BACKEND = "tesseract";
std::string Settings::OCR_ENHANCEMENT_BACKEND;
std::string Settings::SETTINGS_FILE;

namespace {

void strip_quotes(std::string &s) {
    s.erase(std::remove(s.begin(), s.end(), '\"'), s.end());
}

std::string trim_copy(const std::string &value) {
    const auto first = value.find_first_not_of(" \t\r\n");
    if (first == std::string::npos)
        return {};
    const auto last = value.find_last_not_of(" \t\r\n");
    return value.substr(first, last - first + 1);
}

std::string string_value(const json &obj, const char *key, const std::string &fallback = {}) {
    if (!obj.is_object() || !obj.contains(key) || !obj[key].is_string())
        return fallback;
    auto val = obj[key].get<std::string>();
    strip_quotes(val);
    return val;
}

bool bool_value(const json &obj, const char *key, bool fallback) {
    if (!obj.is_object() || !obj.contains(key) || !obj[key].is_boolean())
        return fallback;
    return obj[key].get<bool>();
}

int int_value(const json &obj, const char *key, int fallback) {
    if (!obj.is_object() || !obj.contains(key) || !obj[key].is_number_integer())
        return fallback;
    return obj[key].get<int>();
}

constexpr const char *kConfigDirName = "not-powerful-translator";
constexpr const char *kLegacyConfigDirName = "not powerful translator";

QString resolve_config_base_dir() {
#ifdef Q_OS_WIN
    PWSTR roamingPath = nullptr;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_RoamingAppData, 0, nullptr, &roamingPath)) && roamingPath) {
        const QString resolved = QDir::fromNativeSeparators(QString::fromWCharArray(roamingPath));
        CoTaskMemFree(roamingPath);
        if (!resolved.isEmpty())
            return resolved;
    }
    const QString envAppData = qEnvironmentVariable("APPDATA").trimmed();
    if (!envAppData.isEmpty())
        return QDir::fromNativeSeparators(envAppData);
    return QDir::homePath() + QStringLiteral("/AppData/Roaming");
#else
    const QString xdgConfig = QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation).trimmed();
    if (!xdgConfig.isEmpty())
        return xdgConfig;
    return QDir::homePath() + QStringLiteral("/.config");
#endif
}

void tighten_private_file_permissions(const QString &filePath) {
#ifndef Q_OS_WIN
    QFile::setPermissions(filePath, QFileDevice::ReadOwner | QFileDevice::WriteOwner);
#else
    Q_UNUSED(filePath);
#endif
}

bool ensure_private_config_dir(const fs::path &dirPath) {
    if (dirPath.empty())
        return true;
    std::error_code ec;
    const bool existed = fs::exists(dirPath, ec);
    if (!existed) {
        fs::create_directories(dirPath, ec);
        if (ec)
            return false;
#ifndef Q_OS_WIN
        fs::permissions(
            dirPath,
            fs::perms::owner_all,
            fs::perm_options::replace,
            ec);
#endif
    }
    return true;
}

} // namespace

std::string Settings::resolve_default_settings_file() {
    return (resolve_config_base_dir() + QLatin1Char('/') + QLatin1String(kConfigDirName)
            + QStringLiteral("/settings.json"))
        .toStdString();
}

std::string Settings::resolve_legacy_settings_file() {
    return (resolve_config_base_dir() + QLatin1Char('/') + QLatin1String(kLegacyConfigDirName)
            + QStringLiteral("/settings.json"))
        .toStdString();
}

bool Settings::migrate_legacy_settings_if_needed(const std::string &targetFile, const std::string &legacyFile) {
    if (targetFile.empty() || legacyFile.empty() || targetFile == legacyFile)
        return false;
    const fs::path targetPath = fs::u8path(targetFile);
    const fs::path legacyPath = fs::u8path(legacyFile);
    std::error_code ec;
    if (fs::exists(targetPath, ec) || !fs::exists(legacyPath, ec))
        return false;
    if (!ensure_private_config_dir(targetPath.parent_path()))
        return false;

    QFile src(QString::fromStdString(legacyFile));
    if (!src.open(QIODevice::ReadOnly))
        return false;
    const QByteArray raw = src.readAll();
    src.close();

    const QString targetQt = QString::fromStdString(targetFile);
    QSaveFile dst(targetQt);
    if (!dst.open(QIODevice::WriteOnly) || dst.write(raw) != raw.size() || !dst.commit())
        return false;
    tighten_private_file_permissions(targetQt);
    return true;
}

std::string Settings::resolve_openai_base_url() {
    std::string url = trim_copy(OPENAI_BASE_URL);
    if (url.empty())
        url = trim_copy(qgetenv("OPENAI_BASE_URL").toStdString());
    if (url.empty())
        url = trim_copy(string_value(data, "OPENAI_API_BASE"));
    if (url.empty())
        url = trim_copy(qgetenv("OPENAI_API_BASE").toStdString());
    if (url.empty())
        url = "https://api.openai.com/v1";
    return url;
}

void Settings::read_settings() {
    if (!first_flag)
        return;

    if (SETTINGS_FILE.empty()) {
        SETTINGS_FILE = resolve_default_settings_file();
        migrate_legacy_settings_if_needed(SETTINGS_FILE, resolve_legacy_settings_file());
    }

    const auto filepath = fs::u8path(SETTINGS_FILE);
    const fs::path dirPath = filepath.parent_path();

    if (!ensure_private_config_dir(dirPath)) {
        std::cerr << "Error creating config directory: " << dirPath.string() << '\n';
        return;
    }

    if (!fs::exists(filepath)) {
        const json initial = {
            {"PROXY_ADDRESS", ""},
            {"PROXY_PORT", 0},
            {"OPENAI_BASE_URL", ""},
            {"OPENAI_API_KEY", ""},
            {"OPENAI_MODEL", "gpt-4o-mini"},
            {"OPENAI_PROMPT_PRESET", "web_academic"},
            {"OPENAI_CUSTOM_PROMPT", ""},
            {"BAIDU_APPID", ""},
            {"BAIDU_KEY", ""},
            {"SIZE", {{"width", 840}, {"height", 480}}},
            {"MINIMAL_FLAG", false},
            {"PROXY_FLAG", false},
            {"ON_TOP_FLAG", false},
            {"PREFFERED_ENGINE", "Google"},
            {"HIDE_INPUT_FLAG", false},
            {"USE_SELECT_TEXT", true},
            {"SHOW_SELECTION_BUBBLE", true},
            {"AUTO_COPY_EN", true},
            {"STREAM_OUTPUT", true},
            {"MARKDOWN_RENDER", true},
            {"FONT_SIZE", 12},
            {"DICT_HOTKEY", "Alt+D"},
            {"TRANSLATE_HOTKEY", "Alt+Q"},
            {"AUTO_CHECK_UPDATE", true},
            {"SKIPPED_UPDATE_VERSION", ""},
            {"OCR_BACKEND", "tesseract"},
            {"OCR_ENHANCEMENT_BACKEND", ""}
        };
        save_settings(initial);
    }

    try {
        std::ifstream input(filepath);
        input >> data;
        if (!data.is_object())
            data = json::object();
    } catch (const std::exception &) {
        data = json::object();
    }

    PROXY_ADDRESS = string_value(data, "PROXY_ADDRESS");
    PROXY_PORT = int_value(data, "PROXY_PORT", 0);
    // 保留配置文件中的原始值（为空时不覆写），运行时由 resolve_openai_base_url() 按优先级回退环境变量/默认值
    OPENAI_BASE_URL = string_value(data, "OPENAI_BASE_URL");
    OPENAI_API_KEY = string_value(data, "OPENAI_API_KEY");
    OPENAI_MODEL = string_value(data, "OPENAI_MODEL", "gpt-4o-mini");
    if (OPENAI_MODEL.empty())
        OPENAI_MODEL = "gpt-4o-mini";
    OPENAI_PROMPT_PRESET = string_value(data, "OPENAI_PROMPT_PRESET", "web_academic");
    if (OPENAI_PROMPT_PRESET.empty())
        OPENAI_PROMPT_PRESET = "web_academic";
    OPENAI_CUSTOM_PROMPT = (data.is_object() && data.contains("OPENAI_CUSTOM_PROMPT") && data["OPENAI_CUSTOM_PROMPT"].is_string())
        ? data["OPENAI_CUSTOM_PROMPT"].get<std::string>()
        : std::string{};
    BAIDU_APPID = string_value(data, "BAIDU_APPID");
    BAIDU_KEY = string_value(data, "BAIDU_KEY");

    PROXY_FLAG = bool_value(data, "PROXY_FLAG", false);
    ON_TOP_FLAG = bool_value(data, "ON_TOP_FLAG", false);
    MINIMAL_FLAG = bool_value(data, "MINIMAL_FLAG", false);
    if (data.contains("SIZE") && data["SIZE"].is_object()) {
        SIZE = {
            std::max(620, int_value(data["SIZE"], "width", 840)),
            std::max(360, int_value(data["SIZE"], "height", 480))
        };
    } else {
        SIZE = {840, 480};
    }
    PREFFERED_ENGINE = string_value(data, "PREFFERED_ENGINE", "Google");
    HIDE_INPUT_FLAG = bool_value(data, "HIDE_INPUT_FLAG", false);
    USE_SELECT_TEXT = bool_value(data, "USE_SELECT_TEXT", true);
    SHOW_SELECTION_BUBBLE = bool_value(data, "SHOW_SELECTION_BUBBLE", true);
    AUTO_COPY_EN = bool_value(data, "AUTO_COPY_EN", true);
    STREAM_OUTPUT = bool_value(data, "STREAM_OUTPUT", true);
    MARKDOWN_RENDER = bool_value(data, "MARKDOWN_RENDER", true);
    FONT_SIZE = std::clamp(int_value(data, "FONT_SIZE", 12), 10, 28);
    DICT_HOTKEY = string_value(data, "DICT_HOTKEY", "Alt+D");
    if (DICT_HOTKEY.empty())
        DICT_HOTKEY = "Alt+D";
    TRANSLATE_HOTKEY = string_value(data, "TRANSLATE_HOTKEY", "Alt+Q");
    if (TRANSLATE_HOTKEY.empty())
        TRANSLATE_HOTKEY = "Alt+Q";
    AUTO_CHECK_UPDATE = bool_value(data, "AUTO_CHECK_UPDATE", true);
    SKIPPED_UPDATE_VERSION = string_value(data, "SKIPPED_UPDATE_VERSION");
    OCR_BACKEND = string_value(data, "OCR_BACKEND", "tesseract");
    OCR_ENHANCEMENT_BACKEND = string_value(data, "OCR_ENHANCEMENT_BACKEND");

    first_flag = false;
}

void Settings::write_settings() {
    if (!data.is_object())
        data = json::object();
    data["PROXY_ADDRESS"] = PROXY_ADDRESS;
    data["PROXY_PORT"] = PROXY_PORT;
    data["OPENAI_BASE_URL"] = OPENAI_BASE_URL;
    data["OPENAI_API_KEY"] = OPENAI_API_KEY;
    data["OPENAI_MODEL"] = OPENAI_MODEL;
    data["OPENAI_PROMPT_PRESET"] = OPENAI_PROMPT_PRESET;
    data["OPENAI_CUSTOM_PROMPT"] = OPENAI_CUSTOM_PROMPT;
    data["BAIDU_APPID"] = BAIDU_APPID;
    data["BAIDU_KEY"] = BAIDU_KEY;
    data["PROXY_FLAG"] = PROXY_FLAG;
    data["ON_TOP_FLAG"] = ON_TOP_FLAG;
    data["MINIMAL_FLAG"] = MINIMAL_FLAG;
    data["SIZE"] = {{"width", SIZE.first}, {"height", SIZE.second}};
    data["PREFFERED_ENGINE"] = PREFFERED_ENGINE;
    data["HIDE_INPUT_FLAG"] = HIDE_INPUT_FLAG;
    data["USE_SELECT_TEXT"] = USE_SELECT_TEXT;
    data["SHOW_SELECTION_BUBBLE"] = SHOW_SELECTION_BUBBLE;
    data["AUTO_COPY_EN"] = AUTO_COPY_EN;
    data["STREAM_OUTPUT"] = STREAM_OUTPUT;
    data["MARKDOWN_RENDER"] = MARKDOWN_RENDER;
    data["FONT_SIZE"] = FONT_SIZE;
    data["DICT_HOTKEY"] = DICT_HOTKEY;
    data["TRANSLATE_HOTKEY"] = TRANSLATE_HOTKEY;
    data["AUTO_CHECK_UPDATE"] = AUTO_CHECK_UPDATE;
    data["SKIPPED_UPDATE_VERSION"] = SKIPPED_UPDATE_VERSION;
    data["OCR_BACKEND"] = OCR_BACKEND;
    data["OCR_ENHANCEMENT_BACKEND"] = OCR_ENHANCEMENT_BACKEND;
    if (!save_settings(data))
        std::cerr << "Could not save settings.\n";
}

bool Settings::save_settings(const json &settings) {
    if (SETTINGS_FILE.empty())
        return false;
    const auto filepath = fs::u8path(SETTINGS_FILE);
    if (!ensure_private_config_dir(filepath.parent_path()))
        return false;
    const QString targetQt = QString::fromStdString(SETTINGS_FILE);
    QSaveFile output(targetQt);
    const auto bytes = QByteArray::fromStdString(settings.dump(2));
    if (!output.open(QIODevice::WriteOnly)
        || output.write(bytes) != bytes.size() || !output.commit())
        return false;
    tighten_private_file_permissions(targetQt);
    data = settings;
    return true;
}

bool Settings::check_openai_api() {
    const auto trimmed = trim_copy(OPENAI_API_KEY);
    return !resolve_openai_base_url().empty()
        && !trimmed.empty()
        && trimmed != "sk-xxxxxxx"
        && trimmed != "sk-...";
}

bool Settings::check_baidu_api() {
    return !trim_copy(BAIDU_APPID).empty() && !trim_copy(BAIDU_KEY).empty();
}
