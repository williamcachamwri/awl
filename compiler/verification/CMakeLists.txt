add_library(awl_verification STATIC
  Verifier.cpp
)
target_include_directories(awl_verification PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(awl_verification
  PUBLIC awl_sema
  PRIVATE awl_compiler_flags
)
