file(MAKE_DIRECTORY "${TEST_OUTPUT_DIR}")
set(stdout_path "${TEST_OUTPUT_DIR}/stdout.log")
set(stderr_path "${TEST_OUTPUT_DIR}/stderr.log")
# LaunchServices creates the redirection files and rejects existing paths.
file(REMOVE "${stdout_path}" "${stderr_path}")

execute_process(
    COMMAND /usr/bin/open -n -W --stdout "${stdout_path}" --stderr "${stderr_path}"
        "${APP_BUNDLE}" --args --self-test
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
    message(FATAL_ERROR "AppKit self-test did not pass (open: ${result}).\n${stdout}${stderr}")
endif()
message(STATUS "AppKit self-test passed")
