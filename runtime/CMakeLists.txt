add_library(awl_runtime STATIC
  awl_core.c
  awl_object.c
)
target_include_directories(awl_runtime PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_options(awl_runtime PRIVATE
  -Wall
  -Wextra
  -Wpedantic
  -fstack-protector-strong
)
