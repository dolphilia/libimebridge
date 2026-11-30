cmake_minimum_required(VERSION 3.24)
project(libimebridge VERSION 0.1.0 LANGUAGES C)

include(GNUInstallDirs)
include(CMakePackageConfigHelpers)
include(GenerateExportHeader)

option(BUILD_SHARED_LIBS "Build a shared library" OFF)
option(IME_ENABLE_MACOS "Build the AppKit backend" ${APPLE})
option(IME_ENABLE_WIN32_IMM32 "Build the Win32 IMM32 backend" ${WIN32})
option(IME_ENABLE_WIN32_TSF "Build the experimental Win32 TSF backend" OFF)
option(IME_ENABLE_WAYLAND "Build the Wayland text-input-v3 backend" OFF)
option(IME_ENABLE_X11_XIM "Build the X11 XIM backend" OFF)
option(IME_BUILD_TESTS "Build libimebridge tests" OFF)
option(IME_BUILD_EXAMPLES "Build libimebridge examples" OFF)
option(IME_TEST_MACOS_GUI "Run the AppKit sample self-test in an interactive macOS session" OFF)

if(IME_ENABLE_MACOS AND NOT CMAKE_SYSTEM_NAME STREQUAL "Darwin")
    message(FATAL_ERROR "The AppKit backend requires macOS")
endif()
if(IME_ENABLE_WIN32_IMM32 AND NOT WIN32)
    message(FATAL_ERROR "The IMM32 backend requires Windows")
endif()
if(IME_ENABLE_WIN32_TSF AND NOT WIN32)
    message(FATAL_ERROR "The TSF backend requires Windows")
endif()
if(IME_TEST_MACOS_GUI AND NOT (IME_ENABLE_MACOS AND IME_BUILD_TESTS AND IME_BUILD_EXAMPLES))
    message(FATAL_ERROR "IME_TEST_MACOS_GUI requires IME_ENABLE_MACOS, IME_BUILD_TESTS, and IME_BUILD_EXAMPLES")
endif()

set(ime_core_sources src/core/ime.c src/core/unicode.c src/core/virtual_text.c)
add_library(imebridge ${ime_core_sources})
add_library(imebridge::imebridge ALIAS imebridge)
set_target_properties(imebridge PROPERTIES C_VISIBILITY_PRESET hidden C_EXTENSIONS OFF)
target_compile_features(imebridge PRIVATE c_std_11 INTERFACE c_std_99)
target_include_directories(imebridge
    PUBLIC
        "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>"
        "$<BUILD_INTERFACE:${CMAKE_CURRENT_BINARY_DIR}/include>"
        "$<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>"
)
generate_export_header(imebridge
    BASE_NAME IME
    EXPORT_FILE_NAME include/ime/ime_export.h
    STATIC_DEFINE IME_STATIC_DEFINE
)
if(NOT BUILD_SHARED_LIBS)
    target_compile_definitions(imebridge PUBLIC IME_STATIC_DEFINE)
endif()

if(IME_ENABLE_MACOS)
    enable_language(OBJC)
    target_sources(imebridge PRIVATE src/backends/macos/text_input_client.m)
    target_compile_definitions(imebridge PRIVATE IME_HAS_MACOS=1)
    target_compile_options(imebridge PRIVATE "$<$<COMPILE_LANGUAGE:OBJC>:-fobjc-arc>")
    set_target_properties(imebridge PROPERTIES OBJC_VISIBILITY_PRESET hidden)
    target_link_libraries(imebridge PRIVATE "$<LINK_LIBRARY:FRAMEWORK,AppKit>")
endif()

if(IME_ENABLE_WIN32_IMM32)
    target_sources(imebridge PRIVATE src/backends/win32/imm32.c)
    target_compile_definitions(imebridge PRIVATE IME_HAS_WIN32_IMM32=1)
    target_link_libraries(imebridge PRIVATE imm32 user32)
endif()

if(IME_ENABLE_WIN32_TSF)
    target_sources(imebridge PRIVATE src/backends/win32/tsf.c src/backends/win32/tsf_store.c
        src/backends/win32/tsf_lock.c)
    target_compile_definitions(imebridge PRIVATE IME_HAS_WIN32_TSF=1)
    target_link_libraries(imebridge PRIVATE ole32 user32 uuid)
