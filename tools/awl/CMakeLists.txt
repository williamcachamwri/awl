add_executable(awl
  main.cpp
)
target_compile_definitions(awl PRIVATE
  AWL_LLVM_VERSION="${LLVM_PACKAGE_VERSION}"
  AWL_DEFAULT_AWLC="$<TARGET_FILE:awlc>"
)
target_link_libraries(awl PRIVATE awl_compiler_flags)
add_dependencies(awl awlc)
