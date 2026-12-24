cmake_minimum_required(VERSION 3.22)
project(not-powerful-translator LANGUAGES CXX)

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

add_executable(not-powerful-translator WIN32
    main.cpp mainwindow.cpp mainwindow.h mainwindow.ui resource.qrc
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
target_include_directories(not-powerful-translator PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} include include/widget)
target_link_libraries(not-powerful-translator PRIVATE
    Qt6::Widgets Qt6::Svg Qt6::Network nlohmann_json::nlohmann_json Threads::Threads
)

if(WIN32)
    enable_language(RC)
    target_sources(not-powerful-translator PRIVATE
        src/mouse_selection/MouseSelection.cpp resource.rc
    )
    target_compile_definitions(not-powerful-translator PRIVATE NOMINMAX)
    target_link_libraries(not-powerful-translator PRIVATE user32)
elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    find_package(Qt6 6.12 REQUIRED COMPONENTS DBus)
    target_link_libraries(not-powerful-translator PRIVATE Qt6::DBus)
    target_sources(not-powerful-translator PRIVATE src/mouse_selection/MouseSelectionLinux.cpp)
else()
    message(FATAL_ERROR "Only Windows and Linux are supported")
endif()

if(MSVC)
    target_compile_options(not-powerful-translator PRIVATE /utf-8)
endif()
