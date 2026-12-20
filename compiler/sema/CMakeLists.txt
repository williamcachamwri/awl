add_library(awl_sema STATIC
  Sema.cpp
)
target_include_directories(awl_sema PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(awl_sema
  PUBLIC awl_types
  PRIVATE awl_compiler_flags
)
