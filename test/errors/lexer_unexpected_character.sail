default Order dec

// A stray backslash — not part of Sail's grammar — should hit the lexer's
// "unexpected character" path in lexer.cc.
function main() = \

// EXPECT-ERROR:
// lexer_unexpected_character.sail:5:19: error: unexpected character: \
