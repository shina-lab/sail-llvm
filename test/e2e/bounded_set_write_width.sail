// Test that a bounded-set variable correctly propagates through
// sign_extend + fetch(if os == 16 then 2 else 4) into a polymorphic write.
//
// This mirrors the exact pattern from sail-x86's C7 handler:
//   let os = opsize(pfx);
//   v(dest) = sign_extend(os, fetch(if os == 16 then 2 else 4))
//
// Regression: the case-split replication covered fetch's if-arg but
// not sign_extend/write_rm_val, so the write always used 32-bit width.

default Order dec

$include <prelude.sail>
union exception = { Fault : (int, int) }

register data_buf : vector(16, bits(8))
register data_pos : int
register mem : vector(16, bits(8))
register result_width : int

val fetch : forall 'n, 'n > 0. int('n) -> bits(8 * 'n)
function fetch(n) = {
  if data_pos + n > 15 then throw(Fault(13, 0));
  let r : bits(8 * 'n) = match n {
    1 => zero_extend(data_buf[data_pos]),
    2 => {
      let lo : bits(16) = zero_extend(data_buf[data_pos]);
      let hi : bits(16) = zero_extend(data_buf[data_pos + 1]);
      lo | (hi << 8)
    },
    4 => {
      let b0 : bits(32) = zero_extend(data_buf[data_pos]);
      let b1 : bits(32) = zero_extend(data_buf[data_pos + 1]);
      let b2 : bits(32) = zero_extend(data_buf[data_pos + 2]);
      let b3 : bits(32) = zero_extend(data_buf[data_pos + 3]);
      b0 | (b1 << 8) | (b2 << 16) | (b3 << 24)
    },
    _ => sail_zeros(8 * n),
  };
  data_pos = data_pos + n;
  r
}

val write_n : forall 'n, 'n in {16, 32, 64}. (implicit('n), bits('n)) -> unit
function write_n(n, v) = {
  result_width = n;
  match n {
    16 => { mem[0] = v[7..0]; mem[1] = v[15..8] },
    32 => { mem[0] = v[7..0]; mem[1] = v[15..8]; mem[2] = v[23..16]; mem[3] = v[31..24] },
    64 => { mem[0] = v[7..0]; mem[1] = v[15..8]; mem[2] = v[23..16]; mem[3] = v[31..24];
            mem[4] = v[39..32]; mem[5] = v[47..40]; mem[6] = v[55..48]; mem[7] = v[63..56] },
  }
}

val get_os : bool -> {16, 32, 64}
function get_os(narrow) = if narrow then 16 else 32

val do_mov_imm : bool -> unit
function do_mov_imm(narrow) = {
  let os = get_os(narrow);
  // This is the exact pattern from the C7 handler:
  //   v(dest) = sign_extend(os, fetch(if os == 16 then 2 else 4))
  write_n(sign_extend(os, fetch(if os == 16 then 2 else 4)))
}

val main : unit -> unit

function main() -> unit = {
  // Set up data buffer with FF FF FF FF
  data_buf[0] = 0xFF; data_buf[1] = 0xFF;
  data_buf[2] = 0xFF; data_buf[3] = 0xFF;

  // Initialize memory with sentinel
  var i : int = 0;
  while i < 16 do { mem[i] = 0xAA; i = i + 1 };

  // Test: narrow=true → os=16 → fetch 2 bytes → sign_extend to 16 → write 2 bytes
  data_pos = 0;
  try { do_mov_imm(true) } catch { Fault(_, _) => () };

  print_int(result_width);          // must be 16
  print_int(unsigned(mem[0]));      // 0xFF = 255
  print_int(unsigned(mem[1]));      // 0xFF = 255
  print_int(unsigned(mem[2]));      // 0xAA = 170 (untouched)
  print_int(unsigned(mem[3]))       // 0xAA = 170 (untouched)
}

// EXPECT:
// 16
// 255
// 255
// 170
// 170
