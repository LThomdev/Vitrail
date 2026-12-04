cmake_minimum_required(VERSION 3.24)
project(Vitrail VERSION 0.1.0 LANGUAGES CXX)

if(NOT MSVC)
  message(FATAL_ERROR "Vitrail is built with MSVC (Visual Studio Build Tools).")
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
# Static CRT: no extra runtime DLLs to load, which keeps the working set small.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

add_compile_definitions(UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX _WIN32_WINNT=0x0A00 WINVER=0x0A00)
add_compile_options(/W4 /permissive- /utf-8 /Zc:__cplusplus /EHsc /MP)

# C++/WinRT headers ship with the Windows SDK.
set(VITRAIL_SDK_INCLUDE "$ENV{ProgramFiles\(x86\)}/Windows Kits/10/Include/${CMAKE_VS_WINDOWS_TARGET_PLATFORM_VERSION}")
if(NOT EXISTS "${VITRAIL_SDK_INCLUDE}/cppwinrt/winrt/base.h")
  message(FATAL_ERROR "C++/WinRT headers not found under ${VITRAIL_SDK_INCLUDE}/cppwinrt")
endif()

set(VITRAIL_SHARED
  src/shared/glass_settings.cpp
  src/shared/log.cpp
  src/shared/paths.cpp
)

# Vitrail.exe: tray host, widgets, settings. Also runs as the short-lived --inject helper.
add_executable(vitrail WIN32
  src/host/main.cpp
  src/host/app.cpp
  src/host/icon.cpp
  src/host/settings.cpp
  src/host/shell.cpp
  src/host/vitrail.manifest
  ${VITRAIL_SHARED}
)
set_target_properties(vitrail PROPERTIES OUTPUT_NAME Vitrail)
target_include_directories(vitrail PRIVATE src/shared)
target_link_libraries(vitrail PRIVATE user32 gdi32 shell32 ole32)

# VitrailTap.dll: loaded into explorer.exe by XAML Diagnostics to restyle the taskbar.
add_library(vitrail_tap SHARED
  src/tap/tap_main.cpp
  src/tap/controller.cpp
  src/tap/styler.cpp
  src/tap/tap.def
  ${VITRAIL_SHARED}
)
set_target_properties(vitrail_tap PROPERTIES OUTPUT_NAME VitrailTap)
target_include_directories(vitrail_tap PRIVATE "${VITRAIL_SDK_INCLUDE}/cppwinrt")
target_compile_options(vitrail_tap PRIVATE /bigobj)
target_link_libraries(vitrail_tap PRIVATE runtimeobject user32 ole32 oleaut32 shell32 dxguid)

add_dependencies(vitrail vitrail_tap)
