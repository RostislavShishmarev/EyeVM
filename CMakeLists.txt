cmake_minimum_required(VERSION 3.25)
project(EyeVM VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

option(EYEVM_BUILD_TESTS "Build the tests" ON)
option(EYEVM_SANITIZE "Build with AddressSanitizer + UndefinedBehaviorSanitizer" OFF)

# Общие флаги и include-каталог для всех целей проекта (ТЗ, 4а)
add_library(eyevm_options INTERFACE)
target_compile_options(eyevm_options INTERFACE -Wall -Wextra -Wpedantic -Werror)
target_include_directories(eyevm_options INTERFACE "${CMAKE_CURRENT_SOURCE_DIR}/include")
if(EYEVM_SANITIZE)
    target_compile_options(eyevm_options INTERFACE -fsanitize=address,undefined -fno-omit-frame-pointer)
    target_link_options(eyevm_options INTERFACE -fsanitize=address,undefined)
endif()

# --- Загрузчик (ветка loader) -------------------------------------------------
add_library(eyevm_loader STATIC src/loader.cpp)
target_link_libraries(eyevm_loader PUBLIC eyevm_options)

# --- Ядро VM (ветка interpreter): подключается автоматически, когда появится ---
set(EYEVM_CORE_SOURCES "")
foreach(name vm interpreter memory io errors)
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/src/${name}.cpp")
        list(APPEND EYEVM_CORE_SOURCES "src/${name}.cpp")
    endif()
endforeach()

set(EYEVM_HAS_VM OFF)
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/src/vm.cpp")
    add_library(eyevm_core STATIC ${EYEVM_CORE_SOURCES})
    target_link_libraries(eyevm_core PUBLIC eyevm_loader)
    set(EYEVM_HAS_VM ON)
endif()

# --- CLI eyevm ----------------------------------------------------------------
add_executable(eyevm tools/eyevm.cpp)
target_link_libraries(eyevm PRIVATE eyevm_loader)
target_compile_definitions(eyevm PRIVATE EYEVM_VERSION="${PROJECT_VERSION}")
if(EYEVM_HAS_VM)
    target_link_libraries(eyevm PRIVATE eyevm_core)
    target_compile_definitions(eyevm PRIVATE EYEVM_HAS_VM)
endif()

# --- Компилятор eyecc (ветка compiler): заготовка, включится сама ----------------
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tools/eyecc.cpp")
    file(GLOB EYE_COMPILER_SOURCES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/compiler/*.cpp")
    add_executable(eyecc tools/eyecc.cpp ${EYE_COMPILER_SOURCES})
    target_link_libraries(eyecc PRIVATE eyevm_options)
endif()

# --- Тесты ----------------------------------------------------------------------
if(EYEVM_BUILD_TESTS AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/loader_tests.cpp")
    enable_testing()

    add_executable(loader_tests tests/loader_tests.cpp)
    target_link_libraries(loader_tests PRIVATE eyevm_loader)
    add_test(NAME loader_tests COMMAND loader_tests)

    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_tests.sh")
        add_test(NAME eyevm_cli
                 COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_tests.sh"
                         $<TARGET_FILE:eyevm> $<TARGET_FILE:loader_tests>)
    endif()
endif()