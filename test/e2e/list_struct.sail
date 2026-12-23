default Order dec
$include <prelude.sail>

struct entry = {
  tag : bits(64),
  addr : bits(64),
  valid : bool,
}

register cache : list(entry) = [||]

val lookup : (list(entry), bits(64)) -> bits(64)
function lookup(xs, key) = match xs {
  [||] => 0x0000000000000000,
  e :: rest => if e.valid & e.tag == key then e.addr else lookup(rest, key),
}

val main : unit -> unit
function main() = {
  let key = 0x0102030405060708;
  let e : entry = struct {tag = key, addr = 0x0123456789abcdef, valid = true};
  cache = e :: cache;
  cache = {e with valid = false, addr = key} :: cache;
  assert(lookup(cache, key) == e.addr);
  print_endline("ok")
}

// EXPECT:
// ok
