# End-to-end smoke tests for the Phase 1 vertical slice.

# Run hello.sail through sailc, then run the resulting binary, then
# compare its stdout against the golden file.
add_test(
  NAME e2e_hello
  COMMAND ${CMAKE_COMMAND}
    -DSAILC=$<TARGET_FILE:sailc>
    -DRT=$<TARGET_FILE:sail_llvm_rt>
    -DSRC=${CMAKE_CURRENT_SOURCE_DIR}/e2e/hello.sail
    -DEXPECT=hello,\ sail-llvm
    -DOUT=${CMAKE_CURRENT_BINARY_DIR}/hello
    -P ${CMAKE_CURRENT_SOURCE_DIR}/run_e2e.cmake
)

add_test(
  NAME e2e_arith
  COMMAND ${CMAKE_COMMAND}
    -DSAILC=$<TARGET_FILE:sailc>
    -DRT=$<TARGET_FILE:sail_llvm_rt>
    -DSRC=${CMAKE_CURRENT_SOURCE_DIR}/e2e/arith.sail
    -DEXPECT=5\n55
    -DOUT=${CMAKE_CURRENT_BINARY_DIR}/arith
    -P ${CMAKE_CURRENT_SOURCE_DIR}/run_e2e.cmake
)

add_test(
  NAME e2e_control
  COMMAND ${CMAKE_COMMAND}
    -DSAILC=$<TARGET_FILE:sailc>
    -DRT=$<TARGET_FILE:sail_llvm_rt>
    -DSRC=${CMAKE_CURRENT_SOURCE_DIR}/e2e/control.sail
    -DEXPECT=7\n3\n20\n20
    -DOUT=${CMAKE_CURRENT_BINARY_DIR}/control
    -P ${CMAKE_CURRENT_SOURCE_DIR}/run_e2e.cmake
)

add_test(
  NAME e2e_fizzbuzz
  COMMAND ${CMAKE_COMMAND}
    -DSAILC=$<TARGET_FILE:sailc>
    -DRT=$<TARGET_FILE:sail_llvm_rt>
    -DSRC=${CMAKE_CURRENT_SOURCE_DIR}/e2e/fizzbuzz.sail
    -DEXPECT=1\n2\n-1\n4\n-2\n-1\n7\n8\n-1\n-2\n11\n-1\n13\n14\n-3
    -DOUT=${CMAKE_CURRENT_BINARY_DIR}/fizzbuzz
    -P ${CMAKE_CURRENT_SOURCE_DIR}/run_e2e.cmake
)

add_test(
  NAME e2e_fib_match
  COMMAND ${CMAKE_COMMAND}
    -DSAILC=$<TARGET_FILE:sailc>
    -DRT=$<TARGET_FILE:sail_llvm_rt>
    -DSRC=${CMAKE_CURRENT_SOURCE_DIR}/e2e/fib_match.sail
    -DEXPECT=0\n1\n5\n55\n610
    -DOUT=${CMAKE_CURRENT_BINARY_DIR}/fib_match
    -P ${CMAKE_CURRENT_SOURCE_DIR}/run_e2e.cmake
)

add_test(
  NAME e2e_unsigned_cmp
  COMMAND ${CMAKE_COMMAND}
    -DSAILC=$<TARGET_FILE:sailc>
    -DRT=$<TARGET_FILE:sail_llvm_rt>
    -DSRC=${CMAKE_CURRENT_SOURCE_DIR}/e2e/unsigned_cmp.sail
    -DEXPECT=-1\n1\n0\n-1\n1\n-1
    -DOUT=${CMAKE_CURRENT_BINARY_DIR}/unsigned_cmp
    -P ${CMAKE_CURRENT_SOURCE_DIR}/run_e2e.cmake
)

add_test(
  NAME e2e_disasm
  COMMAND ${CMAKE_COMMAND}
    -DSAILC=$<TARGET_FILE:sailc>
    -DRT=$<TARGET_FILE:sail_llvm_rt>
    -DSRC=${CMAKE_CURRENT_SOURCE_DIR}/e2e/disasm.sail
    -DEXPECT=ADD\ r3,\ r5\nSUB\ r10,\ r11\nMUL\ r0,\ r15\n?\ r0,\ r1
    -DOUT=${CMAKE_CURRENT_BINARY_DIR}/disasm
    -P ${CMAKE_CURRENT_SOURCE_DIR}/run_e2e.cmake
)

add_test(
  NAME e2e_logic_ops
  COMMAND ${CMAKE_COMMAND}
    -DSAILC=$<TARGET_FILE:sailc>
    -DRT=$<TARGET_FILE:sail_llvm_rt>
    -DSRC=${CMAKE_CURRENT_SOURCE_DIR}/e2e/logic_ops.sail
    -DEXPECT=1\n2\n2\n0
    -DOUT=${CMAKE_CURRENT_BINARY_DIR}/logic_ops
    -P ${CMAKE_CURRENT_SOURCE_DIR}/run_e2e.cmake
)

