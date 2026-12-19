cmake_minimum_required(VERSION 3.20)
project(KeychronBattery LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(MSVC)
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif()

add_executable(KeychronBattery WIN32
    src/main.cpp
    src/battery_monitor.cpp
    src/hid_device.cpp
    src/log.cpp
)

target_compile_definitions(KeychronBattery PRIVATE
    UNICODE
    _UNICODE
    WIN32_LEAN_AND_MEAN
    NOMINMAX
    _WIN32_WINNT=0x0A00
)

target_link_libraries(KeychronBattery PRIVATE
    user32
    gdi32
    shell32
    advapi32
    hid
    setupapi
    comctl32
)

if(MSVC)
    target_compile_options(KeychronBattery PRIVATE /W4 /permissive- /EHsc)
    set_property(DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR} PROPERTY VS_STARTUP_PROJECT KeychronBattery)
else()
    target_compile_options(KeychronBattery PRIVATE -Wall -Wextra)
    target_link_options(KeychronBattery PRIVATE -static -static-libgcc -static-libstdc++ -mwindows)
endif()
