add_executable(imebridge-macos MACOSX_BUNDLE main.m)
target_compile_options(imebridge-macos PRIVATE -fobjc-arc)
target_link_libraries(imebridge-macos PRIVATE imebridge::imebridge "$<LINK_LIBRARY:FRAMEWORK,AppKit>")
set_target_properties(imebridge-macos PROPERTIES
    MACOSX_BUNDLE_BUNDLE_NAME "IME Bridge Example"
    MACOSX_BUNDLE_GUI_IDENTIFIER "org.libimebridge.example"
)

if(BUILD_SHARED_LIBS)
    set_target_properties(imebridge-macos PROPERTIES
        BUILD_WITH_INSTALL_RPATH YES
        INSTALL_RPATH "@loader_path/../Frameworks"
    )
    add_custom_command(TARGET imebridge-macos POST_BUILD
        COMMAND "${CMAKE_COMMAND}" -E make_directory
            "$<TARGET_BUNDLE_DIR:imebridge-macos>/Contents/Frameworks"
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different "$<TARGET_FILE:imebridge>"
            "$<TARGET_BUNDLE_DIR:imebridge-macos>/Contents/Frameworks/"
        VERBATIM
    )
endif()

if(IME_TEST_MACOS_GUI)
    add_test(NAME appkit
        COMMAND "${CMAKE_COMMAND}"
            "-DAPP_BUNDLE=$<TARGET_BUNDLE_DIR:imebridge-macos>"
            "-DTEST_OUTPUT_DIR=${CMAKE_CURRENT_BINARY_DIR}/self-test"
            -P "${PROJECT_SOURCE_DIR}/tests/run_macos_self_test.cmake"
    )
    set_tests_properties(appkit PROPERTIES LABELS "gui" RUN_SERIAL TRUE TIMEOUT 25)
endif()
