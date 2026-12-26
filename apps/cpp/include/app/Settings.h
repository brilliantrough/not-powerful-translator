//
// Created by pzy123 on 4/14/2024.
//

#ifndef NOT_POWERFUL_TRANSLATOR_SETTINGS_H
#define NOT_POWERFUL_TRANSLATOR_SETTINGS_H

#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <utility>
#include "nlohmann/json.hpp"

#define SET_PROXY_FLAG(x) Settings::PROXY_FLAG = x;
#define SET_PROXY_ADDRESS(x) Settings::PROXY_ADDRESS = x;
#define SET_PROXY_PORT(x) Settings::PROXY_PORT = x;
#define SET_OPENAI_BASE_URL(x) Settings::OPENAI_BASE_URL = x;
#define SET_OPENAI_API_KEY(x) Settings::OPENAI_API_KEY = x;
#define SET_OPENAI_MODEL(x) Settings::OPENAI_MODEL = x;
#define SET_BAIDU_APPID(x) Settings::BAIDU_APPID = x;
#define SET_BAIDU_KEY(x) Settings::BAIDU_KEY = x;
#define SET_ON_TOP_FLAG(x) Settings::ON_TOP_FLAG = x;
#define SET_MINIMAL_FLAG(x) Settings::MINIMAL_FLAG = x;
#define SET_SIZE(x, y) Settings::SIZE = {x, y};
#define SET_PREFFERED_ENGINE(x) Settings::PREFFERED_ENGINE = x;
#define SET_HIDE_INPUT_FLAG(x) Settings::HIDE_INPUT_FLAG = x;

#define _PROXY_FLAG Settings::PROXY_FLAG
#define _PROXY_ADDRESS Settings::PROXY_ADDRESS
#define _PROXY_PORT Settings::PROXY_PORT
#define _OPENAI_BASE_URL Settings::OPENAI_BASE_URL
#define _OPENAI_API_KEY Settings::OPENAI_API_KEY
#define _OPENAI_MODEL Settings::OPENAI_MODEL
#define _BAIDU_APPID Settings::BAIDU_APPID
#define _BAIDU_KEY Settings::BAIDU_KEY
#define _ON_TOP_FLAG Settings::ON_TOP_FLAG
#define _MINIMAL_FLAG Settings::MINIMAL_FLAG
#define _SIZE_WIDTH Settings::SIZE.first
#define _SIZE_HEIGHT Settings::SIZE.second
#define _PREFFERED_ENGINE Settings::PREFFERED_ENGINE
#define _HIDE_INPUT_FLAG Settings::HIDE_INPUT_FLAG
#define _FIRST_FLAG Settings::first_flag

#define READ_SETTINGS Settings::read_settings
#define WRITE_SETTINGS Settings::write_settings
#define CHECK_OPENAI_API Settings::check_openai_api
#define CHECK_BAIDU_API Settings::check_baidu_api

namespace fs = std::filesystem;
using json = nlohmann::json;

class Settings {
public:
    static json data;

    static std::string PROXY_ADDRESS;
    static int PROXY_PORT;
    static std::string OPENAI_BASE_URL;
    static std::string OPENAI_API_KEY;
    static std::string OPENAI_MODEL;
    static std::string OPENAI_PROMPT_PRESET;
    static std::string OPENAI_CUSTOM_PROMPT;
    static std::string BAIDU_APPID;
    static std::string BAIDU_KEY;
    static bool first_flag;
    static bool PROXY_FLAG;
    static bool ON_TOP_FLAG;
    static bool MINIMAL_FLAG;
    static std::pair<int, int> SIZE;
    static std::string PREFFERED_ENGINE;
    static bool HIDE_INPUT_FLAG;
    static bool USE_SELECT_TEXT;
    static bool SHOW_SELECTION_BUBBLE;
    static bool AUTO_COPY_EN;
    static bool STREAM_OUTPUT;
    static bool MARKDOWN_RENDER;
    static int FONT_SIZE;
    static std::string DICT_HOTKEY;
    static std::string TRANSLATE_HOTKEY;
    static bool AUTO_CHECK_UPDATE;
    static std::string SKIPPED_UPDATE_VERSION;
    static std::string OCR_BACKEND;
    static std::string OCR_ENHANCEMENT_BACKEND;
    static std::string SETTINGS_FILE;

    Settings() = default;
    ~Settings() = default;

    static void read_settings();
    static void write_settings();
    static bool save_settings(const json &settings);
    static bool check_openai_api();
    static bool check_baidu_api();
    static std::string resolve_openai_base_url();
    static std::string resolve_default_settings_file();
    static std::string resolve_legacy_settings_file();
    static bool migrate_legacy_settings_if_needed(const std::string &targetFile, const std::string &legacyFile);
};

#endif // NOT_POWERFUL_TRANSLATOR_SETTINGS_H
