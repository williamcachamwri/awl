add_library(awl_runtime STATIC
  awl_core.c
  awl_object.c
  awl_concurrency.c
  awl_stdlib.c
  awl_harden.c
)
target_include_directories(awl_runtime PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_options(awl_runtime PRIVATE
  -Wall
  -Wextra
  -Wpedantic
  -fstack-protector-strong
)

if(APPLE)
  enable_language(OBJCXX)
  add_library(awl_objc_runtime STATIC
    awl_objc.mm
  )
  target_include_directories(awl_objc_runtime PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
  target_compile_options(awl_objc_runtime PRIVATE
    -fno-objc-arc
    -Wall
    -Wextra
    -fstack-protector-strong
  )
endif()
