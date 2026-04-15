default Order dec

$include <prelude.sail>
type qword = bits(64)

val mem_store : forall 'n, 'n > 0. (qword, int('n), bits('n)) -> unit
val mem_load : forall 'n, 'n > 0. (qword, int('n)) -> bits('n)

function phys_write forall 'n, 'n > 0.
    (addr : qword, n : int('n), data : bits('n)) -> unit = {
  mem_store(addr, n, data)
}

function phys_read forall 'n, 'n > 0. (addr : qword, n : int('n)) -> bits('n) = {
  mem_load(addr, n)
}

function write_word(addr : qword, data : bits(16)) -> unit =
  phys_write(addr, 16, data)

function read_word(addr : qword) -> bits(16) =
  phys_read(addr, 16)

val main : unit -> unit

function main() = {
  write_word(0x1000, 0x1000);
  write_word(0x1002, 0x02A3);
  print_int(unsigned(read_word(0x1000)));
  print_int(unsigned(read_word(0x1002)))
}

// EXPECT:
// 4096
// 675
