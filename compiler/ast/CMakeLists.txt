add_library(awl_ast STATIC
  AstPrinter.cpp
)
target_include_directories(awl_ast PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(awl_ast
  PUBLIC awl_lexer
  PRIVATE awl_compiler_flags
)
