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

add_executable(vitrail WIN32
  src/host/main.cpp
  src/host/app.cpp
  src/host/icon.cpp
  src/host/log.cpp
  src/host/paths.cpp
  src/host/settings.cpp
  src/host/vitrail.manifest
)
set_target_properties(vitrail PROPERTIES OUTPUT_NAME Vitrail)
target_link_libraries(vitrail PRIVATE user32 gdi32 shell32 ole32)
