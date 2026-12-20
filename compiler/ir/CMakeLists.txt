add_library(awl_ir STATIC
  AwlIR.cpp
  Interpreter.cpp
)
target_include_directories(awl_ir PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(awl_ir
  PUBLIC awl_sema
  PRIVATE awl_compiler_flags
)
