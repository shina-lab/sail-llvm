// Tests that exception payloads preserve their bits type through
// throw/catch. A bits(32) thrown as an exception payload should
// retain its bits(32) type when caught, not become int(64).

default Order dec

$include <prelude.sail>
union exception = {
  MyError : (int, bits(32))
}

val mem_store : forall 'n, 'n > 0. (bits(64), int('n), bits('n)) -> unit
val mem_load : forall 'n, 'n > 0. (bits(64), int('n)) -> bits('n)

val push : forall 'n, 8 <= 'n & 'n <= 64. (implicit('n), bits(64), bits('n)) -> unit
function push(n, addr, data) =
  mem_store(addr, n, data)

function thrower() -> unit =
  throw MyError(42, 0xDEADBEEF)

val main : unit -> unit

function main() = {
  // Initialize: 8 bytes of 0xAA at 0x1000
  mem_store(0x1000, 64, 0xAAAAAAAAAAAAAAAA);

  try {
    thrower()
  } catch {
    MyError(_, err_code) => {
      // err_code should be bits(32) → implicit 'n = 32 → write 4 bytes.
      // If err_code is int(64) → implicit 'n = 64 → write 8 bytes,
      // overwriting bytes 4-7 with zeros.
      push(0x1000, err_code)
    }
  };

  let v : bits(64) = mem_load(0x1000, 64);
  // If 32-bit write: bytes 0-3 = EF BE AD DE, bytes 4-7 = AA AA AA AA
  // If 64-bit write: bytes 0-3 = EF BE AD DE, bytes 4-7 = 00 00 00 00
  print_int(unsigned(v[39..32]))  // byte 4: should be 0xAA=170, not 0
}

// EXPECT:
// 170
