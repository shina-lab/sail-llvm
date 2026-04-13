# Compile a Sail source file with sailc, link it with a C harness that
# calls a specific function and verifies its return values. Used by
# tests where the expected output is asserted in C rather than via an
# // EXPECT: block on stdout.

execute_process(
  COMMAND ${SAILC} --cpp -o ${OUT} ${SRC}
  RESULT_VARIABLE rc
)
if(NOT rc EQUAL 0)
  message(FATAL_ERROR "sailc --cpp failed (rc=${rc})")
endif()

execute_process(
  COMMAND ${CMAKE_COMMAND} -E env EXTRA_C=${EXTRA_C}
          RT_INCLUDE=${RT_INCLUDE} OUT=${OUT}
          bash -lc "
            case \"${EXTRA_C}\" in
              *.cc|*.cpp|*.cxx)
                exec clang++ -std=c++23 -O0 -I${RT_INCLUDE} -I$(dirname ${OUT}) -c ${EXTRA_C} -o ${OUT}.harness.o
                ;;
              *)
                exec clang -O0 -c ${EXTRA_C} -o ${OUT}.harness.o
                ;;
            esac"
  RESULT_VARIABLE rc
)
if(NOT rc EQUAL 0)
  message(FATAL_ERROR "harness compile failed")
endif()

execute_process(
  COMMAND ${CMAKE_COMMAND} -E env EXTRA_C=${EXTRA_C}
          RT=${RT} OUT=${OUT}
          bash -lc "
            case \"${EXTRA_C}\" in
              *.cc|*.cpp|*.cxx)
                exec clang++ -std=c++23 -O0 -o ${OUT} ${OUT}.o ${OUT}.harness.o ${RT}
                ;;
              *)
                exec clang -O0 -o ${OUT} ${OUT}.o ${OUT}.harness.o
                ;;
            esac"
  RESULT_VARIABLE rc
)
if(NOT rc EQUAL 0)
  message(FATAL_ERROR "link failed")
endif()

execute_process(
  COMMAND ${OUT}
  RESULT_VARIABLE rc
)
if(NOT rc EQUAL 0)
  message(FATAL_ERROR "binary execution failed (rc=${rc})")
endif()
