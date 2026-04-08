# Locate LLVM 22 for in-process codegen.
#
# Strategy:
#   1. Try find_package(LLVM 22 CONFIG) — picks up a system install or any
#      directory the user has put on CMAKE_PREFIX_PATH / LLVM_DIR.
#   2. If that fails, fall back to ExternalProject_Add: download the
#      official llvmorg-22.1.3 source tarball, build it statically inside
#      the current build directory, and link the resulting .a files.
#
# Either way, this file defines a single interface target `sail::llvm`
# that consumers add to target_link_libraries().

set(SAIL_LLVM_FALLBACK_VERSION 22.1.3)

# 1. System / user-pointed install --------------------------------------
# LLVM ships an LLVMConfigVersion.cmake that only marks itself compatible
# when the *minor* version matches exactly, so passing "22" via
# find_package(... 22 CONFIG) would reject 22.1.x. Drop the constraint
# and validate the major version ourselves below.
find_package(LLVM CONFIG QUIET)

if(LLVM_FOUND AND NOT LLVM_PACKAGE_VERSION VERSION_LESS "22")
  message(STATUS "sail: found LLVM ${LLVM_PACKAGE_VERSION} at ${LLVM_DIR}")

  llvm_map_components_to_libnames(_sail_llvm_libs
    core support irreader bitwriter bitreader
    analysis transformutils
    target mc mcparser
    ${LLVM_TARGETS_TO_BUILD}
    codegen asmprinter selectiondag
    passes
  )

  add_library(sail_llvm INTERFACE)
  target_include_directories(sail_llvm SYSTEM INTERFACE ${LLVM_INCLUDE_DIRS})
  separate_arguments(_sail_llvm_defs NATIVE_COMMAND ${LLVM_DEFINITIONS})
  target_compile_definitions(sail_llvm INTERFACE ${_sail_llvm_defs})
  target_link_libraries(sail_llvm INTERFACE ${_sail_llvm_libs})
  add_library(sail::llvm ALIAS sail_llvm)
  return()
endif()

# 2. Source-build fallback ----------------------------------------------
if(LLVM_FOUND)
  message(STATUS
    "sail: found LLVM ${LLVM_PACKAGE_VERSION} but it is older than 22; "
    "falling back to source build of llvmorg-${SAIL_LLVM_FALLBACK_VERSION}.")
else()
  message(STATUS
    "sail: LLVM 22 not found via find_package; falling back to building "
    "llvmorg-${SAIL_LLVM_FALLBACK_VERSION} from source. This is a one-time "
    "cost and gets cached under ${CMAKE_BINARY_DIR}/_deps/llvm.")
endif()

include(ExternalProject)
set(_sail_llvm_prefix  ${CMAKE_BINARY_DIR}/_deps/llvm)
set(_sail_llvm_install ${_sail_llvm_prefix}/install)
set(_sail_llvm_url
    "https://github.com/llvm/llvm-project/releases/download/llvmorg-${SAIL_LLVM_FALLBACK_VERSION}/llvm-project-${SAIL_LLVM_FALLBACK_VERSION}.src.tar.xz")

# The static lib list we link against. Order matters for static linkers:
# higher-level components first, support/demangle last. This list mirrors
# the components requested via llvm_map_components_to_libnames in the
# system path above.
set(_sail_llvm_static_libs
  LLVMPasses
  LLVMCodeGen LLVMAsmPrinter LLVMSelectionDAG
  LLVMScalarOpts LLVMInstCombine LLVMAggressiveInstCombine LLVMVectorize
  LLVMipo LLVMFrontendOpenMP LLVMFrontendOffloading
  LLVMX86CodeGen LLVMX86AsmParser LLVMX86Desc LLVMX86Disassembler LLVMX86Info
  LLVMTarget LLVMGlobalISel
  LLVMMCDisassembler LLVMMCParser LLVMMC
  LLVMBitWriter LLVMBitReader LLVMBitstreamReader
  LLVMIRReader LLVMAsmParser
  LLVMTransformUtils LLVMAnalysis
  LLVMObject LLVMTextAPI LLVMProfileData
  LLVMCore LLVMRemarks LLVMBinaryFormat
  LLVMTargetParser LLVMSupport LLVMDemangle
)
set(_sail_llvm_lib_files)
foreach(_lib ${_sail_llvm_static_libs})
  list(APPEND _sail_llvm_lib_files ${_sail_llvm_install}/lib/lib${_lib}.a)
endforeach()

ExternalProject_Add(sail_llvm_external
  URL              ${_sail_llvm_url}
  DOWNLOAD_EXTRACT_TIMESTAMP TRUE
  PREFIX           ${_sail_llvm_prefix}
  SOURCE_SUBDIR    llvm
  CMAKE_ARGS
    -DCMAKE_BUILD_TYPE=Release
    -DCMAKE_INSTALL_PREFIX=${_sail_llvm_install}
    -DLLVM_ENABLE_PROJECTS=
    -DLLVM_TARGETS_TO_BUILD=host
    -DLLVM_ENABLE_ASSERTIONS=OFF
    -DLLVM_INCLUDE_TESTS=OFF
    -DLLVM_INCLUDE_EXAMPLES=OFF
    -DLLVM_INCLUDE_BENCHMARKS=OFF
    -DLLVM_INCLUDE_DOCS=OFF
    -DLLVM_BUILD_TOOLS=OFF
    -DLLVM_BUILD_UTILS=OFF
    -DLLVM_BUILD_LLVM_DYLIB=OFF
    -DLLVM_LINK_LLVM_DYLIB=OFF
    -DBUILD_SHARED_LIBS=OFF
    -DLLVM_ENABLE_ZSTD=OFF
    -DLLVM_ENABLE_LIBXML2=OFF
    -DLLVM_ENABLE_TERMINFO=OFF
    -DLLVM_ENABLE_LIBEDIT=OFF
    -DCMAKE_C_COMPILER=${CMAKE_C_COMPILER}
    -DCMAKE_CXX_COMPILER=${CMAKE_CXX_COMPILER}
  BUILD_BYPRODUCTS ${_sail_llvm_lib_files}
  INSTALL_DIR ${_sail_llvm_install}
)

# Create an interface target that depends on the external build.
add_library(sail_llvm INTERFACE)
add_dependencies(sail_llvm sail_llvm_external)
file(MAKE_DIRECTORY ${_sail_llvm_install}/include)
target_include_directories(sail_llvm SYSTEM INTERFACE ${_sail_llvm_install}/include)
target_link_libraries(sail_llvm INTERFACE
  ${_sail_llvm_lib_files}
  z pthread dl m
)
add_library(sail::llvm ALIAS sail_llvm)
