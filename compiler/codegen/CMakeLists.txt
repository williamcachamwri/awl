add_library(awl_codegen STATIC
  LlvmCodegen.cpp
  BinaryHardener.cpp
)
target_include_directories(awl_codegen PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_include_directories(awl_codegen SYSTEM PRIVATE ${LLVM_INCLUDE_DIRS})
target_compile_definitions(awl_codegen PRIVATE ${LLVM_DEFINITIONS_LIST})
target_link_libraries(awl_codegen
  PUBLIC awl_optimizer
  PRIVATE LLVM awl_compiler_flags
)
