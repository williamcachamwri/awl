#include <cstdint>
#include <cstring>
#include <iostream>
#include <string>

#include "awl_stdlib.h"

namespace {

int g_failures = 0;

void expect(bool cond, const char *msg) {
  if (!cond) {
    std::cerr << "FAIL: " << msg << "\n";
    ++g_failures;
  }
}

void test_utf8() {
  // Valid ASCII + Vietnamese + 4-byte emoji
  const char *ascii = "Awl 0.1";
  expect(awl_utf8_cstr_is_valid(ascii) == 1, "ASCII is valid UTF-8");
  expect(awl_utf8_cstr_scalar_count(ascii) == 7, "ASCII scalar count");

  const char *vi = "Ti\xE1\xBA\xBFng Vi\xE1\xBB\x87t \xF0\x9F\x9A\x80";  // "Tiếng Việt 🚀"
  expect(awl_utf8_cstr_is_valid(vi) == 1, "Vietnamese + 4-byte emoji valid UTF-8");
  expect(awl_utf8_cstr_scalar_count(vi) == 12, "Vietnamese + emoji scalar count == 12");

  // Invalid UTF-8 edge cases (RFC 3629)
  const uint8_t overlong_nul[] = {0xC0, 0x80};
  const uint8_t surrogate[] = {0xED, 0xA0, 0x80};
  const uint8_t above_max[] = {0xF4, 0x90, 0x80, 0x80};
  const uint8_t truncated[] = {0xE2, 0x82};
  const uint8_t stray_cont[] = {0x80};
  expect(awl_utf8_is_valid(overlong_nul, 2) == 0, "reject overlong NUL C0 80");
  expect(awl_utf8_is_valid(surrogate, 3) == 0, "reject UTF-16 surrogate ED A0 80");
  expect(awl_utf8_is_valid(above_max, 4) == 0, "reject > U+10FFFF F4 90 80 80");
  expect(awl_utf8_is_valid(truncated, 2) == 0, "reject truncated 3-byte sequence");
  expect(awl_utf8_is_valid(stray_cont, 1) == 0, "reject stray continuation byte");
  expect(awl_utf8_scalar_count(surrogate, 3) == -1, "invalid UTF-8 returns -1 scalars");
  expect(awl_utf8_is_valid(nullptr, -1) == 0, "reject negative length");
  expect(awl_utf8_is_valid(nullptr, 0) == 1, "empty slice is valid UTF-8");

  // ByteBuffer growth & clear
  AwlByteBuffer *bb = awl_bytebuf_create(4);
  awl_bytebuf_append_cstr(bb, "Awl");
  awl_bytebuf_append_cstr(bb, "-native-");
  awl_bytebuf_append_cstr(bb, "stdlib");
  expect(awl_bytebuf_len(bb) == 17, "bytebuf len == 17");
  expect(awl_utf8_cstr_equals(awl_bytebuf_cstr(bb), "Awl-native-stdlib") == 1,
         "bytebuf content matches");
  awl_bytebuf_clear(bb);
  expect(awl_bytebuf_len(bb) == 0, "bytebuf clear resets length");
  awl_bytebuf_destroy(bb);
}

void test_array() {
  AwlArray *a = awl_array_create(2);
  for (int64_t i = 0; i < 10000; ++i) {
    awl_array_push_i64(a, i * 3 + 1);
  }
  expect(awl_array_count(a) == 10000, "array count == 10000");
  expect(awl_array_capacity(a) >= 10000, "array capacity >= 10000");
  expect(awl_array_get_i64(a, 0) == 1, "array[0] == 1");
  expect(awl_array_get_i64(a, 9999) == 29998, "array[9999] == 29998");
  awl_array_set_i64(a, 500, -42);
  expect(awl_array_get_i64(a, 500) == -42, "array set/get");
  int64_t popped = awl_array_pop_i64(a);
  expect(popped == 29998 && awl_array_count(a) == 9999, "array pop");
  awl_array_clear(a);
  expect(awl_array_count(a) == 0, "array clear");
  awl_array_destroy(a);
}

void test_intmap() {
  AwlIntMap *m = awl_intmap_create(4);
  for (int64_t k = -2500; k < 2500; ++k) {
    awl_intmap_set(m, k, k * k);
  }
  expect(awl_intmap_count(m) == 5000, "intmap count == 5000");
  for (int64_t k = -2500; k < 2500; ++k) {
    int64_t v = 0;
    if (!awl_intmap_get(m, k, &v) || v != k * k) {
      expect(false, "intmap lookup mismatch");
      break;
    }
  }
  // Overwrite + tombstone deletions + re-insert
  awl_intmap_set(m, 42, 999999);
  expect(awl_intmap_get_or(m, 42, -1) == 999999, "intmap overwrite");
  for (int64_t k = -2000; k < 2000; ++k) {
    if (awl_intmap_remove(m, k) != 1) {
      expect(false, "intmap remove failed");
      break;
    }
  }
  expect(awl_intmap_count(m) == 1000, "intmap count after 4000 removals == 1000");
  expect(awl_intmap_contains(m, 42) == 0, "removed key absent");
  expect(awl_intmap_get_or(m, 42, -7) == -7, "removed key returns fallback");
  expect(awl_intmap_get_or(m, 2499, -1) == 2499LL * 2499LL, "surviving key intact");

  // Re-insert into tombstoned table
  for (int64_t k = 0; k < 1000; ++k) {
    awl_intmap_set(m, k, k + 10);
  }
  expect(awl_intmap_count(m) == 2000, "intmap count after re-insert == 2000");
  expect(awl_intmap_get_or(m, 555, -1) == 565, "re-inserted key intact");
  awl_intmap_destroy(m);
}

void test_clock() {
  uint64_t t0 = awl_monotonic_ns();
  uint64_t t1 = awl_monotonic_ns();
  expect(t0 > 0 && t1 >= t0, "monotonic clock must be non-zero and non-decreasing");
}

}  // namespace

int main() {
  test_utf8();
  test_array();
  test_intmap();
  test_clock();
  if (g_failures == 0) {
    std::cout << "PASS Awl stdlib UTF-8, ByteBuffer, Array, IntMap, and Clock tests\n";
    return 0;
  }
  return 1;
}
