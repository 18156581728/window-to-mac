cmake_minimum_required(VERSION 3.24)

project(GestureSystemCore VERSION 0.1.0 LANGUAGES CXX)

option(GESTURE_ENABLE_WARNINGS_AS_ERRORS "Treat compiler warnings as errors" OFF)

if(MINGW)
    # Keep locally built diagnostic tools self-contained so they can run without
    # inheriting the portable compiler's bin directory in PATH.
    add_link_options(-static)
endif()

add_library(gesture_core STATIC
    src/common/types.cpp
    src/common/gesture_detector.cpp
    src/common/page_slide.cpp
    src/common/overview_layout.cpp
    src/ptp/hid_descriptor.cpp
    src/ptp/report_decoder.cpp
    src/ptp/synaptics_report.cpp
)

target_include_directories(gesture_core
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/src/common/include
        ${CMAKE_CURRENT_SOURCE_DIR}/src/ptp/include
)

target_compile_features(gesture_core PUBLIC cxx_std_20)

if(MSVC)
    target_compile_options(gesture_core PRIVATE /W4 /permissive- /utf-8)
    if(GESTURE_ENABLE_WARNINGS_AS_ERRORS)
        target_compile_options(gesture_core PRIVATE /WX)
    endif()
else()
    target_compile_options(gesture_core PRIVATE -Wall -Wextra -Wpedantic)
    if(GESTURE_ENABLE_WARNINGS_AS_ERRORS)
        target_compile_options(gesture_core PRIVATE -Werror)
    endif()
endif()

add_executable(gesture_core_tests
    tests/test_main.cpp
)

target_link_libraries(gesture_core_tests PRIVATE gesture_core)
target_compile_features(gesture_core_tests PRIVATE cxx_std_20)

if(WIN32)
    enable_language(RC)

    add_library(gesture_platform STATIC
        src/agent/window_catalog.cpp
        src/agent/settings.cpp
        src/agent/overlays.cpp
    )

    target_include_directories(gesture_platform
        PUBLIC
            ${CMAKE_CURRENT_SOURCE_DIR}/src/agent/include
            ${CMAKE_CURRENT_SOURCE_DIR}/src/common/include
    )

    target_compile_features(gesture_platform PUBLIC cxx_std_20)
    target_compile_definitions(gesture_platform PUBLIC
        _WIN32_WINNT=0x0A00
        WINVER=0x0A00
        UNICODE
        _UNICODE
        NOMINMAX
    )
    target_link_libraries(gesture_platform PUBLIC dwmapi ole32 shell32 propsys uuid)

    add_executable(gesture_agent_inventory
        tools/agent-inventory/main.cpp
    )
    target_link_libraries(gesture_agent_inventory PRIVATE gesture_platform gesture_core)
    target_compile_features(gesture_agent_inventory PRIVATE cxx_std_20)

    add_executable(window_catalog_tests
        tests/window_catalog_tests.cpp
    )
    target_link_libraries(window_catalog_tests PRIVATE gesture_platform gesture_core)
    target_compile_features(window_catalog_tests PRIVATE cxx_std_20)
    add_test(NAME window_catalog_tests COMMAND window_catalog_tests)

    add_executable(gesture_page_preview
        tools/page-preview/main.cpp
    )
    target_link_libraries(gesture_page_preview PRIVATE gesture_platform gesture_core)
    target_compile_features(gesture_page_preview PRIVATE cxx_std_20)

    add_executable(gesture_driver_probe
        tools/driver-probe/main.cpp
    )
    target_link_libraries(gesture_driver_probe PRIVATE gesture_core)
    target_compile_features(gesture_driver_probe PRIVATE cxx_std_20)
    target_compile_definitions(gesture_driver_probe PRIVATE
        _WIN32_WINNT=0x0A00
        WINVER=0x0A00
        UNICODE
        _UNICODE
        NOMINMAX
    )

    add_executable(gesture_ptp_descriptor_probe
        tools/ptp-descriptor-probe/main.cpp
    )
    target_link_libraries(gesture_ptp_descriptor_probe PRIVATE
        gesture_core
        setupapi
        hid
    )
    target_compile_features(gesture_ptp_descriptor_probe PRIVATE cxx_std_20)
    target_compile_definitions(gesture_ptp_descriptor_probe PRIVATE
        _WIN32_WINNT=0x0A00
        WINVER=0x0A00
        UNICODE
        _UNICODE
        NOMINMAX
    )

    add_executable(gesture_raw_input_probe
        tools/raw-input-probe/main.cpp
    )
    target_link_libraries(gesture_raw_input_probe PRIVATE
        gesture_core
        user32
    )
    target_compile_features(gesture_raw_input_probe PRIVATE cxx_std_20)
    target_compile_definitions(gesture_raw_input_probe PRIVATE
        _WIN32_WINNT=0x0A00
        WINVER=0x0A00
        UNICODE
        _UNICODE
        NOMINMAX
    )

    add_executable(gesture_raw_input_agent
        tools/raw-input-agent/main.cpp
    )
    target_link_libraries(gesture_raw_input_agent PRIVATE
        gesture_core
        user32
    )
    target_compile_features(gesture_raw_input_agent PRIVATE cxx_std_20)
    target_compile_definitions(gesture_raw_input_agent PRIVATE
        _WIN32_WINNT=0x0A00
        WINVER=0x0A00
        UNICODE
        _UNICODE
        NOMINMAX
    )

    configure_file(
        assets/app-icon.rc.in
        "${CMAKE_CURRENT_BINARY_DIR}/gesture_agent_icon.rc"
        @ONLY
    )

    add_executable(gesture_agent WIN32
        tools/gesture-agent/main.cpp
        "${CMAKE_CURRENT_BINARY_DIR}/gesture_agent_icon.rc"
    )
    target_link_libraries(gesture_agent PRIVATE
        gesture_platform
        gesture_core
        user32
        gdi32
    )
    target_compile_features(gesture_agent PRIVATE cxx_std_20)
    target_compile_definitions(gesture_agent PRIVATE
        _WIN32_WINNT=0x0A00
        WINVER=0x0A00
        UNICODE
        _UNICODE
        NOMINMAX
    )

    add_executable(gesture_installer_launcher WIN32
        tools/installer/main.cpp
        "${CMAKE_CURRENT_BINARY_DIR}/gesture_agent_icon.rc"
    )
    target_link_libraries(gesture_installer_launcher PRIVATE user32)
    target_compile_features(gesture_installer_launcher PRIVATE cxx_std_20)
    target_compile_definitions(gesture_installer_launcher PRIVATE
        _WIN32_WINNT=0x0A00
        WINVER=0x0A00
        UNICODE
        _UNICODE
        NOMINMAX
    )
endif()

enable_testing()
add_test(NAME gesture_core_tests COMMAND gesture_core_tests)

