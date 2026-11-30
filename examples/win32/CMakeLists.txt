add_executable(imebridge-win32 WIN32 main.c)
target_link_libraries(imebridge-win32 PRIVATE imebridge::imebridge user32 gdi32)
if(MINGW AND CMAKE_C_COMPILER_ID STREQUAL "Clang")
    # Some Clang-based GNU toolchains accept -mwindows without selecting the PE subsystem.
    target_link_options(imebridge-win32 PRIVATE "LINKER:--subsystem,windows")
endif()
if(IME_ENABLE_WIN32_IMM32)
    target_compile_definitions(imebridge-win32 PRIVATE IME_EXAMPLE_IMM32)
endif()
if(IME_ENABLE_WIN32_TSF)
    target_compile_definitions(imebridge-win32 PRIVATE IME_EXAMPLE_TSF)
endif()

if(BUILD_SHARED_LIBS)
    add_custom_command(TARGET imebridge-win32 POST_BUILD
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different "$<TARGET_FILE:imebridge>"
            "$<TARGET_FILE_DIR:imebridge-win32>/"
        VERBATIM
    )
endif()
