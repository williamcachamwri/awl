cmake_minimum_required(VERSION 3.24)
project(awl VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_C_STANDARD 17)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

option(AWL_ENABLE_ASAN_UBSAN "Build with AddressSanitizer and UndefinedBehaviorSanitizer" OFF)
option(AWL_ENABLE_TSAN "Build with ThreadSanitizer" OFF)
option(AWL_ENABLE_FUZZERS "Build libFuzzer targets (requires Homebrew LLVM clang++)" OFF)
option(AWL_ENABLE_LLVM "Link LLVM 23 backend into awlc" ON)

if(AWL_ENABLE_ASAN_UBSAN AND AWL_ENABLE_TSAN)
  message(FATAL_ERROR "AWL_ENABLE_ASAN_UBSAN and AWL_ENABLE_TSAN are mutually exclusive")
endif()

include(cmake/AwlCompilerFlags.cmake)

if(AWL_ENABLE_LLVM)
  find_package(LLVM REQUIRED CONFIG)
  message(STATUS "Found LLVM ${LLVM_PACKAGE_VERSION} in ${LLVM_CMAKE_DIR}")
  if(LLVM_PACKAGE_VERSION VERSION_LESS "19.0.0")
    message(FATAL_ERROR "Awl requires LLVM >= 19.0 (found ${LLVM_PACKAGE_VERSION})")
  endif()
endif()

enable_testing()

add_subdirectory(compiler/source)
add_subdirectory(compiler/diagnostics)
add_subdirectory(compiler/lexer)
add_subdirectory(compiler/ast)
add_subdirectory(compiler/parser)
add_subdirectory(compiler/types)
add_subdirectory(compiler/sema)
add_subdirectory(tests/unit)
