# Проверки eyecc на соответствие спеке + компиляция примеров.
# cmake -DEYECC=<путь> -DWORK_DIR=<каталог> -DEXAMPLES_DIR=<каталог> -P spec_cli_tests.cmake

cmake_minimum_required(VERSION 3.25)

if(NOT DEFINED EYECC OR NOT DEFINED WORK_DIR OR NOT DEFINED EXAMPLES_DIR)
    message(FATAL_ERROR "EYECC, WORK_DIR and EXAMPLES_DIR must be set")
endif()

file(REMOVE_RECURSE "${WORK_DIR}")
file(MAKE_DIRECTORY "${WORK_DIR}")

set(total 0)
set(failed 0)

function(report name passed)
    math(EXPR total "${total} + 1")
    set(total "${total}" PARENT_SCOPE)
    if(passed)
        message(STATUS "PASS: ${name}")
    else()
        math(EXPR failed "${failed} + 1")
        set(failed "${failed}" PARENT_SCOPE)
        message(STATUS "FAIL: ${name}")
    endif()
endfunction()

macro(run_eyecc)
    execute_process(
        COMMAND "${EYECC}" ${ARGN}
        TIMEOUT 15
        RESULT_VARIABLE rc
        OUTPUT_VARIABLE out_text
        ERROR_VARIABLE err_text
    )
endmacro()

macro(expect_exit name expected)
    set(ok FALSE)
    if("${rc}" STREQUAL "${expected}")
        set(ok TRUE)
    endif()
    report("${name}" ${ok})
endmacro()

# --- Примеры компилируются, файл начинается с EYEB ---
foreach(ex hello factorial arrays objects functions loops strings io
           spec_example const_wrap zero_array empty_object)
    run_eyecc("${EXAMPLES_DIR}/${ex}.eye" -o "${WORK_DIR}/${ex}.eyeb")
    set(ok FALSE)
    if("${rc}" STREQUAL "0" AND EXISTS "${WORK_DIR}/${ex}.eyeb")
        file(READ "${WORK_DIR}/${ex}.eyeb" magic LIMIT 4 HEX)
        if(magic STREQUAL "45594542")
            set(ok TRUE)
        endif()
    endif()
    report("example ${ex} compiles to EYEB" ${ok})
endforeach()

foreach(ex div_zero bad_bounds)
    run_eyecc("${EXAMPLES_DIR}/runtime_errors/${ex}.eye" -o "${WORK_DIR}/${ex}.eyeb")
    expect_exit("runtime-error example ${ex} still compiles" 0)
endforeach()

# --- Спека 7.3: ';' после '}' запрещена ---
file(WRITE "${WORK_DIR}/semi_func.eye"  "func main(): int { return 0; };\n")
file(WRITE "${WORK_DIR}/semi_obj.eye"   "object P { int x; };\nfunc main(): int { return 0; }\n")
file(WRITE "${WORK_DIR}/semi_if.eye"    "func main(): int { if (true) { return 1; }; return 0; }\n")
file(WRITE "${WORK_DIR}/semi_while.eye" "func main(): int { while (false) { return 1; }; return 0; }\n")
file(WRITE "${WORK_DIR}/semi_block.eye" "func main(): int { { return 0; }; }\n")
file(WRITE "${WORK_DIR}/empty_stmt.eye" "func main(): int { ; return 0; }\n")
file(WRITE "${WORK_DIR}/semi_top.eye"   ";\nfunc main(): int { return 0; }\n")

foreach(case semi_func semi_obj semi_if semi_while semi_block empty_stmt semi_top)
    run_eyecc("${WORK_DIR}/${case}.eye" -o "${WORK_DIR}/${case}.eyeb")
    expect_exit("';' rejected in ${case} (exit 3)" 3)
endforeach()

# --- Защита от зависания: лишняя '}' c --keep-going ---
file(WRITE "${WORK_DIR}/stray.eye" "func main(): int { return 0; } }\n")
run_eyecc("${WORK_DIR}/stray.eye" -o "${WORK_DIR}/stray.eyeb" --keep-going)
expect_exit("stray '}' with --keep-going terminates (exit 3)" 3)

# --- keep_going собирает несколько диагностик ---
file(WRITE "${WORK_DIR}/multi.eye"
     "func main(): int { int a = true; int b = false; return z; }\n")
run_eyecc("${WORK_DIR}/multi.eye" -o "${WORK_DIR}/multi.eyeb" --keep-going)
set(ok FALSE)
if("${rc}" STREQUAL "3")
    string(REGEX MATCHALL "eyecc: " hits "${err_text}")
    list(LENGTH hits hits_count)
    if(hits_count GREATER_EQUAL 3)
        set(ok TRUE)
    endif()
endif()
report("--keep-going reports >= 3 diagnostics" ${ok})

# --- Коды возврата CLI (спека 5.5) ---
run_eyecc()
expect_exit("no arguments -> 4" 4)
run_eyecc("${WORK_DIR}/multi.eye" --bogus)
expect_exit("unknown option -> 4" 4)
run_eyecc("${WORK_DIR}/multi.eye" -o)
expect_exit("-o without value -> 4" 4)
run_eyecc("${WORK_DIR}/multi.eye" "${WORK_DIR}/multi.eye")
expect_exit("two sources -> 4" 4)
run_eyecc("${WORK_DIR}/absent.eye" -o "${WORK_DIR}/absent.eyeb")
expect_exit("missing source -> 4" 4)
run_eyecc(--version)
expect_exit("--version -> 0" 0)
run_eyecc(--help)
expect_exit("--help -> 0" 0)

# --- Имя выхода по умолчанию ---
run_eyecc("${EXAMPLES_DIR}/hello.eye" -o "${WORK_DIR}/default.eyeb")
expect_exit("explicit -o works" 0)

message(STATUS "eyecc spec CLI: ${total} checks, ${failed} failed")
if(NOT failed EQUAL 0)
    message(FATAL_ERROR "eyecc spec CLI tests failed")
endif()
