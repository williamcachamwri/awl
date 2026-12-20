add_library(awl_source STATIC
  SourceManager.cpp
)
target_include_directories(awl_source PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(awl_source PRIVATE awl_compiler_flags)
