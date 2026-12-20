#ifndef AWL_STDLIB_H
#define AWL_STDLIB_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// ---- Strict RFC 3629 UTF-8 operations ---------------------------------------
// Rejects overlong encodings, UTF-16 surrogates (U+D800..U+DFFF), code points
// > U+10FFFF, and truncated trailing sequences.
int32_t awl_utf8_is_valid(const uint8_t *bytes, int64_t len);
int64_t awl_utf8_scalar_count(const uint8_t *bytes, int64_t len);
int32_t awl_utf8_equals(const uint8_t *a, int64_t alen, const uint8_t *b,
                        int64_t blen);
int64_t awl_utf8_find_byte(const uint8_t *bytes, int64_t len, uint8_t needle);

// NUL-terminated UTF-8 helpers for Awl `cstr(...)` interop.
int64_t awl_cstr_byte_len(const char *s);
int32_t awl_utf8_cstr_is_valid(const char *s);
int64_t awl_utf8_cstr_scalar_count(const char *s);
int32_t awl_utf8_cstr_equals(const char *a, const char *b);

// ---- Growable UTF-8 Byte Buffer ---------------------------------------------
typedef struct AwlByteBuffer AwlByteBuffer;
AwlByteBuffer *awl_bytebuf_create(int64_t initial_cap);
void awl_bytebuf_append_bytes(AwlByteBuffer *buf, const uint8_t *bytes,
                              int64_t len);
void awl_bytebuf_append_cstr(AwlByteBuffer *buf, const char *s);
int64_t awl_bytebuf_len(const AwlByteBuffer *buf);
const char *awl_bytebuf_cstr(const AwlByteBuffer *buf);
void awl_bytebuf_clear(AwlByteBuffer *buf);
void awl_bytebuf_destroy(AwlByteBuffer *buf);

// ---- Bounds-Checked Contiguous Int64 Array ----------------------------------
typedef struct AwlArray AwlArray;
AwlArray *awl_array_create(int64_t initial_cap);
int64_t awl_array_count(const AwlArray *a);
int64_t awl_array_capacity(const AwlArray *a);
void awl_array_reserve(AwlArray *a, int64_t min_cap);
void awl_array_push_i64(AwlArray *a, int64_t value);
int64_t awl_array_get_i64(const AwlArray *a, int64_t index);
void awl_array_set_i64(AwlArray *a, int64_t index, int64_t value);
int64_t awl_array_pop_i64(AwlArray *a);
void awl_array_clear(AwlArray *a);
void awl_array_destroy(AwlArray *a);

// ---- Open-Addressing Int64 -> Int64 Dictionary ------------------------------
typedef struct AwlIntMap AwlIntMap;
AwlIntMap *awl_intmap_create(int64_t initial_cap);
void awl_intmap_set(AwlIntMap *m, int64_t key, int64_t value);
int32_t awl_intmap_get(const AwlIntMap *m, int64_t key, int64_t *out_value);
int64_t awl_intmap_get_or(const AwlIntMap *m, int64_t key, int64_t fallback);
int32_t awl_intmap_contains(const AwlIntMap *m, int64_t key);
int32_t awl_intmap_remove(AwlIntMap *m, int64_t key);
int64_t awl_intmap_count(const AwlIntMap *m);
void awl_intmap_destroy(AwlIntMap *m);

// ---- Monotonic Clock & Minimal File I/O -------------------------------------
uint64_t awl_monotonic_ns(void);
int32_t awl_file_write_cstr(const char *path, const char *content);
int64_t awl_file_size(const char *path);

// ---- Generic ARC-managed Dynamic Vector Backing for Awl `[T]` ---------------
void *awl_vec_new(int64_t elem_size, int64_t initial_cap, int32_t elem_is_arc);
int64_t awl_vec_count(const void *vec);
void awl_vec_push(void *vec, const void *elem_ptr);
void *awl_vec_elem_ptr(void *vec, int64_t index);
void awl_vec_pop(void *vec, void *out_elem);

// ---- Native Awl String Operations (16-byte ABI: { ptr, i64 len }) -----------
typedef struct AwlString {
  const char *ptr;
  int64_t len;
} AwlString;

AwlString awl_str_concat(const char *a, int64_t alen, const char *b, int64_t blen);
AwlString awl_str_from_i64(int64_t v);
AwlString awl_str_from_u64(uint64_t v);
AwlString awl_str_from_f64(double v);
AwlString awl_str_from_bool(int32_t v);
int32_t awl_str_eq(const char *a, int64_t alen, const char *b, int64_t blen);

#ifdef __cplusplus
}
#endif

#endif  // AWL_STDLIB_H
