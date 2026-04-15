// Tiny particle simulator: a register holds a Particle struct
// containing two nested Vec3s and an int. Each step adds the
// velocity to the position, exercising deeply-nested field
// updates (\`p.pos.x = p.pos.x + p.vel.x\`) on a struct-typed
// register.

default Order dec

$include <prelude.sail>
struct Vec3 = { x : int, y : int, z : int }
struct Particle = { pos : Vec3, vel : Vec3, mass : int }

register p : Particle = struct {
  pos = struct { x = 0, y = 0, z = 0 },
  vel = struct { x = 1, y = 2, z = 3 },
  mass = 10
}

function step() -> unit = {
  p.pos.x = p.pos.x + p.vel.x;
  p.pos.y = p.pos.y + p.vel.y;
  p.pos.z = p.pos.z + p.vel.z
}

val main : unit -> unit

function main() = {
  print_int(p.pos.x); print_int(p.pos.y); print_int(p.pos.z);
  step();
  print_int(p.pos.x); print_int(p.pos.y); print_int(p.pos.z);
  step(); step();
  print_int(p.pos.x); print_int(p.pos.y); print_int(p.pos.z)
}

// EXPECT:
// 0
// 0
// 0
// 1
// 2
// 3
// 3
// 6
// 9
