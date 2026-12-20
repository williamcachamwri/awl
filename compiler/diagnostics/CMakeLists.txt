add_library(awl_diagnostics STATIC
  DiagnosticEngine.cpp
)
target_include_directories(awl_diagnostics PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(awl_diagnostics
  PUBLIC awl_source
  PRIVATE awl_compiler_flags
)
