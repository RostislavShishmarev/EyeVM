cmake_minimum_required(VERSION 3.25)
project(EyeVM VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

include(CTest)

option(EYEVM_BUILD_TESTS "Build the tests" ON)
option(EYEVM_BUILD_VM "Build the interpreter" ON)
option(EYEVM_SANITIZE "Build with AddressSanitizer + UndefinedBehaviorSanitizer" OFF)
option(BUILD_BENCHMARKS "Build EyeVM benchmarks" OFF)

# Общие флаги и include-каталог для всех целей проекта
add_library(eyevm_options INTERFACE)
target_compile_options(eyevm_options INTERFACE -Wall -Wextra -Wpedantic -Werror)
target_include_directories(eyevm_options INTERFACE "${CMAKE_CURRENT_SOURCE_DIR}/include")
if(EYEVM_SANITIZE)
    target_compile_options(eyevm_options INTERFACE -fsanitize=address,undefined -fno-omit-frame-pointer)
    target_link_options(eyevm_options INTERFACE -fsanitize=address,undefined)
endif()

function(eyevm_apply_options target)
    set_target_properties(${target} PROPERTIES CXX_EXTENSIONS OFF)
    target_link_libraries(${target} PRIVATE eyevm_options)
endfunction()

# --- Ошибки ---
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/src/errors.cpp")
    add_library(eyevm_errors STATIC src/errors.cpp)
    target_link_libraries(eyevm_errors PUBLIC eyevm_options)
endif()

# --- Загрузчик ---
add_library(eyevm_bytecode STATIC src/program_validation.cpp)
target_link_libraries(eyevm_bytecode PUBLIC eyevm_options)

add_library(eyevm_loader STATIC src/loader.cpp)
target_link_libraries(eyevm_loader PUBLIC eyevm_options PRIVATE eyevm_bytecode)
if(TARGET eyevm_errors)
    target_link_libraries(eyevm_loader PUBLIC eyevm_errors)
endif()

# --- Рантайм / ядро VM ---
set(EYEVM_RUNTIME_SOURCES "")
foreach(name interpreter io memory validation vm)
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/src/${name}.cpp")
        list(APPEND EYEVM_RUNTIME_SOURCES "src/${name}.cpp")
    endif()
endforeach()

set(EYEVM_HAS_VM OFF)
if(EYEVM_BUILD_VM AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/src/vm.cpp")
    add_library(eyevm_runtime STATIC ${EYEVM_RUNTIME_SOURCES})
    target_link_libraries(eyevm_runtime PUBLIC eyevm_errors PRIVATE eyevm_bytecode)
    set(EYEVM_HAS_VM ON)
endif()

# --- CLI eyevm ---
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tools/eyevm.cpp")
    add_executable(eyevm tools/eyevm.cpp)
    target_link_libraries(eyevm PRIVATE eyevm_loader)
    target_compile_definitions(eyevm PRIVATE EYEVM_VERSION="${PROJECT_VERSION}")
    if(EYEVM_HAS_VM)
        target_link_libraries(eyevm PRIVATE eyevm_runtime)
        target_compile_definitions(eyevm PRIVATE EYEVM_HAS_VM)
    endif()
endif()

# --- Компилятор eyecc (опционально) ---
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tools/eyecc.cpp")
    add_library(eyec STATIC
        src/compiler/lexer.cpp
        src/compiler/ast.cpp
        src/compiler/parser.cpp
        src/compiler/sema.cpp
        src/compiler/codegen.cpp
        src/compiler/emit.cpp
        src/compiler/compiler.cpp)
    target_link_libraries(eyec PUBLIC eyevm_errors PRIVATE eyevm_bytecode)
    target_include_directories(eyec PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
    add_executable(eyecc tools/eyecc.cpp)
    target_link_libraries(eyecc PRIVATE eyec)
endif()

# --- Тесты ---
if(EYEVM_BUILD_TESTS AND BUILD_TESTING)
    if(TARGET eyec)
        add_subdirectory(tests)
    endif()
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/loader_tests.cpp")
        add_executable(loader_tests tests/loader_tests.cpp)
        target_link_libraries(loader_tests PRIVATE eyevm_loader)
        if(TARGET eyevm_errors)
            target_link_libraries(loader_tests PRIVATE eyevm_errors)
        endif()
        add_test(NAME loader_tests COMMAND loader_tests)

    endif()

    if(EYEVM_HAS_VM)
        function(eyevm_add_test name)
            set(test_src "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_${name}.cpp")
            if(EXISTS "${test_src}")
                add_executable(test_${name} "${test_src}")
                target_link_libraries(test_${name} PRIVATE eyevm_runtime)
                add_test(NAME ${name} COMMAND test_${name})
                set_tests_properties(${name} PROPERTIES TIMEOUT 20)
            endif()
        endfunction()

        eyevm_add_test(allocation)
        if(TARGET test_allocation AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/allocation_fault.cpp")
            target_sources(test_allocation PRIVATE tests/allocation_fault.cpp tools/eyevm.cpp)
            target_include_directories(test_allocation PRIVATE tools)
            target_compile_definitions(test_allocation PRIVATE EYEVM_HAS_VM EYEVM_NO_CLI_ENTRY)
            target_link_libraries(test_allocation PRIVATE eyevm_loader)
        endif()
        eyevm_add_test(bytecode)
        eyevm_add_test(control)
        eyevm_add_test(errors)
        eyevm_add_test(io)
        eyevm_add_test(memory)
        eyevm_add_test(random_vm)
        eyevm_add_test(vm)
    endif()
    if(TARGET eyevm AND TARGET loader_tests AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_tests.sh")
        set(EYEVM_CLI_FAULT_TEST "")
        if(TARGET test_allocation)
            set(EYEVM_CLI_FAULT_TEST $<TARGET_FILE:test_allocation>)
        endif()
        add_test(NAME eyevm_cli
                 COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_tests.sh"
                         $<TARGET_FILE:eyevm> $<TARGET_FILE:loader_tests> ${EYEVM_HAS_VM} ${EYEVM_CLI_FAULT_TEST})
    endif()
endif()

# --- Бенчмарки ---
if(BUILD_BENCHMARKS AND EYEVM_HAS_VM)
    foreach(benchmark IN ITEMS vm_bench heap_bench)
        set(bench_src "${CMAKE_CURRENT_SOURCE_DIR}/benchmarks/${benchmark}.cpp")
        if(EXISTS "${bench_src}")
            add_executable(${benchmark} "${bench_src}")
            target_link_libraries(${benchmark} PRIVATE eyevm_runtime)
        endif()
    endforeach()
    if(TARGET vm_bench)
        target_include_directories(vm_bench PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/tests")
    endif()
endif()
