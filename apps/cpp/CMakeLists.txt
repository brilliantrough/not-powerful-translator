cmake_minimum_required(VERSION 3.22)
project(not-powerful-translator VERSION 3.2.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
set(CMAKE_AUTOUIC ON)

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
    mainwindow.cpp mainwindow.h resource.qrc
    include/Version.h
    include/AppInstance.h src/AppInstance.cpp
    include/MarkdownRenderer.h src/MarkdownRenderer.cpp
    include/UiTheme.h src/UiTheme.cpp
    include/DictEngine.h src/DictEngine.cpp
    include/DictPanel.h src/DictPanel.cpp
    include/SelectionBubble.h src/SelectionBubble.cpp
    include/SettingsWindow.h src/SettingsWindow.cpp
    include/UpdateManager.h src/UpdateManager.cpp
    include/GlobalHotkey.h src/GlobalHotkey.cpp
    include/Settings.h include/Settings.cpp
    include/widget/customtextbrowser.h src/widget/customtextbrowser.cpp
    include/mouse_selection/MouseSelection.h
    include/ScreenShot/ScreenShot.h src/ScreenShot/ScreenShot.cpp
    include/Ocr/OcrBackend.h src/Ocr/OcrBackend.cpp
    src/TransEngine/BasicEngine.cpp
    include/TransEngine/TranslationReply.h src/TransEngine/TranslationReply.cpp
    src/TransEngine/GoogleEngine.cpp
    src/TransEngine/OpenAIEngine.cpp
    src/TransEngine/BaiduEngine.cpp
    src/TransEngine/md5.cpp
)

add_executable(not-powerful-translator WIN32
    main.cpp
    ${NPT_CORE_SOURCES}
)
target_include_directories(not-powerful-translator PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} include include/widget)
target_link_libraries(not-powerful-translator PRIVATE
    Qt6::Widgets Qt6::Svg Qt6::Network nlohmann_json::nlohmann_json Threads::Threads
)

if(WIN32)
    enable_language(RC)
    target_sources(not-powerful-translator PRIVATE
        src/mouse_selection/MouseSelection.cpp resource.rc app.manifest
    )
    target_compile_definitions(not-powerful-translator PRIVATE NOMINMAX)
    target_link_libraries(not-powerful-translator PRIVATE user32 dwmapi winmm ole32 oleaut32 uuid)
elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    find_package(Qt6 6.12 REQUIRED COMPONENTS DBus)
    target_link_libraries(not-powerful-translator PRIVATE Qt6::DBus)
    target_sources(not-powerful-translator PRIVATE
        include/mouse_selection/LinuxPointerState.h
        src/mouse_selection/LinuxPointerState.cpp
        src/mouse_selection/MouseSelectionLinux.cpp
    )
    find_package(PkgConfig QUIET)
    if(PkgConfig_FOUND)
        pkg_check_modules(WAYLAND_CLIENT QUIET IMPORTED_TARGET wayland-client)
    endif()
    if(WAYLAND_CLIENT_FOUND)
        target_sources(not-powerful-translator PRIVATE
            src/mouse_selection/wayland/ext-data-control-v1-client-protocol.c
        )
        target_include_directories(not-powerful-translator PRIVATE
            src/mouse_selection/wayland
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
        include/Version.h
        include/AppInstance.h src/AppInstance.cpp
        include/MarkdownRenderer.h src/MarkdownRenderer.cpp
        include/UiTheme.h src/UiTheme.cpp
        include/DictEngine.h src/DictEngine.cpp
        include/UpdateManager.h src/UpdateManager.cpp
        include/Settings.h include/Settings.cpp
        src/TransEngine/BasicEngine.cpp
        src/TransEngine/OpenAIEngine.cpp
        include/TransEngine/TranslationReply.h src/TransEngine/TranslationReply.cpp
        include/Ocr/OcrBackend.h src/Ocr/OcrBackend.cpp
    )
    target_include_directories(npt_cpp_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} include)
    target_link_libraries(npt_cpp_tests PRIVATE
        Qt6::Widgets Qt6::Svg Qt6::Network nlohmann_json::nlohmann_json Threads::Threads
    )
    if(WIN32)
        target_compile_definitions(npt_cpp_tests PRIVATE NOMINMAX)
        target_link_libraries(npt_cpp_tests PRIVATE user32 dwmapi)
    endif()
    if(MSVC)
        target_compile_options(npt_cpp_tests PRIVATE /utf-8)
    endif()
endif()
