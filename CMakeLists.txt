cmake_minimum_required(VERSION 3.20)
project(AmbiWiZ VERSION 1.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

add_compile_definitions(
    WIN32_LEAN_AND_MEAN
    NOMINMAX
    UNICODE
    _UNICODE
)

if(MINGW)
    add_compile_options(-Wall -Wextra -Wpedantic)
elseif(MSVC)
    add_compile_options(/W4 /utf-8)
endif()

add_library(ambiwiz_core STATIC
    src/wiz/WizClient.cpp
    src/color/ColorAnalyzer.cpp
    src/app/Config.cpp
)

target_include_directories(ambiwiz_core PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/src
)

target_link_libraries(ambiwiz_core PUBLIC
    ws2_32
    iphlpapi
)

add_executable(AmbiWiZ WIN32
    src/main.cpp
    src/capture/ScreenCapture.cpp
    src/sync/SyncEngine.cpp
    src/ui/MainWindow.cpp
    src/ui/TrayIcon.cpp
    resources/app.rc
)

target_include_directories(AmbiWiZ PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src
    ${CMAKE_CURRENT_SOURCE_DIR}/resources
)

target_link_libraries(AmbiWiZ PRIVATE
    ambiwiz_core
    d3d11
    dxgi
    comctl32
    gdi32
    user32
    shell32
    dwmapi
    ole32
)

if(MINGW)
    target_link_options(AmbiWiZ PRIVATE
        -static
        $<$<CONFIG:Release>:-s>
    )
    target_link_options(ambiwiz_core PUBLIC
        -static
    )
endif()

enable_testing()

add_executable(ambiwiz_tests
    tests/test_core.cpp
)

target_link_libraries(ambiwiz_tests PRIVATE
    ambiwiz_core
)

if(MINGW)
    target_link_options(ambiwiz_tests PRIVATE
        -static
        $<$<CONFIG:Release>:-s>
    )
endif()

add_test(NAME core_tests COMMAND ambiwiz_tests)
