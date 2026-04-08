// Register declared with a vector type and an initializer that
// is a literal array. The init runs at sail_register_init time
// and stores the whole vector through the register.

default Order dec

register data : vector(8, dec, int) = [10, 20, 30, 40, 50, 60, 70, 80]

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
