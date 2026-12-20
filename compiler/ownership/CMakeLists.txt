add_library(awl_ownership STATIC
  OwnershipChecker.cpp
)
target_include_directories(awl_ownership PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(awl_ownership
  PUBLIC awl_sema
  PRIVATE awl_compiler_flags
)
