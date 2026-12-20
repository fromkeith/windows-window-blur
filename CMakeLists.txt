cmake_minimum_required(VERSION 3.24)

project(ScreenBlur VERSION 1.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Static CRT: the built exe has no Visual C++ redistributable dependency.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

add_executable(ScreenBlur WIN32
    src/main.cpp
    src/app.cpp
    src/pane.cpp
    src/ui.cpp
    src/capture.cpp
    src/gfx.cpp
    src/settings.cpp
    src/common.cpp
    src/screenblur.rc
)

target_include_directories(ScreenBlur PRIVATE src)
target_compile_definitions(ScreenBlur PRIVATE
    UNICODE
    _UNICODE
    NOMINMAX
    WIN32_LEAN_AND_MEAN
    _WIN32_WINNT=0x0A00
    WINVER=0x0A00
)
target_compile_options(ScreenBlur PRIVATE /W4 /permissive- /utf-8 /EHsc /Zc:__cplusplus)
target_link_libraries(ScreenBlur PRIVATE
    d3d11
    dxgi
    dcomp
    d3dcompiler
    windowsapp
    gdiplus
    shcore
    shell32
    ole32
    user32
    gdi32
    advapi32
)
# The manifest is embedded as an RT_MANIFEST resource (src/screenblur.rc).
target_link_options(ScreenBlur PRIVATE /MANIFEST:NO)

if(MSVC)
    target_compile_options(ScreenBlur PRIVATE
        $<$<CONFIG:Release>:/O2 /Ob2 /DNDEBUG>
        $<$<CONFIG:Release>:/GL>
    )
    target_link_options(ScreenBlur PRIVATE
        $<$<CONFIG:Release>:/LTCG /OPT:REF /OPT:ICF>
    )
endif()

add_custom_command(TARGET ScreenBlur POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_SOURCE_DIR}/dist"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "$<TARGET_FILE:ScreenBlur>" "${CMAKE_SOURCE_DIR}/dist/ScreenBlur.exe"
    COMMENT "Copying ScreenBlur.exe to dist/"
)
