cmake_minimum_required(VERSION 3.20)
project(EyeVM VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(MSVC)
    add_compile_options(/W4 /WX)
else()
    add_compile_options(-Wall -Wextra -Wpedantic -Werror)
endif()

add_library(eyec STATIC
    src/compiler/ast.cpp
    src/compiler/codegen.cpp
    src/compiler/compiler.cpp
    src/compiler/emit.cpp
    src/compiler/lexer.cpp
    src/compiler/parser.cpp
    src/compiler/sema.cpp
)

target_include_directories(eyec PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/include
)

add_executable(eyecc
    tools/eyecc.cpp
)

target_link_libraries(eyecc PRIVATE eyec)

if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/CMakeLists.txt")
    enable_testing()
    add_subdirectory(tests)
endif()