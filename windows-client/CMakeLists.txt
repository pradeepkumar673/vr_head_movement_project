cmake_minimum_required(VERSION 3.20)
project(vr_head_movement_probe LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_executable(vr_probe
    src/main.cpp
)

target_link_libraries(vr_probe PRIVATE
    d3d11
    dxgi
    mfplat
    mfuuid
    ole32
    windowsapp
)

target_compile_definitions(vr_probe PRIVATE
    UNICODE
    _UNICODE
    NOMINMAX
    WIN32_LEAN_AND_MEAN
)
