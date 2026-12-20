add_executable(awlc
  main.cpp
)
target_compile_definitions(awlc PRIVATE
  AWL_LLVM_VERSION="${LLVM_PACKAGE_VERSION}"
  AWL_DEFAULT_RUNTIME_LIB="$<TARGET_FILE:awl_runtime>"
  AWL_DEFAULT_OBJC_RUNTIME_LIB="$<TARGET_FILE:awl_objc_runtime>"
)
target_link_libraries(awlc
  PRIVATE awl_codegen awl_ownership awl_verification awl_interop awl_parser awl_compiler_flags
)
add_dependencies(awlc awl_runtime awl_objc_runtime)
