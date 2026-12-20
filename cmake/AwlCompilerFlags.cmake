add_library(awl_compiler_flags INTERFACE)

target_compile_options(awl_compiler_flags INTERFACE
  -Wall
  -Wextra
  -Wpedantic
  -Wshadow
  -Wconversion
  -Wno-sign-conversion
  -Wno-unused-parameter
  -fstack-protector-strong
)

if(AWL_ENABLE_ASAN_UBSAN)
  target_compile_options(awl_compiler_flags INTERFACE
    -fsanitize=address,undefined
    -fno-omit-frame-pointer
    -fno-sanitize-recover=all
  )
  target_link_options(awl_compiler_flags INTERFACE
    -fsanitize=address,undefined
  )
endif()

if(AWL_ENABLE_TSAN)
  target_compile_options(awl_compiler_flags INTERFACE
    -fsanitize=thread
    -fno-omit-frame-pointer
  )
  target_link_options(awl_compiler_flags INTERFACE
    -fsanitize=thread
  )
endif()
