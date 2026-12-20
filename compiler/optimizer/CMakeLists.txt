add_library(awl_optimizer STATIC
  Optimizer.cpp
)
target_include_directories(awl_optimizer PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(awl_optimizer
  PUBLIC awl_ir
  PRIVATE awl_compiler_flags
)
