# Compile the portable core directly so internal test entry points stay private in shared builds.
add_executable(ime_core_tests test_core.c)
target_sources(ime_core_tests PRIVATE
    "${PROJECT_SOURCE_DIR}/src/core/ime.c" "${PROJECT_SOURCE_DIR}/src/core/unicode.c"
    "${PROJECT_SOURCE_DIR}/src/core/virtual_text.c"
    "${PROJECT_SOURCE_DIR}/src/backends/wayland/text_input_state.c"
    "${PROJECT_SOURCE_DIR}/src/backends/win32/tsf_lock.c")
target_include_directories(ime_core_tests PRIVATE
    "${PROJECT_SOURCE_DIR}/include" "${PROJECT_SOURCE_DIR}/src/core"
    "${PROJECT_SOURCE_DIR}/src/backends/wayland" "${PROJECT_SOURCE_DIR}/src/backends/win32"
    "${PROJECT_BINARY_DIR}/include")
target_compile_features(ime_core_tests PRIVATE c_std_11)
target_compile_definitions(ime_core_tests PRIVATE IME_STATIC_DEFINE)
if(MSVC)
    target_compile_options(ime_core_tests PRIVATE /utf-8)
endif()
add_test(NAME core COMMAND ime_core_tests)

add_executable(ime_c99_smoke test_c99.c)
set_target_properties(ime_c99_smoke PROPERTIES C_STANDARD 99 C_STANDARD_REQUIRED YES C_EXTENSIONS OFF)
target_link_libraries(ime_c99_smoke PRIVATE imebridge::imebridge)
add_test(NAME c99_smoke COMMAND ime_c99_smoke)
if(WIN32 AND BUILD_SHARED_LIBS)
    add_custom_command(TARGET ime_c99_smoke POST_BUILD
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different "$<TARGET_FILE:imebridge>"
            "$<TARGET_FILE_DIR:ime_c99_smoke>/"
        VERBATIM
    )
endif()

if(IME_ENABLE_WIN32_IMM32)
    add_executable(ime_win32_test test_win32.c)
    target_link_libraries(ime_win32_test PRIVATE imebridge::imebridge user32)
    add_test(NAME win32_messages COMMAND ime_win32_test)
    if(BUILD_SHARED_LIBS)
        add_dependencies(ime_win32_test ime_c99_smoke)
    endif()
endif()

if(WIN32)
    list(TRANSFORM ime_core_sources PREPEND "${PROJECT_SOURCE_DIR}/")
    add_executable(ime_tsf_store_test test_tsf_store.c
        "${PROJECT_SOURCE_DIR}/src/backends/win32/tsf_store.c"
        "${PROJECT_SOURCE_DIR}/src/backends/win32/tsf_lock.c"
        ${ime_core_sources})
    target_include_directories(ime_tsf_store_test PRIVATE
        "${PROJECT_SOURCE_DIR}/include" "${PROJECT_SOURCE_DIR}/src/backends/win32"
        "${PROJECT_BINARY_DIR}/include")
    target_compile_features(ime_tsf_store_test PRIVATE c_std_11)
    target_compile_definitions(ime_tsf_store_test PRIVATE IME_STATIC_DEFINE)
    target_link_libraries(ime_tsf_store_test PRIVATE user32 ole32 uuid)
    add_test(NAME tsf_text_store COMMAND ime_tsf_store_test)
endif()

if(IME_ENABLE_WIN32_TSF)
    add_executable(ime_tsf_backend_test test_tsf_backend.c)
    target_link_libraries(ime_tsf_backend_test PRIVATE imebridge::imebridge user32)
    add_test(NAME tsf_backend COMMAND ime_tsf_backend_test)
    if(BUILD_SHARED_LIBS)
        add_dependencies(ime_tsf_backend_test ime_c99_smoke)
    endif()
endif()

if(IME_ENABLE_WAYLAND)
    pkg_check_modules(WAYLAND_SERVER REQUIRED IMPORTED_TARGET wayland-server)
    set(server_header "${CMAKE_CURRENT_BINARY_DIR}/text-input-v3-server.h")
    set(server_code "${CMAKE_CURRENT_BINARY_DIR}/text-input-v3-server.c")
    add_custom_command(OUTPUT "${server_header}" "${server_code}"
        COMMAND "${wayland_scanner}" server-header "${wayland_xml}" "${server_header}"
        COMMAND "${wayland_scanner}" private-code "${wayland_xml}" "${server_code}"
        DEPENDS "${wayland_xml}" VERBATIM)
    add_executable(ime_wayland_test test_wayland.c "${server_header}" "${server_code}")
    target_include_directories(ime_wayland_test PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
    target_link_libraries(ime_wayland_test PRIVATE imebridge::imebridge
        PkgConfig::WAYLAND_CLIENT PkgConfig::WAYLAND_SERVER)
    add_test(NAME wayland_protocol COMMAND ime_wayland_test)
    set_tests_properties(wayland_protocol PROPERTIES TIMEOUT 10)
endif()

if(IME_ENABLE_X11_XIM)
    add_executable(ime_x11_test test_x11.c)
    target_link_libraries(ime_x11_test PRIVATE imebridge::imebridge)
    find_program(xvfb_run xvfb-run)
    find_program(xauth xauth)
    if(xvfb_run AND xauth)
        add_test(NAME x11_events COMMAND "${xvfb_run}" -a $<TARGET_FILE:ime_x11_test>)
        set_tests_properties(x11_events PROPERTIES TIMEOUT 15
            ENVIRONMENT "LC_ALL=C.UTF-8;XMODIFIERS=@im=none")
    endif()
endif()
