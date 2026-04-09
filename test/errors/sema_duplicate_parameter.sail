default Order dec

// Two parameters share the name `x`. The second binding would silently
// shadow the first, so half the body resolves to the wrong parameter.
function f(x : int, x : int) -> int = x

function main() -> unit = print_int(f(1, 2))

// EXPECT-ERROR:
// sema_duplicate_parameter.sail:5:21: error: duplicate parameter 'x' in function 'f'
