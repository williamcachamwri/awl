add_executable(awl-lsp
  main.cpp
)
target_link_libraries(awl-lsp
  PRIVATE awl_ownership awl_verification awl_parser awl_compiler_flags
)
