/* C-side constructor for the e2e_vector test.
 * All user externs receive a state pointer as their first argument. */
typedef struct { __int128 e[4]; } vec4;
vec4 zmk(void *state, __int128 a, __int128 b, __int128 c, __int128 d) {
  (void)state;
  vec4 v = {{a, b, c, d}};
  return v;
}
