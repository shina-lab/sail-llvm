// Mini bank account state machine. A vector of Account structs
// in a register, with deposit/withdraw helpers that mutate
// nested fields. Withdraw guards against insufficient balance,
// returning 1/0 for success/failure. Combines vector-of-struct
// LHS, conditional update, and a state predicate that flows
// into a return value.

default Order dec

$include <prelude.sail>
struct Account = { balance : int, owner_id : int }
register accounts : vector(4, dec, Account)

function deposit(idx : int, amt : int) -> unit =
  accounts[idx].balance = accounts[idx].balance + amt

function withdraw(idx : int, amt : int) -> int = {
  if accounts[idx].balance >= amt then {
    accounts[idx].balance = accounts[idx].balance - amt;
    1
  } else 0
}

function balance(idx : int) -> int = accounts[idx].balance

val main : unit -> unit

function main() = {
  accounts[0] = struct { balance = 0, owner_id = 1 };
  accounts[1] = struct { balance = 0, owner_id = 2 };
  deposit(0, 100);
  deposit(0, 50);
  deposit(1, 200);
  print_int(balance(0));
  print_int(balance(1));
  print_int(withdraw(0, 75));
  print_int(balance(0));
  print_int(withdraw(0, 1000));
  print_int(balance(0))
}

// EXPECT:
// 150
// 200
// 1
// 75
// 0
// 75
