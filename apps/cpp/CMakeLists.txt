cmake_minimum_required(VERSION 3.22)
project(not-powerful-translator VERSION 3.3.1 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)

find_package(Qt6 6.12 REQUIRED COMPONENTS Widgets Svg Network)
find_package(Threads REQUIRED)

include(FetchContent)
find_package(nlohmann_json CONFIG QUIET)
if(NOT nlohmann_json_FOUND)
    FetchContent_Declare(nlohmann_json
        GIT_REPOSITORY https://github.com/nlohmann/json.git
        GIT_TAG v3.12.0
        GIT_SHALLOW TRUE
    )
    FetchContent_MakeAvailable(nlohmann_json)
endif()

set(NPT_CORE_SOURCES
    assets/resources.qrc
    # app
    include/app/AppInstance.h src/app/AppInstance.cpp
    include/app/Settings.h src/app/Settings.cpp
    include/app/UpdateManager.h src/app/UpdateManager.cpp
    include/app/Version.h
    # core
    include/core/DictEngine.h src/core/DictEngine.cpp
    include/core/MarkdownRenderer.h src/core/MarkdownRenderer.cpp
    include/core/engines/BasicEngine.h src/core/engines/BasicEngine.cpp
    include/core/engines/BaiduEngine.h src/core/engines/BaiduEngine.cpp
    include/core/engines/GoogleEngine.h src/core/engines/GoogleEngine.cpp
    include/core/engines/OpenAIEngine.h src/core/engines/OpenAIEngine.cpp
    include/core/engines/EngineRegistry.h src/core/engines/EngineRegistry.cpp
    include/core/engines/TranslationReply.h src/core/engines/TranslationReply.cpp
    include/core/ocr/OcrBackend.h src/core/ocr/OcrBackend.cpp
    # platform
    include/platform/GlobalHotkey.h src/platform/GlobalHotkey.cpp
    include/platform/capture/ScreenCapture.h src/platform/capture/ScreenCapture.cpp
    include/platform/selection/MouseSelection.h
    # ui
    include/ui/DictPanel.h src/ui/DictPanel.cpp
    include/ui/MainWindow.h src/ui/MainWindow.cpp
    include/ui/SelectionBubble.h src/ui/SelectionBubble.cpp
    include/ui/SettingsWindow.h src/ui/SettingsWindow.cpp
    include/ui/UiTheme.h src/ui/UiTheme.cpp
    include/ui/widgets/CustomTextBrowser.h src/ui/widgets/CustomTextBrowser.cpp
)

add_executable(not-powerful-translator WIN32
    src/main.cpp
    ${NPT_CORE_SOURCES}
)
target_include_directories(not-powerful-translator PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(not-powerful-translator PRIVATE
    Qt6::Widgets Qt6::Svg Qt6::Network nlohmann_json::nlohmann_json Threads::Threads
)

if(WIN32)
    enable_language(RC)
    target_sources(not-powerful-translator PRIVATE
        src/platform/selection/MouseSelectionWin.cpp
        assets/resource.rc
        assets/app.manifest
    )
    target_compile_definitions(not-powerful-translator PRIVATE NOMINMAX)
    target_link_libraries(not-powerful-translator PRIVATE user32 gdi32 dwmapi winmm shell32 ole32 oleaut32 oleacc uuid)
elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    find_package(Qt6 6.12 REQUIRED COMPONENTS DBus)
    target_link_libraries(not-powerful-translator PRIVATE Qt6::DBus)
    target_sources(not-powerful-translator PRIVATE
        include/platform/selection/LinuxPointerState.h
        src/platform/selection/LinuxPointerState.cpp
        src/platform/selection/MouseSelectionLinux.cpp
    )
    find_package(PkgConfig QUIET)
    if(PkgConfig_FOUND)
        pkg_check_modules(WAYLAND_CLIENT QUIET IMPORTED_TARGET wayland-client)
    endif()
    if(WAYLAND_CLIENT_FOUND)
        target_sources(not-powerful-translator PRIVATE
            src/platform/selection/wayland/ext-data-control-v1-client-protocol.c
        )
        target_include_directories(not-powerful-translator PRIVATE
            src/platform/selection/wayland
        )
        target_link_libraries(not-powerful-translator PRIVATE PkgConfig::WAYLAND_CLIENT)
        target_compile_definitions(not-powerful-translator PRIVATE NPT_HAVE_WAYLAND_DATA_CONTROL=1)
    endif()
else()
    message(FATAL_ERROR "Only Windows and Linux are supported")
endif()

if(MSVC)
    target_compile_options(not-powerful-translator PRIVATE /utf-8)
endif()

option(NPT_BUILD_TESTS "Build C++ offline contract tests" ON)
if(NPT_BUILD_TESTS)
    add_executable(npt_cpp_tests
        tests/test_cpp_contracts.cpp
        assets/resources.qrc
        include/app/Version.h
        include/app/AppInstance.h src/app/AppInstance.cpp
        include/app/Settings.h src/app/Settings.cpp
        include/app/UpdateManager.h src/app/UpdateManager.cpp
        include/core/DictEngine.h src/core/DictEngine.cpp
        include/core/MarkdownRenderer.h src/core/MarkdownRenderer.cpp
        include/core/engines/BasicEngine.h src/core/engines/BasicEngine.cpp
        include/core/engines/BaiduEngine.h src/core/engines/BaiduEngine.cpp
        include/core/engines/GoogleEngine.h src/core/engines/GoogleEngine.cpp
        include/core/engines/OpenAIEngine.h src/core/engines/OpenAIEngine.cpp
        include/core/engines/EngineRegistry.h src/core/engines/EngineRegistry.cpp
        include/core/engines/TranslationReply.h src/core/engines/TranslationReply.cpp
        include/core/ocr/OcrBackend.h src/core/ocr/OcrBackend.cpp
        include/ui/UiTheme.h src/ui/UiTheme.cpp
    )
    target_include_directories(npt_cpp_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include)
    target_link_libraries(npt_cpp_tests PRIVATE
        Qt6::Widgets Qt6::Svg Qt6::Network nlohmann_json::nlohmann_json Threads::Threads
    )
    if(WIN32)
        target_compile_definitions(npt_cpp_tests PRIVATE NOMINMAX)
        target_link_libraries(npt_cpp_tests PRIVATE user32 dwmapi shell32 ole32 uuid)
    endif()
    if(MSVC)
        target_compile_options(npt_cpp_tests PRIVATE /utf-8)
    endif()
endif()
