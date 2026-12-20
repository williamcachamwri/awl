add_executable(awl-verify
  main.cpp
)
target_link_libraries(awl-verify
  PRIVATE awl_verification awl_ownership awl_parser awl_compiler_flags
)
