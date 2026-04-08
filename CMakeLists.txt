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

# oneTBB: prefer a system install (libtbb-dev on Debian/Ubuntu, tbb-devel
# on Fedora). Falls back to building from a local oneTBB source checkout
# if find_package can't locate one. The fallback path is intentionally
# unusual — most contributors should just install the distro package.
find_package(TBB QUIET)
if(NOT TBB_FOUND)
  set(SAIL_LOCAL_TBB_SRC "/home/ruiu/oneTBB" CACHE PATH
      "Path to a local oneTBB source checkout used when no system TBB is installed")
  if(NOT EXISTS "${SAIL_LOCAL_TBB_SRC}/CMakeLists.txt")
    message(FATAL_ERROR
      "sail: TBB not found. Install the system package "
      "(e.g. `sudo apt install libtbb-dev`) or set "
      "-DSAIL_LOCAL_TBB_SRC=/path/to/oneTBB.")
  endif()
  message(STATUS "sail: building oneTBB from ${SAIL_LOCAL_TBB_SRC}")
  include(FetchContent)
  set(TBB_TEST OFF CACHE BOOL "" FORCE)
  set(TBB_EXAMPLES OFF CACHE BOOL "" FORCE)
  set(TBB_STRICT OFF CACHE BOOL "" FORCE)
  FetchContent_Declare(TBB SOURCE_DIR ${SAIL_LOCAL_TBB_SRC})
  FetchContent_MakeAvailable(TBB)
else()
  message(STATUS "sail: using system TBB ${TBB_VERSION}")
endif()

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
