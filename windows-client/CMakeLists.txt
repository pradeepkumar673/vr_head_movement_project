cmake_minimum_required(VERSION 3.20)
project(vr_head_movement_client LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_library(vr_core STATIC
    src/target_selector.cpp
    src/diagnostics.cpp
    src/wgc_capture.cpp
    src/preview_window.cpp
    src/h264_encoder.cpp
    src/webrtc_sender.cpp
    src/usb_tracking_receiver.cpp
    src/ets2_camera_bridge.cpp
)

target_include_directories(vr_core PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/include
)

target_link_libraries(vr_core PUBLIC
    d3d11
    dxgi
    dwmapi
    psapi
    mfplat
    mfuuid
    ws2_32
    ole32
    windowsapp
)

target_compile_definitions(vr_core PUBLIC
    UNICODE
    _UNICODE
    NOMINMAX
    WIN32_LEAN_AND_MEAN
)

add_executable(vr_client
    src/main.cpp
)
target_link_libraries(vr_client PRIVATE vr_core)

enable_testing()
add_executable(test_ring_buffer tests/test_ring_buffer.cpp)
target_link_libraries(test_ring_buffer PRIVATE vr_core)
add_test(NAME RingBufferTest COMMAND test_ring_buffer)

add_executable(test_encoder_and_rtp tests/test_encoder_and_rtp.cpp)
target_link_libraries(test_encoder_and_rtp PRIVATE vr_core)
add_test(NAME EncoderAndRtpTest COMMAND test_encoder_and_rtp)

add_executable(test_usb_protocol tests/test_usb_protocol.cpp)
target_link_libraries(test_usb_protocol PRIVATE vr_core)
add_test(NAME UsbProtocolTest COMMAND test_usb_protocol)

add_executable(test_ets2_bridge tests/test_ets2_bridge.cpp)
target_link_libraries(test_ets2_bridge PRIVATE vr_core)
add_test(NAME Ets2BridgeTest COMMAND test_ets2_bridge)

add_executable(test_resilience_and_perf tests/test_resilience_and_perf.cpp)
target_link_libraries(test_resilience_and_perf PRIVATE vr_core)
add_test(NAME ResiliencePerfTest COMMAND test_resilience_and_perf)
