add_executable(awl-abi
  main.cpp
)
target_link_libraries(awl-abi
  PRIVATE awl_sema awl_parser awl_compiler_flags
)
