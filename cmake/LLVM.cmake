# Locate LLVM 22 for in-process codegen.
#
# Strategy (in order — first match wins):
#   1. If a previous configure already installed the source-build fallback
#      under ${CMAKE_BINARY_DIR}/_deps/llvm/install, use it directly.
#      This must come before any other find_package call: see the long
#      comment on the imported-target poisoning issue below.
#   2. Try find_package(LLVM 22 CONFIG) — picks up a system install or any
#      directory the user has put on CMAKE_PREFIX_PATH / LLVM_DIR.
#   3. If that fails, download and build llvmorg-22.1.3 from source at
#      *configure* time (so its installed LLVMConfig.cmake is available
#      for find_package), and then use the same find_package path.
#
# Either way, this file defines a single interface target `sail::llvm`
# that consumers add to target_link_libraries(). The component list is
# resolved via llvm_map_components_to_libnames so the static-link order
# and transitive dependency closure are always correct.

set(SAIL_LLVM_FALLBACK_VERSION 22.1.3)

set(_sail_llvm_components
  core support irreader bitwriter bitreader
  analysis transformutils
  target mc mcparser object
  x86codegen x86asmparser x86desc x86disassembler x86info
  codegen asmprinter selectiondag
  passes
)

function(_sail_define_llvm_target)
  llvm_map_components_to_libnames(_sail_llvm_libs ${_sail_llvm_components})
  add_library(sail_llvm INTERFACE)
  target_include_directories(sail_llvm SYSTEM INTERFACE ${LLVM_INCLUDE_DIRS})
  separate_arguments(_sail_llvm_defs NATIVE_COMMAND ${LLVM_DEFINITIONS})
  target_compile_definitions(sail_llvm INTERFACE ${_sail_llvm_defs})
  # Wrap the LLVM static libs in --start-group/--end-group so the linker
  # can resolve back-references between archives (e.g. LLVMCore -> earlier
  # libs that were already scanned). Without this, single-pass static
  # linking fails because llvm_map_components_to_libnames orders components
  # topologically but archive cross-references are not strictly DAG-shaped.
  target_link_libraries(sail_llvm INTERFACE
    -Wl,--start-group ${_sail_llvm_libs} -Wl,--end-group)
  add_library(sail::llvm ALIAS sail_llvm)
endfunction()

# Paths for the source-build fallback. Defined up front so we can check
# whether a previous configure already populated the local install before
# touching find_package at all (see below).
set(_sail_llvm_prefix    ${CMAKE_BINARY_DIR}/_deps/llvm)
set(_sail_llvm_src       ${_sail_llvm_prefix}/src)
set(_sail_llvm_build     ${_sail_llvm_prefix}/build)
set(_sail_llvm_install   ${_sail_llvm_prefix}/install)
set(_sail_llvm_tarball   ${_sail_llvm_prefix}/llvm-project-${SAIL_LLVM_FALLBACK_VERSION}.src.tar.xz)
set(_sail_llvm_url
    "https://github.com/llvm/llvm-project/releases/download/llvmorg-${SAIL_LLVM_FALLBACK_VERSION}/llvm-project-${SAIL_LLVM_FALLBACK_VERSION}.src.tar.xz")
set(_sail_llvm_cmake_dir ${_sail_llvm_install}/lib/cmake/llvm)

# 1. Cached local fallback build --------------------------------------
# If a previous configure already built and installed LLVM under
# ${_sail_llvm_prefix}, prefer it unconditionally and skip any system
# find_package. This is critical: LLVMConfig.cmake guards its imported
# targets with `if(NOT TARGET LLVMCore)`, so if we let find_package see
# a system LLVM first, the imported targets bake in the system paths
# and a *later* find_package(... PATHS local) call cannot replace them
# — only the plain variables (LLVM_INCLUDE_DIRS etc.) get updated.
# That mismatch produces builds where headers come from the local
# install but the link line points at the system libs.
if(EXISTS ${_sail_llvm_cmake_dir}/LLVMConfig.cmake)
  find_package(LLVM CONFIG REQUIRED PATHS ${_sail_llvm_cmake_dir} NO_DEFAULT_PATH)
  message(STATUS "using cached fallback LLVM ${LLVM_PACKAGE_VERSION} at ${LLVM_DIR}")
  _sail_define_llvm_target()
  return()
endif()

