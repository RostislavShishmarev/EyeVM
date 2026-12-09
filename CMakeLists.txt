cmake_minimum_required(VERSION 3.25)
project(EyeVM LANGUAGES CXX)

include(CTest)
option(BUILD_BENCHMARKS "Build EyeVM benchmarks" OFF)

function(eyevm_compile_options target)
    set_target_properties(${target} PROPERTIES CXX_EXTENSIONS OFF)
    target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic -Werror)
endfunction()

add_library(eyevm_runtime
    src/errors.cpp
    src/interpreter.cpp
    src/io.cpp
    src/memory.cpp
    src/validation.cpp
    src/vm.cpp
)
target_compile_features(eyevm_runtime PUBLIC cxx_std_23)
target_include_directories(eyevm_runtime PUBLIC include)
eyevm_compile_options(eyevm_runtime)

if(BUILD_TESTING)
    function(eyevm_add_test name)
        add_executable(test_${name} tests/test_${name}.cpp)
        target_link_libraries(test_${name} PRIVATE eyevm_runtime)
        eyevm_compile_options(test_${name})
        add_test(NAME ${name} COMMAND test_${name})
        set_tests_properties(${name} PROPERTIES TIMEOUT 20)
    endfunction()
    eyevm_add_test(allocation)
    target_sources(test_allocation PRIVATE tests/allocation_fault.cpp)
    eyevm_add_test(bytecode)
    eyevm_add_test(control)
    eyevm_add_test(errors)
    eyevm_add_test(io)
    eyevm_add_test(memory)
    eyevm_add_test(random_vm)
    eyevm_add_test(vm)
endif()

if(BUILD_BENCHMARKS)
    foreach(benchmark IN ITEMS vm_bench heap_bench)
        add_executable(${benchmark} benchmarks/${benchmark}.cpp)
        target_link_libraries(${benchmark} PRIVATE eyevm_runtime)
        eyevm_compile_options(${benchmark})
    endforeach()
    target_include_directories(vm_bench PRIVATE tests)
endif()
