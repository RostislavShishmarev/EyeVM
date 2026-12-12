cmake_minimum_required(VERSION 3.25)

# Автономные CLI-тесты eyecc. Запуск:
# cmake -DEYECC=<путь> -DWORK_DIR=<каталог> -P cli_tests.cmake

if(NOT DEFINED EYECC OR NOT DEFINED WORK_DIR)
    message(FATAL_ERROR "EYECC and WORK_DIR must be set")
endif()

file(REMOVE_RECURSE "${WORK_DIR}")
file(MAKE_DIRECTORY "${WORK_DIR}")

set(total 0)
set(failed 0)

macro(report name ok)
    math(EXPR total "${total} + 1")
    if(${ok})
        message(STATUS "PASS: ${name}")
    else()
        math(EXPR failed "${failed} + 1")
        message(STATUS "FAIL: ${name}")
    endif()
endmacro()

macro(run_eyecc)
    execute_process(
        COMMAND "${EYECC}" ${ARGN}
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
if(rc EQUAL 0 AND EXISTS "${WORK_DIR}/valid.eyeb")
    set(ok TRUE)
endif()
report("valid program compiles (exit 0)" ${ok})

set(ok FALSE)
if(EXISTS "${WORK_DIR}/valid.eyeb")
    file(READ "${WORK_DIR}/valid.eyeb" magic HEX LIMIT 4)
    if(magic STREQUAL "45594542")
        set(ok TRUE)
    endif()
endif()
report("output starts with EYEB magic" ${ok})

file(REMOVE "${WORK_DIR}/valid.eyeb")
run_eyecc("${WORK_DIR}/valid.eye")
set(ok FALSE)
if(rc EQUAL 0 AND EXISTS "${WORK_DIR}/valid.eyeb")
    set(ok TRUE)
endif()
report("default output replaces extension with .eyeb" ${ok})

# --- Ошибки компиляции: 3 ---
foreach(case syntax type undefined no_main)
    run_eyecc("${WORK_DIR}/${case}.eye" -o "${WORK_DIR}/${case}.eyeb")
    set(ok FALSE)
    if(rc EQUAL 3)
        set(ok TRUE)
    endif()
    report("compile error '${case}' returns 3" ${ok})
endforeach()

# --- Ошибки CLI: 4 ---
run_eyecc()
set(ok FALSE)
if(rc EQUAL 4)
    set(ok TRUE)
endif()
report("no arguments returns 4" ${ok})

run_eyecc("${WORK_DIR}/valid.eye" --bogus)
set(ok FALSE)
if(rc EQUAL 4)
    set(ok TRUE)
endif()
report("unknown option returns 4" ${ok})

run_eyecc("${WORK_DIR}/valid.eye" -o)
set(ok FALSE)
if(rc EQUAL 4)
    set(ok TRUE)
endif()
report("-o without value returns 4" ${ok})

run_eyecc("${WORK_DIR}/valid.eye" "${WORK_DIR}/valid.eye")
set(ok FALSE)
if(rc EQUAL 4)
    set(ok TRUE)
endif()
report("two source files returns 4" ${ok})

run_eyecc("${WORK_DIR}/absent.eye" -o "${WORK_DIR}/absent.eyeb")
set(ok FALSE)
if(rc EQUAL 4)
    set(ok TRUE)
endif()
report("missing source file returns 4" ${ok})

# --- Служебная информация ---
run_eyecc(--version)
set(ok FALSE)
if(rc EQUAL 0 AND out_text MATCHES "eyecc")
    set(ok TRUE)
endif()
report("--version returns 0 and prints version" ${ok})

run_eyecc(--help)
set(ok FALSE)
if(rc EQUAL 0 AND out_text MATCHES "Usage")
    set(ok TRUE)
endif()
report("--help returns 0 and prints usage" ${ok})

if(EXISTS "/dev/full")
    foreach(option IN ITEMS --help --version)
        execute_process(COMMAND "${EYECC}" "${option}"
            OUTPUT_FILE /dev/full ERROR_VARIABLE err_text RESULT_VARIABLE rc)
        set(ok FALSE)
        string(FIND "${err_text}" "RunIoWrite (302)" error_pos)
        if(rc STREQUAL "1" AND NOT error_pos EQUAL -1)
            set(ok TRUE)
        endif()
        report("${option} reports output failure with status 1" ${ok})
    endforeach()
endif()

# --- Диагностика ---
run_eyecc("${WORK_DIR}/multi.eye" -o "${WORK_DIR}/multi.eyeb" --keep-going)
set(ok FALSE)
if(rc EQUAL 3)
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

# Regression: every error path must emit a diagnostic with --keep-going.
file(WRITE "${WORK_DIR}/lexical.eye" "func main(): int { return @; }\n")
run_eyecc("${WORK_DIR}/lexical.eye" --keep-going -o "${WORK_DIR}/lexical.eyeb")
set(ok FALSE)
if(rc STREQUAL "3" AND err_text MATCHES "CompileSyntax")
    set(ok TRUE)
endif()
report("--keep-going reports lexical errors" ${ok})
run_eyecc("${WORK_DIR}/absent.eye" --keep-going)
set(ok FALSE)
if(rc STREQUAL "4" AND err_text MATCHES "cannot open source")
    set(ok TRUE)
endif()
report("--keep-going reports missing source" ${ok})
run_eyecc("${WORK_DIR}" --keep-going -o "${WORK_DIR}/directory.eyeb")
set(ok FALSE)
if(rc STREQUAL "4" AND err_text MATCHES "(cannot (read|open) source|I/O failure)")
    set(ok TRUE)
endif()
report("directory source fails without abort" ${ok})
run_eyecc("${WORK_DIR}/valid.eye" --keep-going -o "${WORK_DIR}/missing_dir/out.eyeb")
set(ok FALSE)
if(rc STREQUAL "4" AND err_text MATCHES "cannot open output")
    set(ok TRUE)
endif()
report("--keep-going reports output open failure" ${ok})
if(EXISTS "/dev/full")
    run_eyecc("${WORK_DIR}/valid.eye" --keep-going -o /dev/full)
    set(ok FALSE)
    if(rc STREQUAL "4" AND err_text MATCHES "failed to write")
        set(ok TRUE)
    endif()
    report("--keep-going reports write failure" ${ok})
endif()
file(WRITE "${WORK_DIR}/string_return.eye" "func f(): string {}\nfunc main(): int { return 0; }\n")
run_eyecc("${WORK_DIR}/string_return.eye")
set(ok FALSE)
if(rc STREQUAL "3" AND err_text MATCHES "string return types are not supported" AND err_text MATCHES "string_return.eye:1:[1-9][0-9]*")
    set(ok TRUE)
endif()
report("unsupported string return reports source position" ${ok})
string(REPEAT "+1" 5000 chain)
file(WRITE "${WORK_DIR}/deep.eye" "func main(): int { return 1${chain}; }\n")
run_eyecc("${WORK_DIR}/deep.eye" --keep-going)
set(ok FALSE)
if(rc STREQUAL "3" AND err_text MATCHES "nesting too deep")
    set(ok TRUE)
endif()
report("deep expression fails even with --keep-going" ${ok})

# Output must never overwrite the source, including alternate names for it.
file(WRITE "${WORK_DIR}/protected.eye" "func main(): int { return 0; }\n")
file(SHA256 "${WORK_DIR}/protected.eye" original_hash)
macro(check_same_file label target)
    run_eyecc("${WORK_DIR}/protected.eye" --keep-going -o "${target}")
    file(SHA256 "${WORK_DIR}/protected.eye" actual_hash)
    set(ok FALSE)
    if(rc STREQUAL "4" AND err_text MATCHES "source and output refer to the same file"
       AND actual_hash STREQUAL original_hash)
        set(ok TRUE)
    endif()
    report("${label}" ${ok})
endmacro()
check_same_file("same output path preserves source" "${WORK_DIR}/protected.eye")
check_same_file("alternate output path preserves source" "${WORK_DIR}/./protected.eye")
file(CREATE_LINK "${WORK_DIR}/protected.eye" "${WORK_DIR}/protected_symlink.eyeb" SYMBOLIC)
check_same_file("symbolic link output preserves source" "${WORK_DIR}/protected_symlink.eyeb")
file(CREATE_LINK "${WORK_DIR}/protected.eye" "${WORK_DIR}/protected_hardlink.eyeb")
check_same_file("hard link output preserves source" "${WORK_DIR}/protected_hardlink.eyeb")
file(COPY_FILE "${WORK_DIR}/protected.eye" "${WORK_DIR}/source.eyeb")
run_eyecc("${WORK_DIR}/source.eyeb")
file(SHA256 "${WORK_DIR}/source.eyeb" actual_hash)
set(ok FALSE)
if(rc STREQUAL "4" AND err_text MATCHES "source and output refer to the same file"
   AND actual_hash STREQUAL original_hash)
    set(ok TRUE)
endif()
report("default output cannot overwrite input with .eyeb extension" ${ok})
file(WRITE "${WORK_DIR}/separate.eyeb" "old output")
run_eyecc("${WORK_DIR}/protected.eye" -o "${WORK_DIR}/separate.eyeb")
file(READ "${WORK_DIR}/separate.eyeb" magic HEX LIMIT 4)
file(SHA256 "${WORK_DIR}/protected.eye" actual_hash)
set(ok FALSE)
if(rc STREQUAL "0" AND magic STREQUAL "45594542" AND actual_hash STREQUAL original_hash)
    set(ok TRUE)
endif()
report("separate existing output can be overwritten" ${ok})

# Codegen reports the AST location, with or without a source excerpt.
string(REPEAT "x" 1048577 oversized_string)
file(WRITE "${WORK_DIR}/oversized.eye"
    "const string S = \"${oversized_string}\";\nfunc main(): int {\n    print(S);\n    return 0;\n}\n")
run_eyecc("${WORK_DIR}/oversized.eye")
string(FIND "${err_text}" "${WORK_DIR}/oversized.eye:3:11" location_pos)
set(ok FALSE)
if(rc STREQUAL "3" AND NOT location_pos EQUAL -1
   AND err_text MATCHES "CompileType" AND err_text MATCHES "string constant exceeds 1 MiB"
   AND err_text MATCHES "print\\(S\\);" AND NOT EXISTS "${WORK_DIR}/oversized.eyeb")
    set(ok TRUE)
endif()
report("oversized string reports filename, exact position and excerpt" ${ok})
run_eyecc("${WORK_DIR}/oversized.eye" --no-debug --keep-going)
string(FIND "${err_text}" "${WORK_DIR}/oversized.eye:3:11" location_pos)
string(FIND "${err_text}" "  | " excerpt_pos)
set(ok FALSE)
if(rc STREQUAL "3" AND NOT location_pos EQUAL -1 AND excerpt_pos EQUAL -1)
    set(ok TRUE)
endif()
report("codegen position survives --no-debug and --keep-going" ${ok})

# 6699 user locals fit alone, but not with both print temporaries.
set(locals_source "func main(): int {\n    array<char, 1> a = {'X'};\n")
foreach(i RANGE 1 6698)
    string(APPEND locals_source "    int v${i};\n")
endforeach()
string(APPEND locals_source "    print(a);\n    return 0;\n}\n")
file(WRITE "${WORK_DIR}/temp_limit.eye" "${locals_source}")
run_eyecc("${WORK_DIR}/temp_limit.eye")
string(FIND "${err_text}" "${WORK_DIR}/temp_limit.eye:6701:11" location_pos)
set(ok FALSE)
if(rc STREQUAL "3" AND NOT location_pos EQUAL -1
   AND err_text MATCHES "too many locals" AND err_text MATCHES "print\\(a\\);"
   AND NOT EXISTS "${WORK_DIR}/temp_limit.eyeb")
    set(ok TRUE)
endif()
report("temporary slot limit reports print operand position" ${ok})

# Preserve tabs in the caret prefix; numeric source columns are byte-based.
file(WRITE "${WORK_DIR}/tab_diag.eye" "func main(): int {\n\t  int a = true;\n\treturn 0;\n}\n")
run_eyecc("${WORK_DIR}/tab_diag.eye")
string(FIND "${err_text}" "tab_diag.eye:2:4" tab_loc)
string(FIND "${err_text}" "  | \t  int a = true;\n  | \t  ^" tab_caret)
set(ok FALSE)
if(rc STREQUAL "3" AND NOT tab_loc EQUAL -1 AND NOT tab_caret EQUAL -1)
    set(ok TRUE)
endif()
report("tab-aligned diagnostic caret" ${ok})

message(STATUS "eyecc CLI: ${total} checks, ${failed} failed")
if(NOT failed EQUAL 0)
    message(FATAL_ERROR "eyecc CLI tests failed")
endif()
