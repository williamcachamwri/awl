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
