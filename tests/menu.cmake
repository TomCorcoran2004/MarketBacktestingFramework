# Drive the same no-argument console entry point used by Visual Studio.
function(session name input)
    set(path "${CMAKE_CURRENT_BINARY_DIR}/${name}.txt")
    file(WRITE "${path}" "${input}")
    execute_process(COMMAND "${PROGRAM}" INPUT_FILE "${path}" TIMEOUT 30
        OUTPUT_VARIABLE output ERROR_VARIABLE output RESULT_VARIABLE status)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "${name} failed (${status})\n${output}")
    endif()
    foreach(expected IN LISTS ARGN)
        string(FIND "${output}" "${expected}" found)
        if(found EQUAL -1)
            message(FATAL_ERROR "${name} missing '${expected}'\n${output}")
        endif()
    endforeach()
endfunction()

if(HISTORICAL)
    # Recover from a bad path, reuse a quoted path, then switch datasets.
    session(menu_history [=[2
missing-directory
2
"PMData fixture"
3

4

4

1
example


4

3
1970-01-01
1970-01-02
2

4
PMData day
2
1970-01-01


0
]=] "Error:" "1970-01-01 example" "Integrity errors: 0" "Final cash: $102.914500"
        "Orders: 0" "Markets replayed: 288" "Final cash: $939.376000")
else()
    # Override cash and threshold, then verify a fresh run uses the defaults.
    session(menu_fixture [=[1
1
y
150





7


1


0
]=] "Orders: 0" "Final cash: $150.000000" "Final cash: $102.914500")
    session(menu_eof "1\n" "Strategy")
endif()
