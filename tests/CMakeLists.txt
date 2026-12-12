if(TARGET eyec)
    add_executable(test_compiler test_compiler.cpp)
    target_link_libraries(test_compiler PRIVATE eyec)
    add_test(NAME compiler_unit COMMAND test_compiler)

    add_executable(spec_tests spec_tests.cpp)
    target_link_libraries(spec_tests PRIVATE eyec)
    add_test(NAME compiler_spec COMMAND spec_tests)
endif()

if(TARGET eyecc)
    add_test(NAME eyecc_cli
        COMMAND "${CMAKE_COMMAND}"
            "-DEYECC=$<TARGET_FILE:eyecc>"
            "-DWORK_DIR=${CMAKE_CURRENT_BINARY_DIR}/cli_work"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/cli_tests.cmake"
    )

    add_test(NAME eyecc_spec_cli
        COMMAND "${CMAKE_COMMAND}"
            "-DEYECC=$<TARGET_FILE:eyecc>"
            "-DWORK_DIR=${CMAKE_CURRENT_BINARY_DIR}/spec_cli_work"
            "-DEXAMPLES_DIR=${CMAKE_CURRENT_SOURCE_DIR}/../examples"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/spec_cli_tests.cmake"
    )
    set_tests_properties(eyecc_cli eyecc_spec_cli PROPERTIES TIMEOUT 120)
endif()