# 2. System / user-pointed install ------------------------------------
# Look for the versioned llvm-config-22 binary rather than calling
# find_package: a find_package call against an incompatible install
# would create global imported targets (LLVMCore etc.) baked to the
# wrong paths, and a later find_package against our local source build
# cannot replace them — LLVMConfig.cmake guards target creation with
# `if(NOT TARGET ...)`, so only the plain variables get updated and the
# link line ends up pointing at the wrong libs (see the long comment on
# step 1). The versioned llvm-config-22 only exists when LLVM 22 is
# installed, so its presence alone tells us the install is compatible
# without any side effects on our scope.
find_program(_sail_llvm_config NAMES llvm-config-22)
if(_sail_llvm_config)
  execute_process(COMMAND ${_sail_llvm_config} --cmakedir
    OUTPUT_VARIABLE _sail_sys_cmakedir OUTPUT_STRIP_TRAILING_WHITESPACE)
  find_package(LLVM CONFIG REQUIRED PATHS ${_sail_sys_cmakedir} NO_DEFAULT_PATH)
  message(STATUS "found LLVM ${LLVM_PACKAGE_VERSION} at ${LLVM_DIR}")
  _sail_define_llvm_target()
  return()
endif()

# 3. Source-build fallback (configure-time) ---------------------------
message(STATUS
  "llvm-config-22 not found on PATH; falling back to building "
  "llvmorg-${SAIL_LLVM_FALLBACK_VERSION} from source. This is a one-time "
  "cost and gets cached under ${CMAKE_BINARY_DIR}/_deps/llvm.")

file(MAKE_DIRECTORY ${_sail_llvm_prefix})

# 2a. Download tarball if missing.
if(NOT EXISTS ${_sail_llvm_tarball})
  message(STATUS "downloading ${_sail_llvm_url}")
  file(DOWNLOAD ${_sail_llvm_url} ${_sail_llvm_tarball}
    SHOW_PROGRESS
    STATUS _sail_dl_status)
  list(GET _sail_dl_status 0 _sail_dl_code)
  if(NOT _sail_dl_code EQUAL 0)
    file(REMOVE ${_sail_llvm_tarball})
    list(GET _sail_dl_status 1 _sail_dl_msg)
    message(FATAL_ERROR "failed to download LLVM tarball: ${_sail_dl_msg}")
  endif()
endif()

# 2b. Extract tarball if not yet extracted.
set(_sail_llvm_src_root ${_sail_llvm_src}/llvm-project-${SAIL_LLVM_FALLBACK_VERSION}.src)
if(NOT EXISTS ${_sail_llvm_src_root}/llvm/CMakeLists.txt)
  message(STATUS "extracting LLVM source tarball")
  file(MAKE_DIRECTORY ${_sail_llvm_src})
  execute_process(
    COMMAND ${CMAKE_COMMAND} -E tar xJf ${_sail_llvm_tarball}
    WORKING_DIRECTORY ${_sail_llvm_src}
    RESULT_VARIABLE _sail_tar_rc)
  if(NOT _sail_tar_rc EQUAL 0)
    message(FATAL_ERROR "failed to extract LLVM tarball (rc=${_sail_tar_rc})")
  endif()
endif()

# 2c. Configure + build + install if LLVMConfig.cmake is missing.
if(NOT EXISTS ${_sail_llvm_cmake_dir}/LLVMConfig.cmake)
  message(STATUS "configuring LLVM (this is slow on first build)")
  file(MAKE_DIRECTORY ${_sail_llvm_build})
  execute_process(
    COMMAND ${CMAKE_COMMAND}
      -G "${CMAKE_GENERATOR}"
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
      ${_sail_llvm_src_root}/llvm
    WORKING_DIRECTORY ${_sail_llvm_build}
    RESULT_VARIABLE _sail_cfg_rc)
  if(NOT _sail_cfg_rc EQUAL 0)
    message(FATAL_ERROR "LLVM configure failed (rc=${_sail_cfg_rc})")
  endif()

  message(STATUS "building+installing LLVM")
  include(ProcessorCount)
  ProcessorCount(_sail_jobs)
  if(_sail_jobs EQUAL 0)
    set(_sail_jobs 1)
  endif()
  execute_process(
    COMMAND ${CMAKE_COMMAND} --build ${_sail_llvm_build} --target install --parallel ${_sail_jobs}
    RESULT_VARIABLE _sail_build_rc)
  if(NOT _sail_build_rc EQUAL 0)
    message(FATAL_ERROR "LLVM build failed (rc=${_sail_build_rc})")
  endif()
endif()

# 2d. Now consume it via the standard find_package/llvm_map_components path.
find_package(LLVM CONFIG REQUIRED PATHS ${_sail_llvm_cmake_dir} NO_DEFAULT_PATH)
message(STATUS "using built LLVM ${LLVM_PACKAGE_VERSION} at ${LLVM_DIR}")
_sail_define_llvm_target()
