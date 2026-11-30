cmake_minimum_required(VERSION 3.16)
project(DeskDrawer VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

add_executable(DeskDrawer WIN32
    src/main.cpp
    src/win_compat.cpp
    src/desktop_store.cpp
    src/renderer.cpp
    src/app_controller.cpp
    resources/resource.rc
)

target_compile_definitions(DeskDrawer PRIVATE
    UNICODE
    _UNICODE
    _WIN32_WINNT=0x0A00
    WINVER=0x0A00
    NTDDI_VERSION=0x0A000000
)

if(MSVC)
    target_compile_options(DeskDrawer PRIVATE /W4 /O2 /utf-8)
    target_link_options(DeskDrawer PRIVATE /SUBSYSTEM:WINDOWS)
    # Use dynamic UCRT (/MD) on MSVC so system DLL pages are shared and RAM stays minimal.
    set_property(TARGET DeskDrawer PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreadedDLL")
elseif(MINGW)
    target_compile_options(DeskDrawer PRIVATE -Os -Wall -Wextra -ffunction-sections -fdata-sections)
    target_link_options(DeskDrawer PRIVATE
        -municode
        -mwindows
        -s
        -Wl,--gc-sections
        -static-libgcc
        -static-libstdc++
        -Wl,-Bstatic -lwinpthread -Wl,-Bdynamic
    )
endif()

target_link_libraries(DeskDrawer PRIVATE
    gdiplus
    dwmapi
    shell32
    ole32
    shlwapi
    comctl32
    comdlg32
    psapi
    uuid
    gdi32
    user32
    advapi32
    winmm
)