add_test(
  NAME e2e_field_slice_lhs
  COMMAND ${CMAKE_COMMAND}
    -DSAILC=$<TARGET_FILE:sailc>
    -DRT=$<TARGET_FILE:sail_llvm_rt>
    -DSRC=${CMAKE_CURRENT_SOURCE_DIR}/e2e/field_slice_lhs.sail
    -DEXPECT=0xDEADCDAB\n7\n0xDEAD1234\n7
    -DOUT=${CMAKE_CURRENT_BINARY_DIR}/field_slice_lhs
    -P ${CMAKE_CURRENT_SOURCE_DIR}/run_e2e.cmake
)

add_test(
  NAME e2e_stack_struct
  COMMAND ${CMAKE_COMMAND}
    -DSAILC=$<TARGET_FILE:sailc>
    -DRT=$<TARGET_FILE:sail_llvm_rt>
    -DSRC=${CMAKE_CURRENT_SOURCE_DIR}/e2e/stack_struct.sail
    -DEXPECT=30\n20\n10
    -DOUT=${CMAKE_CURRENT_BINARY_DIR}/stack_struct
    -P ${CMAKE_CURRENT_SOURCE_DIR}/run_e2e.cmake
)

add_test(
  NAME e2e_nested_field_lhs
  COMMAND ${CMAKE_COMMAND}
    -DSAILC=$<TARGET_FILE:sailc>
    -DRT=$<TARGET_FILE:sail_llvm_rt>
    -DSRC=${CMAKE_CURRENT_SOURCE_DIR}/e2e/nested_field_lhs.sail
    -DEXPECT=1\n100\n200\n99\n100\n200
    -DOUT=${CMAKE_CURRENT_BINARY_DIR}/nested_field_lhs
    -P ${CMAKE_CURRENT_SOURCE_DIR}/run_e2e.cmake
)

add_test(
  NAME e2e_register_init
  COMMAND ${CMAKE_COMMAND}
    -DSAILC=$<TARGET_FILE:sailc>
    -DRT=$<TARGET_FILE:sail_llvm_rt>
    -DSRC=${CMAKE_CURRENT_SOURCE_DIR}/e2e/register_init.sail
    -DEXPECT=100\n0xFF\n-7\n0xDEAD
    -DOUT=${CMAKE_CURRENT_BINARY_DIR}/register_init
    -P ${CMAKE_CURRENT_SOURCE_DIR}/run_e2e.cmake
)

add_test(
  NAME e2e_global_bits
  COMMAND ${CMAKE_COMMAND}
    -DSAILC=$<TARGET_FILE:sailc>
    -DRT=$<TARGET_FILE:sail_llvm_rt>
    -DSRC=${CMAKE_CURRENT_SOURCE_DIR}/e2e/global_bits.sail
    -DEXPECT=0xAB\n0xCDEF\n0xDEADBEEF\n0xAC\n171\n52719
    -DOUT=${CMAKE_CURRENT_BINARY_DIR}/global_bits
    -P ${CMAKE_CURRENT_SOURCE_DIR}/run_e2e.cmake
)

add_test(
  NAME e2e_let_bits_width
  COMMAND ${CMAKE_COMMAND}
    -DSAILC=$<TARGET_FILE:sailc>
    -DRT=$<TARGET_FILE:sail_llvm_rt>
    -DSRC=${CMAKE_CURRENT_SOURCE_DIR}/e2e/let_bits_width.sail
    -DEXPECT=0xFF\n0xFFFF\n0xFFFFFFFF\n0xFFFFFFFFFFFFFFFF\n0x42\n0x0042\n0x00000042
    -DOUT=${CMAKE_CURRENT_BINARY_DIR}/let_bits_width
    -P ${CMAKE_CURRENT_SOURCE_DIR}/run_e2e.cmake
)

add_test(
  NAME e2e_neg_pattern
  COMMAND ${CMAKE_COMMAND}
    -DSAILC=$<TARGET_FILE:sailc>
    -DRT=$<TARGET_FILE:sail_llvm_rt>
    -DSRC=${CMAKE_CURRENT_SOURCE_DIR}/e2e/neg_pattern.sail
    -DEXPECT=minus\ one\nminus\ hundred\nzero\none\nother
    -DOUT=${CMAKE_CURRENT_BINARY_DIR}/neg_pattern
    -P ${CMAKE_CURRENT_SOURCE_DIR}/run_e2e.cmake
)

add_test(
  NAME e2e_string_match
  COMMAND ${CMAKE_COMMAND}
    -DSAILC=$<TARGET_FILE:sailc>
    -DRT=$<TARGET_FILE:sail_llvm_rt>
    -DSRC=${CMAKE_CURRENT_SOURCE_DIR}/e2e/string_match.sail
    -DEXPECT=1\n2\n0\n99
    -DOUT=${CMAKE_CURRENT_BINARY_DIR}/string_match
    -P ${CMAKE_CURRENT_SOURCE_DIR}/run_e2e.cmake
)

