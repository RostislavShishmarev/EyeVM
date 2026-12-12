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
    if(hits_count EQUAL 3)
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

# --- Регрессии аудита develop 8c8d884 (дефекты 5, 6, 8–11) ---
macro(expect_rejected name source code status)
    file(WRITE "${WORK_DIR}/${name}.eye" "${source}")
    file(REMOVE "${WORK_DIR}/${name}.eyeb")
    run_eyecc("${WORK_DIR}/${name}.eye" -o "${WORK_DIR}/${name}.eyeb" ${ARGN})
    set(ok FALSE)
    if("${rc}" STREQUAL "${status}" AND err_text MATCHES "\\(${code}\\)" AND
       NOT EXISTS "${WORK_DIR}/${name}.eyeb")
        set(ok TRUE)
    endif()
    report("${name} rejected with ${code}, status ${status}" ${ok})
endmacro()

foreach(flag IN ITEMS normal keep)
    set(extra "")
    if(flag STREQUAL "keep")
        set(extra --keep-going)
    endif()
    run_eyecc("${WORK_DIR}" -o "${WORK_DIR}/dir.eyeb" ${extra})
    set(ok FALSE)
    if("${rc}" STREQUAL "4" AND err_text MATCHES "regular file" AND NOT EXISTS "${WORK_DIR}/dir.eyeb")
        set(ok TRUE)
    endif()
    report("directory input (${flag})" ${ok})
endforeach()
run_eyecc("${WORK_DIR}/missing.eye" --keep-going)
set(ok FALSE)
if("${rc}" STREQUAL "4" AND err_text MATCHES "missing.eye")
    set(ok TRUE)
endif()
report("keep-going missing source diagnostic" ${ok})
expect_rejected(lex_keep "func main(): int { return @; }" 400 3 --keep-going)
expect_rejected(c_style "int main() { return 0; }" 400 3)
foreach(op IN ITEMS "&" "|" "^")
    string(HEX "${op}" op_hex)
    expect_rejected("bit_${op_hex}" "func main(): int { return 3 ${op} 1; }" 400 3)
endforeach()
expect_rejected(bit_not "func main(): int { return ~1; }" 400 3)
expect_rejected(trailing_array "func main(): int { array<int, 1> a = {1,}; return 0; }" 400 3)
expect_rejected(trailing_obj "object P { int x; } func main(): int { P p = {1,}; return 0; }" 400 3)
expect_rejected(deep_const [=[func main(): int { array<int, 1> a = {1}; const array<array<int, 1>, 1> b = {a}; b[0][0] = 42; return 0; }]=] 401 3)
expect_rejected(deep_field [=[object P { int x; } func main(): int { P p = {1}; const array<P, 1> a = {p}; a[0].x = 2; return 0; }]=] 401 3)
expect_rejected(missing_return "func main(): int { print(7); }" 401 3)
expect_rejected(partial_return "func f(bool b): int { if (b) { return 1; } } func main(): int { return f(true); }" 401 3)
expect_rejected(loop_return "func f(bool b): int { while (b) { return 1; } } func main(): int { return f(true); }" 401 3)
expect_rejected(false_return "func main(): int { if (false) { return 0; } }" 401 3)

macro(expect_accepted name source)
    file(WRITE "${WORK_DIR}/${name}.eye" "${source}")
    run_eyecc("${WORK_DIR}/${name}.eye" -o "${WORK_DIR}/${name}.eyeb")
    set(ok FALSE)
    if("${rc}" STREQUAL "0" AND EXISTS "${WORK_DIR}/${name}.eyeb")
        set(ok TRUE)
    endif()
    report("${name} accepted" ${ok})
endmacro()
expect_accepted(alias_mutable [=[func main(): int { array<int, 1> a = {1}; const array<array<int, 1>, 1> b = {a}; a[0] = 42; print(b[0][0]); free(b); free(a); return 0; }]=])
expect_accepted(two_returns "func f(bool b): int { if (b) { return 1; } else { return 2; } } func main(): int { return f(true); }")
expect_accepted(true_return "func main(): int { if (true) { return 0; } }")
expect_accepted(infinite_loop "func f(): int { while (true) {} } func main(): int { return 0; }")
expect_accepted(void_return "func f(): void {} func main(): int { f(); return 0; }")
expect_accepted(logic "func main(): int { if (true && !false || false) { return 0; } else { return 1; } }")

string(REPEAT "a" 1048577 huge)
file(WRITE "${WORK_DIR}/huge.eye" "const string S = \"${huge}\";\nfunc main(): int {\n    print(S);\n    return 0;\n}\n")
foreach(flag IN ITEMS debug no_debug)
    set(extra --keep-going)
    if(flag STREQUAL "no_debug")
        list(APPEND extra --no-debug)
    endif()
    run_eyecc("${WORK_DIR}/huge.eye" -o "${WORK_DIR}/huge.eyeb" ${extra})
    set(ok FALSE)
    if("${rc}" STREQUAL "3" AND err_text MATCHES "huge.eye:3:11" AND err_text MATCHES "string constant exceeds" AND NOT EXISTS "${WORK_DIR}/huge.eyeb")
        if(flag STREQUAL "debug" AND err_text MATCHES "print\\(S\\)")
            set(ok TRUE)
        elseif(flag STREQUAL "no_debug" AND NOT err_text MATCHES "  \\| ")
            set(ok TRUE)
        endif()
    endif()
    report("codegen source location (${flag})" ${ok})
endforeach()
# Ошибка Codegen при лимите служебных слотов (само переиспользование — отдельный дефект).
set(locals "")
foreach(i RANGE 1 6698)
    string(APPEND locals "    int x${i};\n")
endforeach()
file(WRITE "${WORK_DIR}/temps.eye" "func main(): int {\n${locals}    array<char, 1> a = {'x'};\n    print(a);\n    return 0;\n}\n")
run_eyecc("${WORK_DIR}/temps.eye" -o "${WORK_DIR}/temps.eyeb" --keep-going)
set(ok FALSE)
if("${rc}" STREQUAL "3" AND err_text MATCHES "temps.eye:6701:11" AND err_text MATCHES "too many locals" AND NOT EXISTS "${WORK_DIR}/temps.eyeb")
    set(ok TRUE)
endif()
report("codegen temporary local limit source location" ${ok})

file(WRITE "${WORK_DIR}/tab.eye" "func main(): int {\n\treturn @;\n}\n")
run_eyecc("${WORK_DIR}/tab.eye" --keep-going)
set(ok FALSE)
string(FIND "${err_text}" "  | \t       ^" caret_position)
if("${rc}" STREQUAL "3" AND err_text MATCHES "tab.eye:2:9" AND NOT caret_position EQUAL -1)
    set(ok TRUE)
endif()
report("tab-preserving diagnostic caret" ${ok})


message(STATUS "eyecc CLI: ${total} checks, ${failed} failed")
if(NOT failed EQUAL 0)
    message(FATAL_ERROR "eyecc CLI tests failed")
endif()
