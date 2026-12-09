cmake_minimum_required(VERSION 3.25)
project(EyeVM VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

include(CTest)

option(EYEVM_BUILD_TESTS "Build the tests" ON)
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

# --- Загрузчик ---
add_library(eyevm_loader STATIC src/loader.cpp)
target_link_libraries(eyevm_loader PUBLIC eyevm_options)

# --- Рантайм / ядро VM ---
set(EYEVM_RUNTIME_SOURCES "")
foreach(name errors interpreter io memory validation vm)
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/src/${name}.cpp")
        list(APPEND EYEVM_RUNTIME_SOURCES "src/${name}.cpp")
    endif()
endforeach()

set(EYEVM_HAS_VM OFF)
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/src/vm.cpp")
    add_library(eyevm_runtime STATIC ${EYEVM_RUNTIME_SOURCES})
    target_link_libraries(eyevm_runtime PUBLIC eyevm_loader)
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
    file(GLOB EYE_COMPILER_SOURCES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/compiler/*.cpp")
    add_executable(eyecc tools/eyecc.cpp ${EYE_COMPILER_SOURCES})
    target_link_libraries(eyecc PRIVATE eyevm_options)
endif()

# --- Тесты ---
if(EYEVM_BUILD_TESTS AND BUILD_TESTING)
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/loader_tests.cpp")
        add_executable(loader_tests tests/loader_tests.cpp)
        target_link_libraries(loader_tests PRIVATE eyevm_loader)
        add_test(NAME loader_tests COMMAND loader_tests)

        if(TARGET eyevm AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_tests.sh")
            add_test(NAME eyevm_cli
                     COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_tests.sh"
                             $<TARGET_FILE:eyevm> $<TARGET_FILE:loader_tests>)
        endif()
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
            target_sources(test_allocation PRIVATE tests/allocation_fault.cpp)
        endif()
        eyevm_add_test(bytecode)
        eyevm_add_test(control)
        eyevm_add_test(errors)
        eyevm_add_test(io)
        eyevm_add_test(memory)
        eyevm_add_test(random_vm)
        eyevm_add_test(vm)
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

### Что учтено при объединении

* **Единый уровень предупреждений и санитайзеров:** `eyevm_options` задаёт `-Wall -Wextra -Wpedantic -Werror`, `include/` и опциональный `-fsanitize=address,undefined` (`EYEVM_SANITIZE=ON`) для всех целей[cite: 11].
* **Связка `eyevm_loader` и `eyevm_runtime`:** `eyevm_runtime` подключает `eyevm_loader` как `PUBLIC`, поэтому тесты VM и `eyevm` автоматически получают доступ и к заголовкам/символам загрузчика, и к рантайму[cite: 11, 12].
* **Безопасность при частичном наличии файлов:** каждый дополнительный файл (`src/validation.cpp`, `tests/test_*.cpp`, `tests/cli_tests.sh`, `benchmarks/*.cpp`) проверяется через `EXISTS` / `TARGET`, чтобы конфигурация работала как в полной сборке, так и при поэтапном слиянии веток[cite: 11, 12].

Если при конфигурации CMake или сборке появится ошибка на каком-то конкретном файле или цели — пришлите вывод команды, поправим.