add_test(
  NAME e2e_op_overload
  COMMAND ${CMAKE_COMMAND}
    -DSAILC=$<TARGET_FILE:sailc>
    -DRT=$<TARGET_FILE:sail_llvm_rt>
    -DSRC=${CMAKE_CURRENT_SOURCE_DIR}/e2e/op_overload.sail
    -DEXPECT=0xA5\n7
    -DOUT=${CMAKE_CURRENT_BINARY_DIR}/op_overload
    -P ${CMAKE_CURRENT_SOURCE_DIR}/run_e2e.cmake
)

add_test(
  NAME e2e_modrm
  COMMAND ${CMAKE_COMMAND}
    -DSAILC=$<TARGET_FILE:sailc>
    -DRT=$<TARGET_FILE:sail_llvm_rt>
    -DSRC=${CMAKE_CURRENT_SOURCE_DIR}/e2e/modrm.sail
    -DEXPECT=300\n117\n235
    -DOUT=${CMAKE_CURRENT_BINARY_DIR}/modrm
    -P ${CMAKE_CURRENT_SOURCE_DIR}/run_e2e.cmake
)

add_test(
  NAME e2e_popcount
  COMMAND ${CMAKE_COMMAND}
    -DSAILC=$<TARGET_FILE:sailc>
    -DRT=$<TARGET_FILE:sail_llvm_rt>
    -DSRC=${CMAKE_CURRENT_SOURCE_DIR}/e2e/popcount.sail
    -DEXPECT=8\n4\n0\n16\n24
    -DOUT=${CMAKE_CURRENT_BINARY_DIR}/popcount
    -P ${CMAKE_CURRENT_SOURCE_DIR}/run_e2e.cmake
)

add_test(
  NAME e2e_mini_isa
  COMMAND ${CMAKE_COMMAND}
    -DSAILC=$<TARGET_FILE:sailc>
    -DRT=$<TARGET_FILE:sail_llvm_rt>
    -DSRC=${CMAKE_CURRENT_SOURCE_DIR}/e2e/mini_isa.sail
    -DEXPECT=49\n5\n7
    -DOUT=${CMAKE_CURRENT_BINARY_DIR}/mini_isa
    -P ${CMAKE_CURRENT_SOURCE_DIR}/run_e2e.cmake
)

add_test(
  NAME e2e_let_neg_lit
  COMMAND ${CMAKE_COMMAND}
    -DSAILC=$<TARGET_FILE:sailc>
    -DRT=$<TARGET_FILE:sail_llvm_rt>
    -DSRC=${CMAKE_CURRENT_SOURCE_DIR}/e2e/let_neg_lit.sail
    -DEXPECT=100\n-100\n-50\n0\n200
    -DOUT=${CMAKE_CURRENT_BINARY_DIR}/let_neg_lit
    -P ${CMAKE_CURRENT_SOURCE_DIR}/run_e2e.cmake
)

add_test(
  NAME e2e_if_chain_string
  COMMAND ${CMAKE_COMMAND}
    -DSAILC=$<TARGET_FILE:sailc>
    -DRT=$<TARGET_FILE:sail_llvm_rt>
    -DSRC=${CMAKE_CURRENT_SOURCE_DIR}/e2e/if_chain_string.sail
    -DEXPECT=small\nmedium\nlarge\nhuge\nsmall
    -DOUT=${CMAKE_CURRENT_BINARY_DIR}/if_chain_string
    -P ${CMAKE_CURRENT_SOURCE_DIR}/run_e2e.cmake
)

add_test(
  NAME e2e_overload
  COMMAND ${CMAKE_COMMAND}
    -DSAILC=$<TARGET_FILE:sailc>
    -DRT=$<TARGET_FILE:sail_llvm_rt>
    -DSRC=${CMAKE_CURRENT_SOURCE_DIR}/e2e/overload.sail
    -DEXPECT=7\n0x30
    -DOUT=${CMAKE_CURRENT_BINARY_DIR}/overload
    -P ${CMAKE_CURRENT_SOURCE_DIR}/run_e2e.cmake
)

add_test(
  NAME e2e_union_payload_pat
  COMMAND ${CMAKE_COMMAND}
    -DSAILC=$<TARGET_FILE:sailc>
    -DRT=$<TARGET_FILE:sail_llvm_rt>
    -DSRC=${CMAKE_CURRENT_SOURCE_DIR}/e2e/union_payload_pat.sail
    -DEXPECT=42\n10\n20\n307
    -DOUT=${CMAKE_CURRENT_BINARY_DIR}/union_payload_pat
    -P ${CMAKE_CURRENT_SOURCE_DIR}/run_e2e.cmake
)

add_test(
  NAME e2e_struct_pattern
  COMMAND ${CMAKE_COMMAND}
    -DSAILC=$<TARGET_FILE:sailc>
    -DRT=$<TARGET_FILE:sail_llvm_rt>
    -DSRC=${CMAKE_CURRENT_SOURCE_DIR}/e2e/struct_pattern.sail
    -DEXPECT=0\n1\n2\n7
    -DOUT=${CMAKE_CURRENT_BINARY_DIR}/struct_pattern
    -P ${CMAKE_CURRENT_SOURCE_DIR}/run_e2e.cmake
)

