execute_process(COMMAND "${REPLAY}" INPUT_FILE "${EXAMPLE}"
    OUTPUT_VARIABLE actual RESULT_VARIABLE status)
if(NOT status EQUAL 0)
    message(FATAL_ERROR "Replay exited with ${status}")
endif()
set(expected "result 0 6\nresult 0 4\nresult 0 8\ntrade 1 4 101 6\ntrade 2 4 101 2\nresult 0 0\nresult 0 5\nbid 100 5 1\nask 101 2 1\nspread 1\n")
if(NOT actual STREQUAL expected)
    message(FATAL_ERROR "Unexpected replay output:\n${actual}")
endif()
file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/replay-gap.txt" "1 limit 1 sell 101 3\n3 show\n")
execute_process(COMMAND "${REPLAY}" --sequenced
    INPUT_FILE "${CMAKE_CURRENT_BINARY_DIR}/replay-gap.txt"
    RESULT_VARIABLE gap_status ERROR_VARIABLE gap_error)
if(NOT gap_status EQUAL 2 OR NOT gap_error MATCHES "expected 2")
    message(FATAL_ERROR "A sequence gap was not rejected")
endif()
