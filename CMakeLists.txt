cmake_minimum_required(VERSION 3.20)
project(Videsk VERSION 1.0.0 LANGUAGES CXX RC)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")
set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib")

set(VIDESK_DIST_DIR "${CMAKE_SOURCE_DIR}/dist")
file(MAKE_DIRECTORY "${VIDESK_DIST_DIR}")

function(videsk_apply_common_flags target)
    target_include_directories(${target} PUBLIC
        "${CMAKE_SOURCE_DIR}/src"
        "${CMAKE_SOURCE_DIR}/resources"
    )
    target_compile_options(${target} PRIVATE
        -Wall
        -Wextra
        -Wno-unused-parameter
        -Wno-missing-field-initializers
        $<$<CONFIG:Release>:-O2 -DNDEBUG -ffunction-sections -fdata-sections>
    )
endfunction()

function(videsk_apply_static_link target is_gui)
    target_link_options(${target} PRIVATE
        -static
        -static-libgcc
        -static-libstdc++
        $<$<CONFIG:Release>:-Wl,--gc-sections -s>
    )
    if(is_gui)
        target_link_options(${target} PRIVATE -municode -mwindows)
    endif()
endfunction()

set(VIDESK_WIN_LIBS
    user32
    gdi32
    shell32
    ole32
    oleaut32
    uuid
    shlwapi
    advapi32
    dwmapi
    dcomp
    d3d11
    dxgi
    mfplat
    mf
    mfuuid
    mfreadwrite
    dxguid
    wtsapi32
    psapi
    powrprof
)

# --- Common library ---
add_library(videsk_common STATIC
    src/common/logger.cpp
    src/common/config.cpp
    src/common/monitors.cpp
    src/common/startup.cpp
    src/common/ipc.cpp
)
videsk_apply_common_flags(videsk_common)
target_link_libraries(videsk_common PUBLIC ${VIDESK_WIN_LIBS})

# --- Engine library ---
add_library(videsk_engine STATIC
    src/engine/playback_policy.cpp
    src/engine/system_monitor.cpp
    src/engine/d3d_device.cpp
    src/engine/video_decoder.cpp
    src/engine/desktop_host.cpp
    src/engine/tray_icon.cpp
    src/engine/engine_app.cpp
)
videsk_apply_common_flags(videsk_engine)
target_link_libraries(videsk_engine PUBLIC videsk_common)

# --- UI library ---
add_library(videsk_ui STATIC
    src/ui/glass_renderer.cpp
    src/ui/controls.cpp
    src/ui/preview_host.cpp
    src/ui/ui_app.cpp
)
videsk_apply_common_flags(videsk_ui)
target_link_libraries(videsk_ui PUBLIC videsk_engine)

# --- Main Videsk executable (UI + --engine + CLI) ---
add_executable(Videsk WIN32
    src/main.cpp
    resources/videsk.rc
)
videsk_apply_common_flags(Videsk)
videsk_apply_static_link(Videsk TRUE)
target_link_libraries(Videsk PRIVATE videsk_ui)
add_custom_command(TARGET Videsk POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "$<TARGET_FILE:Videsk>" "${VIDESK_DIST_DIR}/Videsk.exe"
)

# --- Native Windows Installer / Uninstaller ---
set(VIDESK_EXE_PATH "${CMAKE_BINARY_DIR}/Videsk.exe")
configure_file(
    "${CMAKE_SOURCE_DIR}/resources/setup.rc.in"
    "${CMAKE_BINARY_DIR}/setup.rc"
    @ONLY
)
set_source_files_properties("${CMAKE_BINARY_DIR}/setup.rc" PROPERTIES
    OBJECT_DEPENDS "${CMAKE_BINARY_DIR}/Videsk.exe"
)
add_executable(VideskSetup WIN32
    src/installer/setup_main.cpp
    "${CMAKE_BINARY_DIR}/setup.rc"
)
videsk_apply_common_flags(VideskSetup)
videsk_apply_static_link(VideskSetup TRUE)
target_link_libraries(VideskSetup PRIVATE videsk_common d2d1 dwrite)
add_dependencies(VideskSetup Videsk)
add_custom_command(TARGET VideskSetup POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "$<TARGET_FILE:VideskSetup>" "${VIDESK_DIST_DIR}/VideskSetup.exe"
)

# --- Automated Unit & Hardware Decode Tests ---
add_executable(videsk_tests
    tests/test_main.cpp
    tests/test_scaling.cpp
    tests/test_config.cpp
    tests/test_monitors.cpp
    tests/test_ipc.cpp
    tests/test_playback_policy.cpp
    tests/test_video_decoder.cpp
)
videsk_apply_common_flags(videsk_tests)
videsk_apply_static_link(videsk_tests FALSE)
target_link_libraries(videsk_tests PRIVATE videsk_engine)
