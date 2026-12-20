#include "awl_runtime.h"

#include <stdio.h>
#include <stdlib.h>

_Noreturn void awl_trap_overflow(void) {
  fputs("awl runtime trap: integer arithmetic overflow\n", stderr);
  fflush(stderr);
  __builtin_trap();
}

_Noreturn void awl_trap_div_zero(void) {
  fputs("awl runtime trap: integer division by zero or signed overflow\n", stderr);
  fflush(stderr);
  __builtin_trap();
}

_Noreturn void awl_trap_shift(void) {
  fputs("awl runtime trap: shift count out of range\n", stderr);
  fflush(stderr);
  __builtin_trap();
}

_Noreturn void awl_trap_assert(const char *msg) {
  fputs("awl runtime trap: assertion failed", stderr);
  if (msg && msg[0] != '\0') {
    fputs(": ", stderr);
    fputs(msg, stderr);
  }
  fputc('\n', stderr);
  fflush(stderr);
  __builtin_trap();
}

void awl_print_i64(int64_t value) {
  printf("%lld\n", (long long)value);
}

void awl_print_f64(double value) {
  printf("%.15g\n", value);
}

void awl_print_str(const char *ptr, int64_t len) {
  if (ptr && len > 0) {
    fwrite(ptr, 1, (size_t)len, stdout);
  }
  fputc('\n', stdout);
}
