default Order dec

// `function` keyword followed immediately by `=` — no name. Should be
// caught by the parser's "expected function name" path in parser.cc.
function = { print_endline("x") }

// EXPECT-ERROR:
// parser_missing_function_name.sail:5:10: error: expected function name
