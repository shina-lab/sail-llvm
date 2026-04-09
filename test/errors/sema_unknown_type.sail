default Order dec

struct Account = { balance : int, owner_id : int }

// `Acount` is one edit away from `Account`. The unknown-type check
// should fire AND the Levenshtein nearest-match should suggest the
// right name. Skipped on Unknown-resolved names that aren't close
// to anything in scope, so legitimately-unmodeled type names stay
// quiet.
function get_balance(a : Acount) -> int = a.balance

function main() -> unit = ()

// EXPECT-ERROR:
// sema_unknown_type.sail:10:26: error: unknown type 'Acount'
// sema_unknown_type.sail:10:26: note: did you mean 'Account'?
