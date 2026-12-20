add_executable(awl
  main.cpp
)
target_compile_definitions(awl PRIVATE
  AWL_LLVM_VERSION="${LLVM_PACKAGE_VERSION}"
  AWL_DEFAULT_AWLC="$<TARGET_FILE:awlc>"
  AWL_DEFAULT_AWL_FMT="$<TARGET_FILE:awl-fmt>"
  AWL_DEFAULT_AWL_ABI="$<TARGET_FILE:awl-abi>"
  AWL_DEFAULT_AWL_VERIFY="$<TARGET_FILE:awl-verify>"
)
target_link_libraries(awl PRIVATE awl_compiler_flags)
add_dependencies(awl awlc awl-fmt awl-abi awl-verify)
