default Order dec

// A string literal that reaches EOF without a closing quote.
function main() = "hello

// EXPECT-ERROR:
// lexer_unterminated_string.sail:4:19: error: unterminated string literal