add_test(
  NAME e2e_rotate
  COMMAND ${CMAKE_COMMAND}
    -DSAILC=$<TARGET_FILE:sailc>
    -DRT=$<TARGET_FILE:sail_llvm_rt>
    -DSRC=${CMAKE_CURRENT_SOURCE_DIR}/e2e/rotate.sail
    -DEXPECT=0x5A\n0xCDAB\n0xBEEFDEAD
    -DOUT=${CMAKE_CURRENT_BINARY_DIR}/rotate
    -P ${CMAKE_CURRENT_SOURCE_DIR}/run_e2e.cmake
)

add_test(
  NAME e2e_string_of_bits
  COMMAND ${CMAKE_COMMAND}
    -DSAILC=$<TARGET_FILE:sailc>
    -DRT=$<TARGET_FILE:sail_llvm_rt>
    -DSRC=${CMAKE_CURRENT_SOURCE_DIR}/e2e/string_of_bits.sail
    -DEXPECT=[0xABCD]\n0x42\n0x0\n0xDEADBEEF
    -DOUT=${CMAKE_CURRENT_BINARY_DIR}/string_of_bits
    -P ${CMAKE_CURRENT_SOURCE_DIR}/run_e2e.cmake
)

add_test(
  NAME e2e_bitfield
  COMMAND ${CMAKE_COMMAND}
    -DSAILC=$<TARGET_FILE:sailc>
    -DRT=$<TARGET_FILE:sail_llvm_rt>
    -DSRC=${CMAKE_CURRENT_SOURCE_DIR}/e2e/bitfield.sail
    -DEXPECT=0xDEAD\n0xBEEF\n0xEF\n0xBE\n0x1234\n0x78\n0xCAFE\n0xBEEF
    -DOUT=${CMAKE_CURRENT_BINARY_DIR}/bitfield
    -P ${CMAKE_CURRENT_SOURCE_DIR}/run_e2e.cmake
)

add_test(
  NAME e2e_extend_to_bits
  COMMAND ${CMAKE_COMMAND}
    -DSAILC=$<TARGET_FILE:sailc>
    -DRT=$<TARGET_FILE:sail_llvm_rt>
    -DSRC=${CMAKE_CURRENT_SOURCE_DIR}/e2e/extend_to_bits.sail
    -DEXPECT=0x2A\n0xABCD\n0x001F\n0xFFFF\n0x0080\n0xFF80
    -DOUT=${CMAKE_CURRENT_BINARY_DIR}/extend_to_bits
    -P ${CMAKE_CURRENT_SOURCE_DIR}/run_e2e.cmake
)

add_test(
  NAME e2e_slice_assign
  COMMAND ${CMAKE_COMMAND}
    -DSAILC=$<TARGET_FILE:sailc>
    -DRT=$<TARGET_FILE:sail_llvm_rt>
    -DSRC=${CMAKE_CURRENT_SOURCE_DIR}/e2e/slice_assign.sail
    -DEXPECT=0xDEADCDAB\n0xFF00\n0x1200
    -DOUT=${CMAKE_CURRENT_BINARY_DIR}/slice_assign
    -P ${CMAKE_CURRENT_SOURCE_DIR}/run_e2e.cmake
)

add_test(
  NAME e2e_cast_length
  COMMAND ${CMAKE_COMMAND}
    -DSAILC=$<TARGET_FILE:sailc>
    -DRT=$<TARGET_FILE:sail_llvm_rt>
    -DSRC=${CMAKE_CURRENT_SOURCE_DIR}/e2e/cast_length.sail
    -DEXPECT=16\n8\n42\n255
    -DOUT=${CMAKE_CURRENT_BINARY_DIR}/cast_length
    -P ${CMAKE_CURRENT_SOURCE_DIR}/run_e2e.cmake
)

add_test(
  NAME e2e_string_eq
  COMMAND ${CMAKE_COMMAND}
    -DSAILC=$<TARGET_FILE:sailc>
    -DRT=$<TARGET_FILE:sail_llvm_rt>
    -DSRC=${CMAKE_CURRENT_SOURCE_DIR}/e2e/string_eq.sail
    -DEXPECT=1\n2\n3\n0
    -DOUT=${CMAKE_CURRENT_BINARY_DIR}/string_eq
    -P ${CMAKE_CURRENT_SOURCE_DIR}/run_e2e.cmake
)

add_test(
  NAME e2e_nested_struct
  COMMAND ${CMAKE_COMMAND}
    -DSAILC=$<TARGET_FILE:sailc>
    -DRT=$<TARGET_FILE:sail_llvm_rt>
    -DSRC=${CMAKE_CURRENT_SOURCE_DIR}/e2e/nested_struct.sail
    -DEXPECT=99\n1\n2\n7\n100\n200
    -DOUT=${CMAKE_CURRENT_BINARY_DIR}/nested_struct
    -P ${CMAKE_CURRENT_SOURCE_DIR}/run_e2e.cmake
)

