find_library(LIBCLANG_LIBRARY NAMES clang HINTS "${LLVM_LIBRARY_DIR}" REQUIRED)

add_library(awl_interop STATIC
  SdkImporter.cpp
)
target_include_directories(awl_interop PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_include_directories(awl_interop SYSTEM PRIVATE ${LLVM_INCLUDE_DIRS})
target_compile_definitions(awl_interop PRIVATE
  AWL_CLANG_RESOURCE_DIR="${LLVM_LIBRARY_DIR}/clang/${LLVM_VERSION_MAJOR}"
)
target_link_libraries(awl_interop
  PRIVATE ${LIBCLANG_LIBRARY} awl_compiler_flags
)
