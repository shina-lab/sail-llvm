// Register declared with a vector type and an initializer that
// is a literal array. The init runs at sail_register_init time
// and stores the whole vector through the register.

default Order dec

$include <prelude.sail>
function init_data() -> vector(8, dec, int) = {
  var v : vector(8, dec, int) = [0, 0, 0, 0, 0, 0, 0, 0];
  foreach (i from 0 to 7) {
    v[i] = (i + 1) * 10
  };
  v
}

register data : vector(8, dec, int) = init_data()

val main : unit -> unit

function main() = {
  foreach (i from 0 to 7) print_int(data[i])
}

// EXPECT:
// 10
// 20
// 30
// 40
// 50
// 60
// 70
// 80