add_test(
  NAME e2e_vec_assign
  COMMAND ${CMAKE_COMMAND}
    -DSAILC=$<TARGET_FILE:sailc>
    -DRT=$<TARGET_FILE:sail_llvm_rt>
    -DSRC=${CMAKE_CURRENT_SOURCE_DIR}/e2e/vec_assign.sail
    -DEXPECT=0\n1\n4\n9\n16\n25\n36\n49\n100\n20\n60\n40
    -DOUT=${CMAKE_CURRENT_BINARY_DIR}/vec_assign
    -P ${CMAKE_CURRENT_SOURCE_DIR}/run_e2e.cmake
)

add_test(
  NAME e2e_reg_field_update
  COMMAND ${CMAKE_COMMAND}
    -DSAILC=$<TARGET_FILE:sailc>
    -DRT=$<TARGET_FILE:sail_llvm_rt>
    -DSRC=${CMAKE_CURRENT_SOURCE_DIR}/e2e/reg_field_update.sail
    -DEXPECT=0\n100\n4\n108\n99\n2
    -DOUT=${CMAKE_CURRENT_BINARY_DIR}/reg_field_update
    -P ${CMAKE_CURRENT_SOURCE_DIR}/run_e2e.cmake
)

add_test(
  NAME e2e_result_union
  COMMAND ${CMAKE_COMMAND}
    -DSAILC=$<TARGET_FILE:sailc>
    -DRT=$<TARGET_FILE:sail_llvm_rt>
    -DSRC=${CMAKE_CURRENT_SOURCE_DIR}/e2e/result_union.sail
    -DEXPECT=1010\n-7\n1000
    -DOUT=${CMAKE_CURRENT_BINARY_DIR}/result_union
    -P ${CMAKE_CURRENT_SOURCE_DIR}/run_e2e.cmake
)

add_test(
  NAME e2e_struct_string
  COMMAND ${CMAKE_COMMAND}
    -DSAILC=$<TARGET_FILE:sailc>
    -DRT=$<TARGET_FILE:sail_llvm_rt>
    -DSRC=${CMAKE_CURRENT_SOURCE_DIR}/e2e/struct_string.sail
    -DEXPECT=id=1/alice\nid=2/bob
    -DOUT=${CMAKE_CURRENT_BINARY_DIR}/struct_string
    -P ${CMAKE_CURRENT_SOURCE_DIR}/run_e2e.cmake
)

add_test(
  NAME e2e_string_int
  COMMAND ${CMAKE_COMMAND}
    -DSAILC=$<TARGET_FILE:sailc>
    -DRT=$<TARGET_FILE:sail_llvm_rt>
    -DSRC=${CMAKE_CURRENT_SOURCE_DIR}/e2e/string_int.sail
    -DEXPECT=d42:42\ndn7:-7\nh255:0xff\nh0:0x0
    -DOUT=${CMAKE_CURRENT_BINARY_DIR}/string_int
    -P ${CMAKE_CURRENT_SOURCE_DIR}/run_e2e.cmake
)

add_test(
  NAME e2e_string_concat
  COMMAND ${CMAKE_COMMAND}
    -DSAILC=$<TARGET_FILE:sailc>
    -DRT=$<TARGET_FILE:sail_llvm_rt>
    -DSRC=${CMAKE_CURRENT_SOURCE_DIR}/e2e/string_concat.sail
    -DEXPECT=hello,\ world\nhello,\ sail\nabc
    -DOUT=${CMAKE_CURRENT_BINARY_DIR}/string_concat
    -P ${CMAKE_CURRENT_SOURCE_DIR}/run_e2e.cmake
)

add_test(
  NAME e2e_recursion
  COMMAND ${CMAKE_COMMAND}
    -DSAILC=$<TARGET_FILE:sailc>
    -DRT=$<TARGET_FILE:sail_llvm_rt>
    -DSRC=${CMAKE_CURRENT_SOURCE_DIR}/e2e/recursion.sail
    -DEXPECT=3628800\n6765
    -DOUT=${CMAKE_CURRENT_BINARY_DIR}/recursion
    -P ${CMAKE_CURRENT_SOURCE_DIR}/run_e2e.cmake
)

add_test(
  NAME e2e_bits
  COMMAND ${CMAKE_COMMAND}
    -DSAILC=$<TARGET_FILE:sailc>
    -DRT=$<TARGET_FILE:sail_llvm_rt>
    -DSRC=${CMAKE_CURRENT_SOURCE_DIR}/e2e/bits.sail
    -DEXPECT=0xFF\n0xDEADBEEF\n0xA\n0x0F\n0xA5\n0x55\n255\n0xBEEF\n0xDEAD\n0xABCD\n0xDEADBEEF
    -DOUT=${CMAKE_CURRENT_BINARY_DIR}/bits
    -P ${CMAKE_CURRENT_SOURCE_DIR}/run_e2e.cmake
)

