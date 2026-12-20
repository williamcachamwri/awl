add_executable(awl-fmt
  main.cpp
)
target_link_libraries(awl-fmt
  PRIVATE awl_parser awl_compiler_flags
)
