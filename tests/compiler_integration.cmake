cmake_minimum_required(VERSION 3.25)

# Compile -> load/check -> execute, checking stdout and process status.
file(MAKE_DIRECTORY "${WORK_DIR}")

function(run_example name expected_out expected_rc expected_error input_text)
    set(src "${EXAMPLES_DIR}/${name}.eye")
    string(REPLACE "/" "_" stem "${name}")
    set(out "${WORK_DIR}/${stem}.eyeb")
    file(WRITE "${WORK_DIR}/stdin.txt" "${input_text}")
    execute_process(COMMAND "${EYECC}" "${src}" -o "${out}"
        RESULT_VARIABLE rc ERROR_VARIABLE err TIMEOUT 20)
    if(NOT "${rc}" STREQUAL "0")
        message(FATAL_ERROR "${name}: compiler failed: ${rc}: ${err}")
    endif()
    execute_process(COMMAND "${EYEVM}" check "${out}"
        RESULT_VARIABLE rc ERROR_VARIABLE err OUTPUT_QUIET TIMEOUT 20)
    if(NOT "${rc}" STREQUAL "0")
        message(FATAL_ERROR "${name}: loader failed: ${rc}: ${err}")
    endif()
    execute_process(COMMAND "${EYEVM}" run "${out}"
        INPUT_FILE "${WORK_DIR}/stdin.txt" RESULT_VARIABLE rc
        OUTPUT_VARIABLE actual ERROR_VARIABLE err TIMEOUT 20)
    if(NOT "${rc}" STREQUAL "${expected_rc}" OR NOT "${actual}" STREQUAL "${expected_out}")
        message(FATAL_ERROR "${name}: rc=${rc}, stdout=[${actual}], stderr=[${err}]")
    endif()
    if(NOT "${expected_error}" STREQUAL "")
        string(FIND "${err}" "${expected_error}" pos)
        if(pos EQUAL -1)
            message(FATAL_ERROR "${name}: missing diagnostic ${expected_error}: ${err}")
        endif()
    elseif(NOT "${err}" STREQUAL "")
        message(FATAL_ERROR "${name}: unexpected diagnostic: ${err}")
    endif()
    message(STATUS "PASS ${name}")
endfunction()

run_example(hello "Hello, Eye!\n" 0 "" "")
run_example(factorial "3628800\n" 0 "" "")
run_example(arrays "30\n" 0 "" "")
run_example(objects "11\n10\n" 0 "" "")
run_example(functions "H\n5\n" 0 "" "")
run_example(loops "10\n" 0 "" "")
run_example(strings "Hello!World\n" 0 "" "")
run_example(io "42\n \n" 0 "" "42 x")
run_example(spec_example "20\n10\n" 0 "" "")
run_example(const_wrap "-9223372036854775808\n-9223372036854775808\n" 0 "" "")
run_example(zero_array "ok\n" 0 "" "")
run_example(empty_object "ok\n" 0 "" "")
run_example(runtime_errors/div_zero "" 1 "RunDivZero (206)" "")
run_example(runtime_errors/bad_bounds "" 1 "RunArrayBounds (208)" "")
run_example(io "" 1 "RunIoEof (300)" "")
run_example(io "" 1 "RunIoFormat (301)" "abc")
run_example(io "" 1 "RunIoFormat (301)" "42x")

# Generated regression: many sequential prints use a single pair of local slots.
set(EXAMPLES_DIR "${WORK_DIR}")
string(REPEAT "print(a); " 5000 calls)
file(WRITE "${WORK_DIR}/print_reuse.eye" "func main(): int { array<char, 1> a = {'X'}; ${calls} free(a); return 0; }")
string(REPEAT "X" 5000 expected)
run_example(print_reuse "${expected}" 0 "" "")

# Different arrays, loops, branches and calls must reset the index and address.
file(WRITE "${WORK_DIR}/print_frames.eye" [==[
func echo(array<char, 2> a): array<char, 2> {
    print(a);
    return a;
}
func main(): int {
    array<char, 2> a = {'A', 'B'};
    array<char, 1> b = {'C'};
    array<char, 0> empty;
    int i = 0;
    while (i < 2) {
        print(a);
        print(empty);
        if (i == 0) { print(b); } else { print(echo(a)); }
        i = i + 1;
    }
    print(b);
    free(a);
    free(b);
    free(empty);
    return 0;
}
]==])
run_example(print_frames "ABCABABABC" 0 "" "")
