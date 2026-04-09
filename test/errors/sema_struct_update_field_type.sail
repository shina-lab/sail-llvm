default Order dec

struct Account = { balance : int, owner_name : string }
register acc : Account

function main() -> unit = {
  acc = struct { balance = 0, owner_name = "alice" };
  // `balance` is declared int, but the update assigns a string.
  // Without this check the binding silently produced a wrong-typed
  // field that crashed downstream in IR lowering.
  acc = { acc with balance = "oops" };
  print_int(acc.balance)
}

// EXPECT-ERROR:
// sema_struct_update_field_type.sail:11:30: error: field 'balance' on struct 'Account' expects int, got string