add_test(
  NAME e2e_loops
  COMMAND ${CMAKE_COMMAND}
    -DSAILC=$<TARGET_FILE:sailc>
    -DRT=$<TARGET_FILE:sail_llvm_rt>
    -DSRC=${CMAKE_CURRENT_SOURCE_DIR}/e2e/loops.sail
    -DEXPECT=55\n5050\n55\n5050
    -DOUT=${CMAKE_CURRENT_BINARY_DIR}/loops
    -P ${CMAKE_CURRENT_SOURCE_DIR}/run_e2e.cmake
)

add_test(
  NAME e2e_match
  COMMAND ${CMAKE_COMMAND}
    -DSAILC=$<TARGET_FILE:sailc>
    -DRT=$<TARGET_FILE:sail_llvm_rt>
    -DSRC=${CMAKE_CURRENT_SOURCE_DIR}/e2e/match.sail
    -DEXPECT=100\n200\n300\n70\n0\n1\n9
    -DOUT=${CMAKE_CURRENT_BINARY_DIR}/match
    -P ${CMAKE_CURRENT_SOURCE_DIR}/run_e2e.cmake
)

add_test(
  NAME e2e_tuple
  COMMAND ${CMAKE_COMMAND}
    -DSAILC=$<TARGET_FILE:sailc>
    -DRT=$<TARGET_FILE:sail_llvm_rt>
    -DSRC=${CMAKE_CURRENT_SOURCE_DIR}/e2e/tuple.sail
    -DEXPECT=3\n2\n14\n2
    -DOUT=${CMAKE_CURRENT_BINARY_DIR}/tuple
    -P ${CMAKE_CURRENT_SOURCE_DIR}/run_e2e.cmake
)

add_test(
  NAME e2e_struct
  COMMAND ${CMAKE_COMMAND}
    -DSAILC=$<TARGET_FILE:sailc>
    -DRT=$<TARGET_FILE:sail_llvm_rt>
    -DSRC=${CMAKE_CURRENT_SOURCE_DIR}/e2e/struct.sail
    -DEXPECT=0\n0\n3\n4\n13\n24\n100\n24
    -DOUT=${CMAKE_CURRENT_BINARY_DIR}/struct
    -P ${CMAKE_CURRENT_SOURCE_DIR}/run_e2e.cmake
)

add_test(
  NAME e2e_exception
  COMMAND ${CMAKE_COMMAND}
    -DSAILC=$<TARGET_FILE:sailc>
    -DRT=$<TARGET_FILE:sail_llvm_rt>
    -DSRC=${CMAKE_CURRENT_SOURCE_DIR}/e2e/exception.sail
    -DEXPECT=before\ncaught!\nafter
    -DOUT=${CMAKE_CURRENT_BINARY_DIR}/exception
    -P ${CMAKE_CURRENT_SOURCE_DIR}/run_e2e.cmake
)

add_test(
  NAME e2e_poly
  COMMAND ${CMAKE_COMMAND}
    -DSAILC=$<TARGET_FILE:sailc>
    -DRT=$<TARGET_FILE:sail_llvm_rt>
    -DSRC=${CMAKE_CURRENT_SOURCE_DIR}/e2e/poly.sail
    -DEXPECT=10\n20\n0xFF\n0xAA
    -DOUT=${CMAKE_CURRENT_BINARY_DIR}/poly
    -P ${CMAKE_CURRENT_SOURCE_DIR}/run_e2e.cmake
)

add_test(
  NAME e2e_enum
  COMMAND ${CMAKE_COMMAND}
    -DSAILC=$<TARGET_FILE:sailc>
    -DRT=$<TARGET_FILE:sail_llvm_rt>
    -DSRC=${CMAKE_CURRENT_SOURCE_DIR}/e2e/enum.sail
    -DEXPECT=1\n2\n3
    -DOUT=${CMAKE_CURRENT_BINARY_DIR}/enum
    -P ${CMAKE_CURRENT_SOURCE_DIR}/run_e2e.cmake
)

add_test(
  NAME e2e_union
  COMMAND ${CMAKE_COMMAND}
    -DSAILC=$<TARGET_FILE:sailc>
    -DRT=$<TARGET_FILE:sail_llvm_rt>
    -DSRC=${CMAKE_CURRENT_SOURCE_DIR}/e2e/union.sail
    -DEXPECT=42\n30\n0
    -DOUT=${CMAKE_CURRENT_BINARY_DIR}/union
    -P ${CMAKE_CURRENT_SOURCE_DIR}/run_e2e.cmake
)

add_test(
  NAME e2e_register
  COMMAND ${CMAKE_COMMAND}
    -DSAILC=$<TARGET_FILE:sailc>
    -DRT=$<TARGET_FILE:sail_llvm_rt>
    -DSRC=${CMAKE_CURRENT_SOURCE_DIR}/e2e/register.sail
    -DEXPECT=1\n2\n3
    -DOUT=${CMAKE_CURRENT_BINARY_DIR}/register
    -P ${CMAKE_CURRENT_SOURCE_DIR}/run_e2e.cmake
)

