add_library(awl_parser STATIC
  Parser.cpp
)
target_include_directories(awl_parser PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(awl_parser
  PUBLIC awl_ast
  PRIVATE awl_compiler_flags
)