endif()

if(IME_ENABLE_WAYLAND)
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(WAYLAND_CLIENT REQUIRED IMPORTED_TARGET wayland-client)
    pkg_check_modules(WAYLAND_PROTOCOLS REQUIRED wayland-protocols)
    pkg_get_variable(wayland_protocol_dir wayland-protocols pkgdatadir)
    find_program(wayland_scanner wayland-scanner REQUIRED)
    set(wayland_xml "${wayland_protocol_dir}/unstable/text-input/text-input-unstable-v3.xml")
    set(wayland_generated "${CMAKE_CURRENT_BINARY_DIR}/wayland")
    set(wayland_code "${wayland_generated}/text-input-v3.c")
    set(wayland_client_header "${wayland_generated}/text-input-v3-client.h")
    add_custom_command(OUTPUT "${wayland_client_header}" "${wayland_code}"
        COMMAND "${CMAKE_COMMAND}" -E make_directory "${wayland_generated}"
        COMMAND "${wayland_scanner}" client-header "${wayland_xml}" "${wayland_client_header}"
        COMMAND "${wayland_scanner}" private-code "${wayland_xml}" "${wayland_code}"
        DEPENDS "${wayland_xml}" VERBATIM)
    target_sources(imebridge PRIVATE src/backends/wayland/wayland.c
        src/backends/wayland/text_input_state.c "${wayland_client_header}" "${wayland_code}")
    target_include_directories(imebridge PRIVATE "${wayland_generated}")
    target_compile_definitions(imebridge PRIVATE IME_HAS_WAYLAND=1)
    target_link_libraries(imebridge PRIVATE PkgConfig::WAYLAND_CLIENT m)
endif()

if(IME_ENABLE_X11_XIM)
    find_package(X11 REQUIRED)
    target_sources(imebridge PRIVATE src/backends/x11/xim.c)
    target_compile_definitions(imebridge PRIVATE IME_HAS_X11_XIM=1)
    target_link_libraries(imebridge PUBLIC X11::X11)
endif()

install(TARGETS imebridge EXPORT imebridgeTargets)
install(FILES include/ime/ime.h include/ime/ime_types.h
    "${CMAKE_CURRENT_BINARY_DIR}/include/ime/ime_export.h"
    DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}/ime"
)
if(IME_ENABLE_MACOS)
    install(FILES include/ime/ime_macos.h DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}/ime")
endif()
if(IME_ENABLE_WIN32_IMM32)
    install(FILES include/ime/ime_win32.h DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}/ime")
endif()
if(IME_ENABLE_WIN32_TSF)
    install(FILES include/ime/ime_win32_tsf.h DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}/ime")
endif()
if(IME_ENABLE_WAYLAND)
    install(FILES include/ime/ime_wayland.h DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}/ime")
endif()
if(IME_ENABLE_X11_XIM)
    install(FILES include/ime/ime_x11.h DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}/ime")
endif()

set(ime_config_destination "${CMAKE_INSTALL_LIBDIR}/cmake/imebridge")
configure_package_config_file(cmake/imebridgeConfig.cmake.in
    "${CMAKE_CURRENT_BINARY_DIR}/imebridgeConfig.cmake"
    INSTALL_DESTINATION "${ime_config_destination}"
)
write_basic_package_version_file("${CMAKE_CURRENT_BINARY_DIR}/imebridgeConfigVersion.cmake"
    COMPATIBILITY ExactVersion
)
install(FILES "${CMAKE_CURRENT_BINARY_DIR}/imebridgeConfig.cmake"
    "${CMAKE_CURRENT_BINARY_DIR}/imebridgeConfigVersion.cmake"
    DESTINATION "${ime_config_destination}"
)
install(EXPORT imebridgeTargets NAMESPACE imebridge:: DESTINATION "${ime_config_destination}")

if(IME_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()

if(IME_BUILD_EXAMPLES AND IME_ENABLE_MACOS)
    add_subdirectory(examples/macos)
endif()
if(IME_BUILD_EXAMPLES AND (IME_ENABLE_WIN32_IMM32 OR IME_ENABLE_WIN32_TSF))
    add_subdirectory(examples/win32)
endif()
