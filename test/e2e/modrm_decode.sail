// x86 ModR/M decoder that returns a human-readable mode
// description. Each call decodes the mod field via match-on-int
// (after lifting the bits(2) to int via unsigned()) into one of
// four mode strings, then concatenates with the reg/rm field
// values formatted as decimal. Closer to the real shape used in
// sail-x86's instruction printer.

default Order dec

$include <prelude.sail>
bitfield ModRM : bits(8) = { mod : 7..6, reg : 5..3, rm : 2..0 }

function decode(m : ModRM) -> string = {
  let mod_str = match unsigned(m.mod) {
    0 => "indirect",
    1 => "disp8",
    2 => "disp32",
    3 => "register",
    _ => "?"
  };
  "mod=" ^ mod_str ^ " reg=" ^ dec_str(unsigned(m.reg))
                  ^ " rm="  ^ dec_str(unsigned(m.rm))
}

val main : unit -> unit

function main() = {
  print_endline(decode(Mk_ModRM(0xc0)));
  print_endline(decode(Mk_ModRM(0x4f)));
  print_endline(decode(Mk_ModRM(0x9d)));
  print_endline(decode(Mk_ModRM(0x05)))
}

// EXPECT:
// mod=register reg=0 rm=0
// mod=disp8 reg=1 rm=7
// mod=disp32 reg=3 rm=5
// mod=indirect reg=0 rm=5
