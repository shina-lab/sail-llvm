default Order dec

val f : int -> string

// Body is a literal int, but the val spec says string.
function f(x) = 42

function main() -> unit = {
  print_int(f(1));
  let y : int = "force error";
}

// EXPECT-ERROR:
// warning: function 'f' declared to return string but body has type int
// error: let annotation says int but value has type string
