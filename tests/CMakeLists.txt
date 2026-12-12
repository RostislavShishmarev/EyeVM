add_executable(test_compiler test_compiler.cpp)
target_link_libraries(test_compiler PRIVATE eyec)
add_test(NAME compiler_unit COMMAND test_compiler)

add_executable(spec_tests spec_tests.cpp)
target_link_libraries(spec_tests PRIVATE eyec)
add_test(NAME compiler_spec COMMAND spec_tests)

add_test(NAME eyecc_cli
    COMMAND ${CMAKE_COMMAND}
        -DEYECC=$<TARGET_FILE:eyecc>
        -DWORK_DIR=${CMAKE_CURRENT_BINARY_DIR}/cli_work
        -P ${CMAKE_CURRENT_SOURCE_DIR}/cli_tests.cmake
)

add_test(NAME eyecc_spec_cli
    COMMAND ${CMAKE_COMMAND}
        -DEYECC=$<TARGET_FILE:eyecc>
        -DWORK_DIR=${CMAKE_CURRENT_BINARY_DIR}/spec_cli_work
        -DEXAMPLES_DIR=${CMAKE_SOURCE_DIR}/examples
        -P ${CMAKE_CURRENT_SOURCE_DIR}/spec_cli_tests.cmake
)

if(TARGET eyevm AND EYEVM_HAS_VM)
    add_test(NAME compiler_integration
        COMMAND ${CMAKE_COMMAND}
            -DEYECC=$<TARGET_FILE:eyecc>
            -DEYEVM=$<TARGET_FILE:eyevm>
            -DWORK_DIR=${CMAKE_CURRENT_BINARY_DIR}/integration_work
            -DEXAMPLES_DIR=${CMAKE_SOURCE_DIR}/examples
            -P ${CMAKE_CURRENT_SOURCE_DIR}/compiler_integration.cmake)
    set_tests_properties(compiler_integration PROPERTIES TIMEOUT 120)
endif()

add_executable(test_compiler_allocation test_compiler_allocation.cpp allocation_fault.cpp
    ../tools/eyecc.cpp)
target_include_directories(test_compiler_allocation PRIVATE ../tools)
target_compile_definitions(test_compiler_allocation PRIVATE EYECC_NO_CLI_ENTRY)
target_link_libraries(test_compiler_allocation PRIVATE eyec)
add_test(NAME compiler_allocation COMMAND test_compiler_allocation)
set_tests_properties(compiler_allocation PROPERTIES TIMEOUT 30)

# Contract tests for the architect's latest language decisions.
if(TARGET eyevm AND EYEVM_HAS_VM)
    foreach(group IN ITEMS const return globals fields alias length grammar)
        add_test(NAME compiler_architect_${group}
            COMMAND ${CMAKE_COMMAND}
                -DEYECC=$<TARGET_FILE:eyecc>
                -DEYEVM=$<TARGET_FILE:eyevm>
                -DWORK_DIR=${CMAKE_CURRENT_BINARY_DIR}/architect_${group}
                -DGROUP=${group}
                -P ${CMAKE_CURRENT_SOURCE_DIR}/architect_tests.cmake)
        set_tests_properties(compiler_architect_${group} PROPERTIES TIMEOUT 120 LABELS "architect;compiler")
    endforeach()
endif()
