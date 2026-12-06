file(MAKE_DIRECTORY "${TEST_OUTPUT_DIR}")
set(stdout_path "${TEST_OUTPUT_DIR}/stdout.log")
set(stderr_path "${TEST_OUTPUT_DIR}/stderr.log")
execute_process(
    COMMAND "${APP_EXECUTABLE}" --self-test
    OUTPUT_FILE "${stdout_path}"
    ERROR_FILE "${stderr_path}"
    RESULT_VARIABLE result
    TIMEOUT 20
)
if(EXISTS "${stdout_path}")
    file(READ "${stdout_path}" stdout)
endif()
if(EXISTS "${stderr_path}")
    file(READ "${stderr_path}" stderr)
endif()
if(NOT result STREQUAL "0" OR NOT stdout MATCHES "(^|\n)AppKit self-test passed(\n|$)")
    message(FATAL_ERROR "AppKit self-test did not pass (exit: ${result}).\n${stdout}${stderr}")
endif()
message(STATUS "AppKit self-test passed")
