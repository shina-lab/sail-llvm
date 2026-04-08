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

# oneTBB from local checkout
include(FetchContent)
set(TBB_TEST OFF CACHE BOOL "" FORCE)
set(TBB_EXAMPLES OFF CACHE BOOL "" FORCE)
set(TBB_STRICT OFF CACHE BOOL "" FORCE)
FetchContent_Declare(TBB SOURCE_DIR /home/ruiu/oneTBB)
FetchContent_MakeAvailable(TBB)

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
  src/sema/type_check.cc
  src/ir/sir_build.cc
  src/codegen/lower.cc
)
target_include_directories(sailc PRIVATE src)
target_link_libraries(sailc PRIVATE TBB::tbb sail::llvm)

# Runtime library
add_subdirectory(runtime/sail_llvm_rt)

# Tests
enable_testing()
add_subdirectory(test)
