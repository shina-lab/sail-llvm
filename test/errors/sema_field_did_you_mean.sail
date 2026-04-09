default Order dec

struct Account = { balance : int, owner_id : int }
register acc : Account

function main() -> unit = {
  acc = struct { balance = 0, owner_id = 0 };
  // `balanc` is one edit away from `balance`. The Levenshtein-based
  // nearest-match search should suggest the right field as a
  // secondary `note: did you mean 'balance'?` span.
  print_int(acc.balanc)
}

// EXPECT-ERROR:
// sema_field_did_you_mean.sail:11:13: error: no field 'balanc' on struct 'Account'
// sema_field_did_you_mean.sail:11:13: note: did you mean 'balance'?