# Sail extern test: a Sail program declares mem_read/mem_write as
# externs, we provide their C implementations, and verify the linked
# binary produces the right output. Demonstrates the runtime-extern
# path for user-supplied platform functions.
add_test(
  NAME e2e_typevar
  COMMAND ${CMAKE_COMMAND}
    -DSAILC=$<TARGET_FILE:sailc>
    -DRT=$<TARGET_FILE:sail_llvm_rt>
    -DSRC=${CMAKE_CURRENT_SOURCE_DIR}/e2e/typevar.sail
    -DEXPECT=8\n16\n32\n1\n4
    -DOUT=${CMAKE_CURRENT_BINARY_DIR}/typevar
    -P ${CMAKE_CURRENT_SOURCE_DIR}/run_e2e.cmake
)

add_test(
  NAME e2e_foreach_typevar
  COMMAND ${CMAKE_COMMAND}
    -DSAILC=$<TARGET_FILE:sailc>
    -DRT=$<TARGET_FILE:sail_llvm_rt>
    -DSRC=${CMAKE_CURRENT_SOURCE_DIR}/e2e/foreach_typevar.sail
    -DEXPECT=36\n136\n300
    -DOUT=${CMAKE_CURRENT_BINARY_DIR}/foreach_typevar
    -P ${CMAKE_CURRENT_SOURCE_DIR}/run_e2e.cmake
)

add_test(
  NAME e2e_crc
  COMMAND ${CMAKE_COMMAND}
    -DSAILC=$<TARGET_FILE:sailc>
    -DRT=$<TARGET_FILE:sail_llvm_rt>
    -DSRC=${CMAKE_CURRENT_SOURCE_DIR}/e2e/crc.sail
    -DEXPECT=3984772369\n3632233996\n558161692
    -DOUT=${CMAKE_CURRENT_BINARY_DIR}/crc
    -P ${CMAKE_CURRENT_SOURCE_DIR}/run_e2e.cmake
)

add_test(
  NAME e2e_checksum
  COMMAND ${CMAKE_COMMAND}
    -DSAILC=$<TARGET_FILE:sailc>
    -DRT=$<TARGET_FILE:sail_llvm_rt>
    -DSRC=${CMAKE_CURRENT_SOURCE_DIR}/e2e/checksum.sail
    -DEXPECT=47819\n21023\n0
    -DOUT=${CMAKE_CURRENT_BINARY_DIR}/checksum
    -P ${CMAKE_CURRENT_SOURCE_DIR}/run_e2e.cmake
)

add_test(
  NAME e2e_risc
  COMMAND ${CMAKE_COMMAND}
    -DSAILC=$<TARGET_FILE:sailc>
    -DRT=$<TARGET_FILE:sail_llvm_rt>
    -DSRC=${CMAKE_CURRENT_SOURCE_DIR}/e2e/risc.sail
    -DEXPECT=12\n96\n95
    -DOUT=${CMAKE_CURRENT_BINARY_DIR}/risc
    -P ${CMAKE_CURRENT_SOURCE_DIR}/run_e2e.cmake
)

add_test(
  NAME e2e_stack_machine
  COMMAND ${CMAKE_COMMAND}
    -DSAILC=$<TARGET_FILE:sailc>
    -DRT=$<TARGET_FILE:sail_llvm_rt>
    -DSRC=${CMAKE_CURRENT_SOURCE_DIR}/e2e/stack_machine.sail
    -DEXPECT=60\n150
    -DOUT=${CMAKE_CURRENT_BINARY_DIR}/stack_machine
    -P ${CMAKE_CURRENT_SOURCE_DIR}/run_e2e.cmake
)

add_test(
  NAME e2e_tiny_isa
  COMMAND ${CMAKE_COMMAND}
    -DSAILC=$<TARGET_FILE:sailc>
    -DRT=$<TARGET_FILE:sail_llvm_rt>
    -DSRC=${CMAKE_CURRENT_SOURCE_DIR}/e2e/tiny_isa.sail
    -DEXPECT=30\n130\n120
    -DOUT=${CMAKE_CURRENT_BINARY_DIR}/tiny_isa
    -P ${CMAKE_CURRENT_SOURCE_DIR}/run_e2e.cmake
)

add_test(
  NAME e2e_vector
  COMMAND ${CMAKE_COMMAND}
    -DSAILC=$<TARGET_FILE:sailc>
    -DRT=$<TARGET_FILE:sail_llvm_rt>
    -DSRC=${CMAKE_CURRENT_SOURCE_DIR}/e2e/vector.sail
    -DEXTRA_C=${CMAKE_CURRENT_SOURCE_DIR}/e2e/vector_impl.c
    -DEXPECT=60\n10\n40\n50
    -DOUT=${CMAKE_CURRENT_BINARY_DIR}/vector_test
    -P ${CMAKE_CURRENT_SOURCE_DIR}/run_extern_e2e.cmake
)

