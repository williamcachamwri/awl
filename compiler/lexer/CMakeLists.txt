add_library(awl_lexer STATIC
  Lexer.cpp
)
target_include_directories(awl_lexer PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(awl_lexer
  PUBLIC awl_diagnostics
  PRIVATE awl_compiler_flags
)
