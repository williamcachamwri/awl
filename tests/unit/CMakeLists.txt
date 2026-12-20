add_executable(awl_source_diag_test source_diag_test.cpp)
target_link_libraries(awl_source_diag_test
  PRIVATE awl_diagnostics awl_compiler_flags
)
add_test(NAME awl_source_diag_test COMMAND awl_source_diag_test)

add_executable(awl_lexer_test lexer_test.cpp)
target_link_libraries(awl_lexer_test
  PRIVATE awl_lexer awl_compiler_flags
)
add_test(NAME awl_lexer_test COMMAND awl_lexer_test)

add_executable(awl_parser_test parser_test.cpp)
target_link_libraries(awl_parser_test
  PRIVATE awl_parser awl_compiler_flags
)
add_test(NAME awl_parser_test COMMAND awl_parser_test)

add_executable(awl_sema_test sema_test.cpp)
target_link_libraries(awl_sema_test
  PRIVATE awl_sema awl_parser awl_compiler_flags
)
add_test(NAME awl_sema_test COMMAND awl_sema_test)

add_executable(awl_ir_opt_test ir_opt_test.cpp)
target_link_libraries(awl_ir_opt_test
  PRIVATE awl_optimizer awl_parser awl_compiler_flags
)
add_test(NAME awl_ir_opt_test COMMAND awl_ir_opt_test)

add_executable(awl_ownership_test ownership_test.cpp)
target_link_libraries(awl_ownership_test
  PRIVATE awl_ownership awl_parser awl_compiler_flags
)
add_test(NAME awl_ownership_test COMMAND awl_ownership_test)

add_executable(awl_runtime_arc_test runtime_arc_test.cpp)
target_link_libraries(awl_runtime_arc_test
  PRIVATE awl_runtime awl_compiler_flags
)
add_test(NAME awl_runtime_arc_test COMMAND awl_runtime_arc_test)

add_executable(awl_concurrency_test concurrency_test.cpp)
target_link_libraries(awl_concurrency_test
  PRIVATE awl_sema awl_parser awl_runtime awl_compiler_flags
)
add_test(NAME awl_concurrency_test COMMAND awl_concurrency_test)

add_executable(awl_stdlib_test stdlib_test.cpp)
target_link_libraries(awl_stdlib_test
  PRIVATE awl_runtime awl_compiler_flags
)
add_test(NAME awl_stdlib_test COMMAND awl_stdlib_test)

add_executable(awl_verification_test verification_test.cpp)
target_link_libraries(awl_verification_test
  PRIVATE awl_verification awl_parser awl_compiler_flags
)
add_test(NAME awl_verification_test COMMAND awl_verification_test)

add_executable(awl_verifier_soundness_test verifier_soundness_test.cpp)
target_link_libraries(awl_verifier_soundness_test
  PRIVATE awl_verification awl_parser awl_compiler_flags
)
add_test(NAME awl_verifier_soundness_test COMMAND awl_verifier_soundness_test)

if(AWL_ENABLE_LLVM AND APPLE)
  add_executable(awl_sdk_importer_test sdk_importer_test.cpp)
  target_link_libraries(awl_sdk_importer_test
    PRIVATE awl_interop awl_compiler_flags
  )
  add_test(NAME awl_sdk_importer_test COMMAND awl_sdk_importer_test)

  add_test(
    NAME awl_abi_and_appkit_integration
    COMMAND "${CMAKE_SOURCE_DIR}/scripts/run-abi-tests"
            "$<TARGET_FILE:awlc>"
            "$<TARGET_FILE:awl_runtime>"
            "$<TARGET_FILE:awl_objc_runtime>"
            "$<TARGET_FILE:awl-verify>"
  )

  add_test(
    NAME awl_tools_integration
    COMMAND "${CMAKE_SOURCE_DIR}/scripts/run-tools-tests"
            "$<TARGET_FILE:awl>"
            "$<TARGET_FILE:awlc>"
            "$<TARGET_FILE:awl-fmt>"
            "$<TARGET_FILE:awl-abi>"
            "$<TARGET_FILE:awl-lsp>"
  )

  add_test(
    NAME awl_compiler_regression
    COMMAND "${CMAKE_SOURCE_DIR}/scripts/run-regression-tests"
            "$<TARGET_FILE:awlc>"
            "$<TARGET_FILE:awl_runtime>"
  )

  add_test(
    NAME awl_binary_hardening_integration
    COMMAND "${CMAKE_SOURCE_DIR}/scripts/run-harden-tests"
            "$<TARGET_FILE:awl>"
            "$<TARGET_FILE:awlc>"
            "$<TARGET_FILE:awl_runtime>"
  )
endif()
