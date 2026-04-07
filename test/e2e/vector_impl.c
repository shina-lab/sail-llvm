/* C-side constructor for the e2e_vector test. */
typedef struct { long e[4]; } vec4;
vec4 mk(long a, long b, long c, long d) {
  vec4 v = {{a, b, c, d}};
  return v;
}
