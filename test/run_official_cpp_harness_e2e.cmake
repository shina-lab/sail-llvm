# Build a Sail program with the upstream Sail C++ backend, then compile
# and run a user-supplied C++ harness against the generated model class.
# Args: SAIL, SRC, EXTRA_C, OUTDIR, OUTPUT_PREFIX, CLASS_NAME, NAMESPACE.

file(MAKE_DIRECTORY ${OUTDIR})
if(NOT OUTPUT_PREFIX)
  get_filename_component(OUTPUT_PREFIX ${SRC} NAME_WE)
endif()

execute_process(
  COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_LIST_DIR}/prepare_official_sail.py
          ${SRC} ${OUTDIR}/prepared.sail
  RESULT_VARIABLE rc
)
if(NOT rc EQUAL 0)
  message(FATAL_ERROR "official Sail source preparation failed")
endif()

execute_process(
  COMMAND ${SAIL} --cpp
          --c-no-main
          --c-preserve ${PRESERVE}
          --cpp-class-name ${CLASS_NAME}
          --cpp-namespace ${NAMESPACE}
          -o ${OUTDIR}/${OUTPUT_PREFIX}
          ${OUTDIR}/prepared.sail
  RESULT_VARIABLE rc
  ERROR_VARIABLE sail_stderr
)
if(NOT rc EQUAL 0)
  message(FATAL_ERROR "official Sail --cpp failed:\n${sail_stderr}")
endif()

execute_process(
  COMMAND clang++ -std=c++23 -O0
          -I${SAIL_LIB}
          -I${OUTDIR}
          ${OUTDIR}/${OUTPUT_PREFIX}.cpp
          ${EXTRA_C}
          ${SAIL_LIB}/sail.c
          ${SAIL_LIB}/rts.c
          ${SAIL_LIB}/sail_failure.c
          ${SAIL_LIB}/elf.c
          ${SAIL_LIB}/cJSON.c
          -lgmp
          -lz
          -o ${OUTDIR}/test_bin
  RESULT_VARIABLE rc
  ERROR_VARIABLE clang_stderr
)
if(NOT rc EQUAL 0)
  message(FATAL_ERROR "official Sail C++ harness link failed:\n${clang_stderr}")
endif()

execute_process(
  COMMAND ${OUTDIR}/test_bin
  RESULT_VARIABLE rc
)
if(NOT rc EQUAL 0)
  message(FATAL_ERROR "official Sail C++ harness execution failed (rc=${rc})")
endif()
