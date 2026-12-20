#include <assert.h>
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

typedef struct {
  double x;
  double y;
} Vec2;

// Provided by C host, called from Awl
int64_t c_host_mul(int64_t a, int64_t b) { return a * b; }

// Exported by Awl native ARM64 object
extern int64_t awl_add_i64(int64_t a, int64_t b);
extern int64_t awl_call_c_and_add(int64_t a, int64_t b, int64_t c);
extern double awl_vec2_dot(Vec2 a, Vec2 b);
extern void awl_vec2_scale_inout(Vec2 *v, double s);
extern bool awl_is_positive(int32_t x);

int main(void) {
  assert(awl_add_i64(19, 23) == 42);
  assert(awl_call_c_and_add(6, 7, 10) == 52);

  Vec2 a = {3.0, 4.0};
  Vec2 b = {2.0, -1.0};
  double dot = awl_vec2_dot(a, b);
  assert(fabs(dot - 2.0) < 1e-12);

  awl_vec2_scale_inout(&a, 2.5);
  assert(fabs(a.x - 7.5) < 1e-12);
  assert(fabs(a.y - 10.0) < 1e-12);

  assert(awl_is_positive(5) == true);
  assert(awl_is_positive(-3) == false);
  assert(awl_is_positive(0) == false);

  puts("PASS bidirectional C <-> Awl ARM64 ABI tests");
  return 0;
}
