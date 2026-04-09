default Order dec

// `funtion` is one edit away from `function`. The parser used to
// emit "expected top-level declaration, got identifier" with no
// hint and the user had to spot the typo manually. The Levenshtein
// nearest-match against the keyword list now suggests the right
// spelling as a `did you mean` note.
funtion main() -> unit = ()

// EXPECT-ERROR:
// parser_keyword_typo.sail:8:1: error: expected top-level declaration, got identifier
// parser_keyword_typo.sail:8:1: note: did you mean 'function'?
