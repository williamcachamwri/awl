add_library(awl_types STATIC
  TypeSystem.cpp
)
target_include_directories(awl_types PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(awl_types
  PUBLIC awl_ast
  PRIVATE awl_compiler_flags
)
