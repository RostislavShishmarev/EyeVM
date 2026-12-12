# Автономные CLI-тесты eyecc. Запуск:
# cmake -DEYECC=<путь> -DWORK_DIR=<каталог> -P cli_tests.cmake

cmake_minimum_required(VERSION 3.25)

if(NOT DEFINED EYECC OR NOT DEFINED WORK_DIR)
    message(FATAL_ERROR "EYECC and WORK_DIR must be set")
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

file(WRITE "${WORK_DIR}/valid.eye" [==[
const int N = 5;
object Point { int x; int y; }
func sum(int a, int b): int { return a + b; }
func main(): int {
    Point p = {20, 10};
    array<int, N> arr;
    int i = 0;
    while (i < N) {
        arr[i] = sum(p.x, i);
        i = i + 1;
    }
    print(arr[0]);
    print_endl();
    print(p.y);
    print_endl();
    free(arr);
    free(p);
    return 0;
}
]==])

file(WRITE "${WORK_DIR}/syntax.eye"    "func main(): int { return 0 }\n")
file(WRITE "${WORK_DIR}/type.eye"      "func main(): int { int a = true; return 0; }\n")
file(WRITE "${WORK_DIR}/undefined.eye" "func main(): int { return x; }\n")
file(WRITE "${WORK_DIR}/no_main.eye"   "func foo(): int { return 0; }\n")
file(WRITE "${WORK_DIR}/multi.eye"     "func main(): int { int a = true; int b = false; return z; }\n")

# --- Успех ---
run_eyecc("${WORK_DIR}/valid.eye" -o "${WORK_DIR}/valid.eyeb")
set(ok FALSE)
if("${rc}" STREQUAL "0" AND EXISTS "${WORK_DIR}/valid.eyeb")
    set(ok TRUE)
endif()
report("valid program compiles (exit 0)" ${ok})

set(ok FALSE)
if(EXISTS "${WORK_DIR}/valid.eyeb")
    file(READ "${WORK_DIR}/valid.eyeb" magic LIMIT 4 HEX)
    if(magic STREQUAL "45594542")
        set(ok TRUE)
    endif()
endif()
report("output starts with EYEB magic" ${ok})

file(REMOVE "${WORK_DIR}/valid.eyeb")
run_eyecc("${WORK_DIR}/valid.eye")
set(ok FALSE)
if("${rc}" STREQUAL "0" AND EXISTS "${WORK_DIR}/valid.eyeb")
    set(ok TRUE)
endif()
report("default output replaces extension with .eyeb" ${ok})

# --- Ошибки компиляции: 3 ---
foreach(case syntax type undefined no_main)
    run_eyecc("${WORK_DIR}/${case}.eye" -o "${WORK_DIR}/${case}.eyeb")
    set(ok FALSE)
    if("${rc}" STREQUAL "3")
        set(ok TRUE)
    endif()
    report("compile error '${case}' returns 3" ${ok})
endforeach()

# --- Ошибки CLI: 4 ---
run_eyecc()
set(ok FALSE)
if("${rc}" STREQUAL "4")
    set(ok TRUE)
endif()
report("no arguments returns 4" ${ok})

run_eyecc("${WORK_DIR}/valid.eye" --bogus)
set(ok FALSE)
if("${rc}" STREQUAL "4")
    set(ok TRUE)
endif()
report("unknown option returns 4" ${ok})

run_eyecc("${WORK_DIR}/valid.eye" -o)
set(ok FALSE)
if("${rc}" STREQUAL "4")
    set(ok TRUE)
endif()
report("-o without value returns 4" ${ok})

run_eyecc("${WORK_DIR}/valid.eye" "${WORK_DIR}/valid.eye")
set(ok FALSE)
if("${rc}" STREQUAL "4")
    set(ok TRUE)
endif()
report("two source files returns 4" ${ok})

run_eyecc("${WORK_DIR}/absent.eye" -o "${WORK_DIR}/absent.eyeb")
set(ok FALSE)
if("${rc}" STREQUAL "4")
    set(ok TRUE)
endif()
report("missing source file returns 4" ${ok})

# --- Служебная информация ---
run_eyecc(--version)
string(STRIP "${out_text}" version_text)
set(ok FALSE)
if("${rc}" STREQUAL "0" AND version_text STREQUAL "eyecc 1.0.0 (EyeVM compiler, .eyeb format 1.0)")
    set(ok TRUE)
endif()
report("--version returns 0 and prints version" ${ok})

run_eyecc(--help)
set(ok FALSE)
if("${rc}" STREQUAL "0" AND out_text MATCHES "Usage")
    set(ok TRUE)
endif()
report("--help returns 0 and prints usage" ${ok})

# --- Диагностика ---
run_eyecc("${WORK_DIR}/multi.eye" -o "${WORK_DIR}/multi.eyeb" --keep-going)
set(ok FALSE)
if("${rc}" STREQUAL "3")
    string(REGEX MATCHALL "eyecc: " hits "${err_text}")
    list(LENGTH hits hits_count)
    if(hits_count GREATER_EQUAL 3)
        set(ok TRUE)
    endif()
endif()
report("--keep-going reports several diagnostics" ${ok})

run_eyecc("${WORK_DIR}/type.eye" -o "${WORK_DIR}/type.eyeb")
string(FIND "${err_text}" "  | " excerpt_pos)
set(ok FALSE)
if(NOT excerpt_pos EQUAL -1)
    set(ok TRUE)
endif()
report("debug_info adds source excerpt" ${ok})

run_eyecc("${WORK_DIR}/type.eye" -o "${WORK_DIR}/type.eyeb" --no-debug)
string(FIND "${err_text}" "  | " excerpt_pos)
set(ok FALSE)
if(excerpt_pos EQUAL -1)
    set(ok TRUE)
endif()
report("--no-debug omits source excerpt" ${ok})

message(STATUS "eyecc CLI: ${total} checks, ${failed} failed")
if(NOT failed EQUAL 0)
    message(FATAL_ERROR "eyecc CLI tests failed")
endif()
