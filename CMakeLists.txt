cmake_minimum_required(VERSION 3.20)
project(sail-llvm CXX C)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED TRUE)
set(CMAKE_C_STANDARD 11)
set(CMAKE_EXPORT_COMPILE_COMMANDS TRUE)

if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE RelWithDebInfo CACHE STRING "" FORCE)
endif()

add_compile_options(-Wall -Wextra -Wno-unused-parameter -Wno-unused-function)

# oneTBB: required, taken from the distro package
# (libtbb-dev on Debian/Ubuntu, tbb-devel on Fedora).
find_package(TBB REQUIRED)

# LLVM (system find_package or source-build fallback)
include(${CMAKE_CURRENT_LIST_DIR}/cmake/LLVM.cmake)

# Sail-llvm compiler binary
add_executable(sailc
  src/main.cc
  src/driver/driver.cc
  src/driver/diag.cc
  src/driver/project_file.cc
  src/support/source_manager.cc
  src/support/intern.cc
  src/ast/lexer.cc
  src/ast/parser.cc
  src/ast/ast_dump.cc
  src/ast/canonicalize.cc
  src/sema/builtins.cc
  src/sema/type_check.cc
  src/sema/sema_dump.cc
  src/ir/sir_build.cc
  src/ir/sir_dump.cc
  src/ir/sir_int.cc
  src/ir/sir_specialize.cc
  src/codegen/lower.cc
  src/codegen/cpp_emit.cc
)
target_include_directories(sailc PRIVATE src)
target_link_libraries(sailc PRIVATE TBB::tbb sail::llvm)

# Runtime library
add_subdirectory(runtime/sail_llvm_rt)

# Tests
enable_testing()
add_subdirectory(test)
