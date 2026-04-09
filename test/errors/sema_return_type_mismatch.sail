default Order dec

val f : int -> string

// Body is a literal int, but the val spec says string.
function f(x) = 42

function main() -> unit = print_int(f(1))

// EXPECT-ERROR:
// error: function 'f' declared to return string but body has type int