add_test(
  NAME e2e_vec_lit
  COMMAND ${CMAKE_COMMAND}
    -DSAILC=$<TARGET_FILE:sailc>
    -DRT=$<TARGET_FILE:sail_llvm_rt>
    -DSRC=${CMAKE_CURRENT_SOURCE_DIR}/e2e/vec_lit.sail
    -DEXPECT=11\n22\n33\n44\n300
    -DOUT=${CMAKE_CURRENT_BINARY_DIR}/vec_lit
    -P ${CMAKE_CURRENT_SOURCE_DIR}/run_e2e.cmake
)

add_test(
  NAME e2e_extern
  COMMAND ${CMAKE_COMMAND}
    -DSAILC=$<TARGET_FILE:sailc>
    -DRT=$<TARGET_FILE:sail_llvm_rt>
    -DSRC=${CMAKE_CURRENT_SOURCE_DIR}/e2e/extern.sail
    -DEXTRA_C=${CMAKE_CURRENT_SOURCE_DIR}/e2e/extern_impl.c
    -DEXPECT=42\n100\n7\n149
    -DOUT=${CMAKE_CURRENT_BINARY_DIR}/extern
    -P ${CMAKE_CURRENT_SOURCE_DIR}/run_extern_e2e.cmake
)

# Phase 2 milestone: every .sail file in sail-x86's model/ must parse
# without error under --parse-only. Locks in the parser coverage we've
# achieved against regression.
if(EXISTS /home/ruiu/sail-x86/model)
  add_test(
    NAME parse_sail_x86
    COMMAND ${CMAKE_COMMAND}
      -DSAILC=$<TARGET_FILE:sailc>
      -DDIR=/home/ruiu/sail-x86/model
      -P ${CMAKE_CURRENT_SOURCE_DIR}/run_parse_dir.cmake
  )
  # Phase 2 deliverable: end-to-end --check on the project file.
  add_test(
    NAME check_sail_x86_project
    COMMAND $<TARGET_FILE:sailc> --check /home/ruiu/sail-x86/model/x86.sail_project
  )
  # Codegen at least one real sail-x86 file to LLVM IR and verify
  # that llc accepts the result. Locks in the bridge between the
  # type system, monomorphisation, and the LLVM emitter.
  add_test(
    NAME codegen_core_types
    COMMAND ${CMAKE_COMMAND}
      -DSAILC=$<TARGET_FILE:sailc>
      -DSRC=/home/ruiu/sail-x86/model/core_types.sail
      -DOUT=${CMAKE_CURRENT_BINARY_DIR}/core_types.ll
      -P ${CMAKE_CURRENT_SOURCE_DIR}/run_codegen_check.cmake
  )
  # Call a sail-defined function (with struct construction + getters)
  # from a C harness that just reads an int. Demonstrates calling
  # sailc-compiled code from external C without having to match LLVM
  # struct layout on the C side.
  add_test(
    NAME e2e_struct_call
    COMMAND ${CMAKE_COMMAND}
      -DSAILC=$<TARGET_FILE:sailc>
      -DSRC=${CMAKE_CURRENT_SOURCE_DIR}/e2e/struct_call.sail
      -DEXTRA_C=${CMAKE_CURRENT_SOURCE_DIR}/e2e/struct_call.c
      -DOUT=${CMAKE_CURRENT_BINARY_DIR}/struct_call
      -P ${CMAKE_CURRENT_SOURCE_DIR}/run_x86_call.cmake
  )
  # Phase 3 milestone: end-to-end LLVM IR generation for the entire
  # 25k-line sail-x86 spec, validated by llc.
  add_test(
    NAME codegen_sail_x86_project
    COMMAND ${CMAKE_COMMAND}
      -DSAILC=$<TARGET_FILE:sailc>
      -DSRC=/home/ruiu/sail-x86/model/x86.sail_project
      -DOUT=${CMAKE_CURRENT_BINARY_DIR}/sail_x86_full.ll
      -P ${CMAKE_CURRENT_SOURCE_DIR}/run_codegen_check.cmake
  )
  # Final pipeline check: sailc + llc + clang link (with auto-stubs
  # for the ~200 undefined platform/builtin symbols sail-x86 expects
  # from its emu-shared/ harness) and then runs the binary. Proves
  # the generated IR makes it through every step of the toolchain.
  add_test(
    NAME link_sail_x86_project
    COMMAND ${CMAKE_COMMAND}
      -DSAILC=$<TARGET_FILE:sailc>
      -DRT=$<TARGET_FILE:sail_llvm_rt>
      -DSRC=/home/ruiu/sail-x86/model/x86.sail_project
      -DOUT=${CMAKE_CURRENT_BINARY_DIR}/sail_x86_bin
      -P ${CMAKE_CURRENT_SOURCE_DIR}/run_link_check.cmake
  )
endif()
