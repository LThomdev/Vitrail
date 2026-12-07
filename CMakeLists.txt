cmake_minimum_required(VERSION 3.24)
project(Vitrail VERSION 0.1.0 LANGUAGES CXX RC)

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

# System monitor sources, shared by Vitrail.exe and the monitor_probe dev tool.
set(VITRAIL_MONITOR
  src/host/monitor/sampler.cpp
)
set(VITRAIL_MONITOR_LIBS gdi32 iphlpapi)

# Vitrail.exe carries both DLLs as resources, so it works on its own. Rebuilt when they change.
configure_file(src/host/vitrail.rc.in "${CMAKE_CURRENT_BINARY_DIR}/vitrail.rc.gen" @ONLY)
file(GENERATE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/$<CONFIG>/vitrail.rc" INPUT "${CMAKE_CURRENT_BINARY_DIR}/vitrail.rc.gen")
set(VITRAIL_RES "${CMAKE_CURRENT_BINARY_DIR}/vitrail.res")
add_custom_command(OUTPUT "${VITRAIL_RES}"
  COMMAND "${CMAKE_RC_COMPILER}" /nologo /c65001 "/I${VITRAIL_SDK_INCLUDE}/um" "/I${VITRAIL_SDK_INCLUDE}/shared"
          "/fo${VITRAIL_RES}" "${CMAKE_CURRENT_BINARY_DIR}/$<CONFIG>/vitrail.rc"
  DEPENDS vitrail_tap vitrail_shell "$<TARGET_FILE:vitrail_tap>" "$<TARGET_FILE:vitrail_shell>"
          "${CMAKE_CURRENT_SOURCE_DIR}/src/host/vitrail.rc.in" "${CMAKE_CURRENT_SOURCE_DIR}/src/host/vitrail.ico"
  VERBATIM)
set_source_files_properties("${VITRAIL_RES}" PROPERTIES EXTERNAL_OBJECT TRUE GENERATED TRUE)  # linked as it is

# Vitrail.exe: tray host, widgets, settings. Also runs as the short-lived --inject helper.
add_executable(vitrail WIN32
  "${VITRAIL_RES}"
  src/host/main.cpp
  src/host/app.cpp
  src/host/embedded.cpp
  src/host/flyouts.cpp
  src/host/fullscreen_bar.cpp
  src/host/icon.cpp
  src/host/settings.cpp
  src/host/settings_window.cpp
  src/host/shell.cpp
  src/host/vitrail.manifest
  src/host/clipboard/clip_capture.cpp
  src/host/clipboard/clip_panel.cpp
  src/host/clipboard/clip_pill.cpp
  src/host/clipboard/clip_store.cpp
  src/host/clipboard/clip_widget.cpp
  src/host/clipboard/clipboard_settings.cpp
  src/host/clipboard/vault.cpp
  src/host/media/audio_mixer.cpp
  src/host/media/media_panel.cpp
  src/host/media/media_pill.cpp
  src/host/media/media_session.cpp
  src/host/media/media_widget.cpp
  src/host/monitor/monitor_settings.cpp
  src/host/monitor/monitor_widget.cpp
  src/host/monitor/monitor_pill.cpp
  src/host/monitor/monitor_panel.cpp
  src/host/monitor/processes.cpp
  src/host/ui/composition.cpp
  src/host/ui/glass_window.cpp
  src/host/ui/taskbar_tracker.cpp
  src/host/ui/text.cpp
  ${VITRAIL_MONITOR}
  ${VITRAIL_SHARED}
)
set_target_properties(vitrail PROPERTIES OUTPUT_NAME Vitrail)
target_include_directories(vitrail PRIVATE src/shared "${VITRAIL_SDK_INCLUDE}/cppwinrt")
target_compile_options(vitrail PRIVATE /bigobj)
target_link_libraries(vitrail PRIVATE user32 gdi32 shell32 ole32 advapi32 dwmapi d3d11 d2d1 dwrite dxgi
  runtimeobject CoreMessaging psapi dxguid windowscodecs shcore version bcrypt crypt32 ${VITRAIL_MONITOR_LIBS})

# VitrailTap.dll: loaded into explorer.exe by XAML Diagnostics to restyle the taskbar.
add_library(vitrail_tap SHARED
  src/tap/tap_main.cpp
  src/tap/controller.cpp
  src/tap/styler.cpp
  src/tap/bar_window.cpp
  src/tap/button_effects.cpp
  src/tap/icon_loader.cpp
  src/tap/tap.def
  ${VITRAIL_SHARED}
)
set_target_properties(vitrail_tap PROPERTIES OUTPUT_NAME VitrailTap)
target_include_directories(vitrail_tap PRIVATE "${VITRAIL_SDK_INCLUDE}/cppwinrt")
target_compile_options(vitrail_tap PRIVATE /bigobj)
target_link_libraries(vitrail_tap PRIVATE runtimeobject user32 gdi32 comctl32 ole32 oleaut32 shell32 advapi32 dxguid)

# VitrailShell.dll: loaded into the Start menu and Quick Settings by a short-lived window hook, to put
# the same glass on them.
add_library(vitrail_shell SHARED
  src/shell/shell_main.cpp
  src/shell/shell_controller.cpp
  src/shell/glass_layer.cpp
  src/shell/shell.def
  ${VITRAIL_SHARED}
)
set_target_properties(vitrail_shell PROPERTIES OUTPUT_NAME VitrailShell)
target_include_directories(vitrail_shell PRIVATE "${VITRAIL_SDK_INCLUDE}/cppwinrt")
target_compile_options(vitrail_shell PRIVATE /bigobj)
target_link_libraries(vitrail_shell PRIVATE runtimeobject user32 ole32 oleaut32 shell32 advapi32 dxguid)

add_dependencies(vitrail vitrail_tap vitrail_shell)

# Dev tool: prints the monitor's samples to compare them with Task Manager.
add_executable(monitor_probe src/tools/monitor_probe.cpp ${VITRAIL_MONITOR} src/shared/log.cpp src/shared/paths.cpp)
target_include_directories(monitor_probe PRIVATE src/shared)
target_link_libraries(monitor_probe PRIVATE ${VITRAIL_MONITOR_LIBS} shell32 ole32)

# Dev tool: writes src/host/vitrail.ico from the code that draws the tray icon.
add_executable(make_icon src/tools/make_icon.cpp src/host/icon.cpp)
target_include_directories(make_icon PRIVATE src/shared)
target_link_libraries(make_icon PRIVATE user32 gdi32 ole32 windowscodecs)

# Development tool: xaml_probe.exe loads the read-only xaml_probe.dll into a shell process through XAML
# Diagnostics and writes its visual tree to %LOCALAPPDATA%\Vitrail\probe-<process>.txt.
add_library(xaml_probe_dll SHARED src/tools/xaml_probe_dll.cpp src/tools/xaml_probe.def)
set_target_properties(xaml_probe_dll PROPERTIES OUTPUT_NAME xaml_probe)
target_include_directories(xaml_probe_dll PRIVATE "${VITRAIL_SDK_INCLUDE}/cppwinrt")
target_link_libraries(xaml_probe_dll PRIVATE runtimeobject ole32 oleaut32 shell32)
add_executable(xaml_probe src/tools/xaml_probe.cpp)
target_link_libraries(xaml_probe PRIVATE ole32)
add_dependencies(xaml_probe xaml_probe_dll)
