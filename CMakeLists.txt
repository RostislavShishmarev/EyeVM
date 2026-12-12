cmake_minimum_required(VERSION 3.25)
project(EyeVM VERSION 1.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(EYEVM_BUILD_TESTS "Build EyeVM tests" ON)
option(EYEVM_WERROR      "Treat warnings as errors (TS 4a)" ON)

if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    add_compile_options(-Wall -Wextra -Wpedantic)
    if(EYEVM_WERROR)
        add_compile_options(-Werror)
    endif()
endif()

# --- Ветка compiler: библиотека компилятора Eye ---
add_library(eyec STATIC
    src/compiler/lexer.cpp
    src/compiler/ast.cpp
    src/compiler/parser.cpp
    src/compiler/sema.cpp
    src/compiler/codegen.cpp
    src/compiler/emit.cpp
    src/compiler/compiler.cpp
)
target_include_directories(eyec
    PUBLIC  ${CMAKE_CURRENT_SOURCE_DIR}/include
    PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src
)

# --- CLI eyecc ---
add_executable(eyecc tools/eyecc.cpp)
target_link_libraries(eyecc PRIVATE eyec)

# Ветки loader/interpreter добавят здесь свои цели (eyevm, ядро VM) при слиянии.

if(EYEVM_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()
