/* C-side constructor for the e2e_vector test.
 * All user externs receive a state pointer as their first argument. */
typedef struct { long e[4]; } vec4;
vec4 zmk(void *state, long a, long b, long c, long d) {
  (void)state;
  vec4 v = {{a, b, c, d}};
  return v;
}
