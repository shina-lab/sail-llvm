// Reproduces: an int-typed value reaching a polymorphic bits extern.
// When a function parameter is typed as int by the specializer but
// the callee expects bits('n) (lbits), the lowerer must convert.

default Order dec

val mem_store : forall 'n, 'n > 0. (bits(64), int('n), bits('n)) -> unit
val mem_load : forall 'n, 'n > 0. (bits(64), int('n)) -> bits('n)

// write_data takes bits('n) but the specializer may type it as int
// when called from push_int below.
function write_data forall 'n, 'n > 0. (addr : bits(64), n : int('n), data : bits('n)) -> unit = {
  mem_store(addr, n, data)
}

// push_int takes int and passes to write_data.
// Sail's type system implicitly converts int -> bits('n).
function push_int(addr : bits(64), v : int) -> unit = {
  write_data(addr, 64, to_bits(64, v))
}

function main() = {
  push_int(0x1000, 42);
  let r : bits(64) = mem_load(0x1000, 64);
  print_int(unsigned(r[31..0]))
}

// EXPECT:
// 42
