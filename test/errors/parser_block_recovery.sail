default Order dec

// Multiple errors in one block: the parser should recover after each
// failed statement and report errors on subsequent ones too.
function main() -> unit = {
  let x = };
  let y = };
  ()
}

// EXPECT-ERROR:
// parser_block_recovery.sail:6:11: error: expected expression, got }
// parser_block_recovery.sail:7:11: error: expected expression, got }
