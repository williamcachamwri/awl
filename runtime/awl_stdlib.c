#include "awl_stdlib.h"
#include "awl_runtime.h"

#include <inttypes.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

static _Noreturn void awl_stdlib_trap(const char *msg) {
  fputs("awl stdlib trap: ", stderr);
  fputs(msg ? msg : "fatal error", stderr);
  fputc('\n', stderr);
  fflush(stderr);
  __builtin_trap();
}

// ---- Strict RFC 3629 UTF-8 --------------------------------------------------

static int64_t utf8_validate_and_count(const uint8_t *bytes, int64_t len) {
  if (len < 0) return -1;
  if (len == 0) return 0;
  if (bytes == NULL) return -1;

  int64_t scalars = 0;
  int64_t i = 0;
  while (i < len) {
    uint8_t b0 = bytes[i];
    if (b0 < 0x80u) {
      i += 1;
      scalars += 1;
    } else if (b0 >= 0xC2u && b0 <= 0xDFu) {
      if (i + 1 >= len) return -1;
      uint8_t b1 = bytes[i + 1];
      if ((b1 & 0xC0u) != 0x80u) return -1;
      i += 2;
      scalars += 1;
    } else if (b0 >= 0xE0u && b0 <= 0xEFu) {
      if (i + 2 >= len) return -1;
      uint8_t b1 = bytes[i + 1];
      uint8_t b2 = bytes[i + 2];
      if ((b1 & 0xC0u) != 0x80u || (b2 & 0xC0u) != 0x80u) return -1;
      if (b0 == 0xE0u && b1 < 0xA0u) return -1;  // overlong
      if (b0 == 0xEDu && b1 >= 0xA0u) return -1;  // UTF-16 surrogate
      i += 3;
      scalars += 1;
    } else if (b0 >= 0xF0u && b0 <= 0xF4u) {
      if (i + 3 >= len) return -1;
      uint8_t b1 = bytes[i + 1];
      uint8_t b2 = bytes[i + 2];
      uint8_t b3 = bytes[i + 3];
      if ((b1 & 0xC0u) != 0x80u || (b2 & 0xC0u) != 0x80u ||
          (b3 & 0xC0u) != 0x80u) {
        return -1;
      }
      if (b0 == 0xF0u && b1 < 0x90u) return -1;  // overlong
      if (b0 == 0xF4u && b1 > 0x8Fu) return -1;  // > U+10FFFF
      i += 4;
      scalars += 1;
    } else {
      return -1;
    }
  }
  return scalars;
}

int32_t awl_utf8_is_valid(const uint8_t *bytes, int64_t len) {
  return utf8_validate_and_count(bytes, len) >= 0 ? 1 : 0;
}

int64_t awl_utf8_scalar_count(const uint8_t *bytes, int64_t len) {
  return utf8_validate_and_count(bytes, len);
}

int32_t awl_utf8_equals(const uint8_t *a, int64_t alen, const uint8_t *b,
                        int64_t blen) {
  if (alen != blen) return 0;
  if (alen <= 0) return alen == 0 ? 1 : 0;
  if (a == NULL || b == NULL) return 0;
  return memcmp(a, b, (size_t)alen) == 0 ? 1 : 0;
}

int64_t awl_utf8_find_byte(const uint8_t *bytes, int64_t len, uint8_t needle) {
  if (bytes == NULL || len <= 0) return -1;
  const uint8_t *hit = (const uint8_t *)memchr(bytes, (int)needle, (size_t)len);
  return hit ? (int64_t)(hit - bytes) : -1;
}

int64_t awl_cstr_byte_len(const char *s) {
  if (s == NULL) return 0;
  return (int64_t)strlen(s);
}

int32_t awl_utf8_cstr_is_valid(const char *s) {
  if (s == NULL) return 0;
  return awl_utf8_is_valid((const uint8_t *)s, (int64_t)strlen(s));
}

int64_t awl_utf8_cstr_scalar_count(const char *s) {
  if (s == NULL) return -1;
  return awl_utf8_scalar_count((const uint8_t *)s, (int64_t)strlen(s));
}

int32_t awl_utf8_cstr_equals(const char *a, const char *b) {
  if (a == NULL || b == NULL) return 0;
  return strcmp(a, b) == 0 ? 1 : 0;
}

// ---- Growable UTF-8 Byte Buffer ---------------------------------------------

struct AwlByteBuffer {
  char *data;
  int64_t len;
  int64_t cap;
};

static void bytebuf_ensure(AwlByteBuffer *buf, int64_t extra) {
  if (extra < 0) awl_stdlib_trap("negative byte buffer growth");
  int64_t needed = 0;
  if (__builtin_add_overflow(buf->len, extra, &needed) ||
      __builtin_add_overflow(needed, 1, &needed)) {
    awl_stdlib_trap("byte buffer size overflow");
  }
  if (needed <= buf->cap) return;
  int64_t new_cap = buf->cap > 0 ? buf->cap : 32;
  while (new_cap < needed) {
    if (__builtin_mul_overflow(new_cap, 2, &new_cap)) {
      new_cap = needed;
      break;
    }
  }
  char *nd = (char *)realloc(buf->data, (size_t)new_cap);
  if (nd == NULL) awl_stdlib_trap("out of memory growing byte buffer");
  buf->data = nd;
  buf->cap = new_cap;
}

AwlByteBuffer *awl_bytebuf_create(int64_t initial_cap) {
  if (initial_cap < 0) awl_stdlib_trap("negative byte buffer capacity");
  AwlByteBuffer *buf = (AwlByteBuffer *)calloc(1, sizeof(AwlByteBuffer));
  if (buf == NULL) awl_stdlib_trap("out of memory allocating byte buffer");
  int64_t cap = initial_cap > 0 ? initial_cap + 1 : 32;
  buf->data = (char *)malloc((size_t)cap);
  if (buf->data == NULL) {
    free(buf);
    awl_stdlib_trap("out of memory allocating byte buffer storage");
  }
  buf->data[0] = '\0';
  buf->len = 0;
  buf->cap = cap;
  return buf;
}

void awl_bytebuf_append_bytes(AwlByteBuffer *buf, const uint8_t *bytes,
                              int64_t len) {
  if (buf == NULL) awl_stdlib_trap("null byte buffer");
  if (len < 0) awl_stdlib_trap("negative append length");
  if (len == 0) return;
  if (bytes == NULL) awl_stdlib_trap("null append bytes");
  bytebuf_ensure(buf, len);
  memcpy(buf->data + buf->len, bytes, (size_t)len);
  buf->len += len;
  buf->data[buf->len] = '\0';
}

void awl_bytebuf_append_cstr(AwlByteBuffer *buf, const char *s) {
  if (s == NULL) return;
  awl_bytebuf_append_bytes(buf, (const uint8_t *)s, (int64_t)strlen(s));
}

int64_t awl_bytebuf_len(const AwlByteBuffer *buf) {
  return buf ? buf->len : 0;
}

const char *awl_bytebuf_cstr(const AwlByteBuffer *buf) {
  return (buf && buf->data) ? buf->data : "";
}

void awl_bytebuf_clear(AwlByteBuffer *buf) {
  if (buf == NULL) return;
  buf->len = 0;
  if (buf->data) buf->data[0] = '\0';
}

void awl_bytebuf_destroy(AwlByteBuffer *buf) {
  if (buf == NULL) return;
  free(buf->data);
  free(buf);
}

// ---- Bounds-Checked Contiguous Int64 Array ----------------------------------

struct AwlArray {
  int64_t *data;
  int64_t count;
  int64_t cap;
};

AwlArray *awl_array_create(int64_t initial_cap) {
  if (initial_cap < 0) awl_stdlib_trap("negative array initial capacity");
  AwlArray *a = (AwlArray *)calloc(1, sizeof(AwlArray));
  if (a == NULL) awl_stdlib_trap("out of memory allocating array");
  if (initial_cap > 0) {
    awl_array_reserve(a, initial_cap);
  }
  return a;
}

int64_t awl_array_count(const AwlArray *a) {
  return a ? a->count : 0;
}

int64_t awl_array_capacity(const AwlArray *a) {
  return a ? a->cap : 0;
}

void awl_array_reserve(AwlArray *a, int64_t min_cap) {
  if (a == NULL) awl_stdlib_trap("null array");
  if (min_cap <= a->cap) return;
  int64_t new_cap = a->cap > 0 ? a->cap : 8;
  while (new_cap < min_cap) {
    if (__builtin_mul_overflow(new_cap, 2, &new_cap)) {
      new_cap = min_cap;
      break;
    }
  }
  size_t bytes = 0;
  if (__builtin_mul_overflow((size_t)new_cap, sizeof(int64_t), &bytes)) {
    awl_stdlib_trap("array capacity byte-size overflow");
  }
  int64_t *nd = (int64_t *)realloc(a->data, bytes);
  if (nd == NULL) awl_stdlib_trap("out of memory growing array");
  a->data = nd;
  a->cap = new_cap;
}

void awl_array_push_i64(AwlArray *a, int64_t value) {
  if (a == NULL) awl_stdlib_trap("null array");
  int64_t next = 0;
  if (__builtin_add_overflow(a->count, 1, &next)) {
    awl_stdlib_trap("array count overflow");
  }
  if (next > a->cap) {
    awl_array_reserve(a, next);
  }
  a->data[a->count] = value;
  a->count = next;
}

int64_t awl_array_get_i64(const AwlArray *a, int64_t index) {
  if (a == NULL || index < 0 || index >= a->count) {
    awl_stdlib_trap("array index out of bounds");
  }
  return a->data[index];
}

void awl_array_set_i64(AwlArray *a, int64_t index, int64_t value) {
  if (a == NULL || index < 0 || index >= a->count) {
    awl_stdlib_trap("array index out of bounds");
  }
  a->data[index] = value;
}

int64_t awl_array_pop_i64(AwlArray *a) {
  if (a == NULL || a->count <= 0) {
    awl_stdlib_trap("pop on empty array");
  }
  a->count -= 1;
  return a->data[a->count];
}

void awl_array_clear(AwlArray *a) {
  if (a != NULL) a->count = 0;
}

void awl_array_destroy(AwlArray *a) {
  if (a == NULL) return;
  free(a->data);
  free(a);
}

// ---- Open-Addressing Int64 -> Int64 Dictionary ------------------------------

enum {
  SLOT_EMPTY = 0,
  SLOT_OCCUPIED = 1,
  SLOT_TOMBSTONE = 2,
};

typedef struct AwlMapSlot {
  int64_t key;
  int64_t val;
  uint8_t state;
} AwlMapSlot;

struct AwlIntMap {
  AwlMapSlot *slots;
  int64_t cap;  // always power of 2
  int64_t count;
  int64_t tombstones;
};

static uint64_t splitmix64(uint64_t x) {
  x += 0x9e3779b97f4a7c15ull;
  x = (x ^ (x >> 30)) * 0xbf58476d1ce4e5b9ull;
  x = (x ^ (x >> 27)) * 0x94d049bb133111ebull;
  return x ^ (x >> 31);
}

static int64_t next_pow2(int64_t n) {
  int64_t p = 16;
  while (p < n) {
    if (__builtin_mul_overflow(p, 2, &p)) {
      awl_stdlib_trap("intmap capacity overflow");
    }
  }
  return p;
}

static void intmap_rehash(AwlIntMap *m, int64_t new_cap) {
  new_cap = next_pow2(new_cap);
  AwlMapSlot *ns = (AwlMapSlot *)calloc((size_t)new_cap, sizeof(AwlMapSlot));
  if (ns == NULL) awl_stdlib_trap("out of memory rehashing intmap");
  uint64_t mask = (uint64_t)(new_cap - 1);
  for (int64_t i = 0; i < m->cap; ++i) {
    if (m->slots[i].state == SLOT_OCCUPIED) {
      uint64_t idx = splitmix64((uint64_t)m->slots[i].key) & mask;
      while (ns[idx].state == SLOT_OCCUPIED) {
        idx = (idx + 1) & mask;
      }
      ns[idx] = m->slots[i];
    }
  }
  free(m->slots);
  m->slots = ns;
  m->cap = new_cap;
  m->tombstones = 0;
}

AwlIntMap *awl_intmap_create(int64_t initial_cap) {
  if (initial_cap < 0) awl_stdlib_trap("negative intmap capacity");
  AwlIntMap *m = (AwlIntMap *)calloc(1, sizeof(AwlIntMap));
  if (m == NULL) awl_stdlib_trap("out of memory allocating intmap");
  intmap_rehash(m, initial_cap > 0 ? initial_cap * 2 : 16);
  return m;
}

void awl_intmap_set(AwlIntMap *m, int64_t key, int64_t value) {
  if (m == NULL) awl_stdlib_trap("null intmap");
  if ((m->count + m->tombstones + 1) * 10 >= m->cap * 7) {
    int64_t target = (m->count * 2 >= m->cap) ? (m->cap * 2) : m->cap;
    intmap_rehash(m, target);
  }
  uint64_t mask = (uint64_t)(m->cap - 1);
  uint64_t idx = splitmix64((uint64_t)key) & mask;
  int64_t first_tomb = -1;
  for (;;) {
    AwlMapSlot *s = &m->slots[idx];
    if (s->state == SLOT_EMPTY) {
      AwlMapSlot *dst = (first_tomb >= 0) ? &m->slots[first_tomb] : s;
      if (first_tomb >= 0) m->tombstones -= 1;
      dst->key = key;
      dst->val = value;
      dst->state = SLOT_OCCUPIED;
      m->count += 1;
      return;
    }
    if (s->state == SLOT_OCCUPIED && s->key == key) {
      s->val = value;
      return;
    }
    if (s->state == SLOT_TOMBSTONE && first_tomb < 0) {
      first_tomb = (int64_t)idx;
    }
    idx = (idx + 1) & mask;
  }
}

int32_t awl_intmap_get(const AwlIntMap *m, int64_t key, int64_t *out_value) {
  if (m == NULL || m->cap == 0) return 0;
  uint64_t mask = (uint64_t)(m->cap - 1);
  uint64_t idx = splitmix64((uint64_t)key) & mask;
  for (;;) {
    const AwlMapSlot *s = &m->slots[idx];
    if (s->state == SLOT_EMPTY) return 0;
    if (s->state == SLOT_OCCUPIED && s->key == key) {
      if (out_value != NULL) *out_value = s->val;
      return 1;
    }
    idx = (idx + 1) & mask;
  }
}

int64_t awl_intmap_get_or(const AwlIntMap *m, int64_t key, int64_t fallback) {
  int64_t v = fallback;
  (void)awl_intmap_get(m, key, &v);
  return v;
}

int32_t awl_intmap_contains(const AwlIntMap *m, int64_t key) {
  return awl_intmap_get(m, key, NULL);
}

int32_t awl_intmap_remove(AwlIntMap *m, int64_t key) {
  if (m == NULL || m->cap == 0) return 0;
  uint64_t mask = (uint64_t)(m->cap - 1);
  uint64_t idx = splitmix64((uint64_t)key) & mask;
  for (;;) {
    AwlMapSlot *s = &m->slots[idx];
    if (s->state == SLOT_EMPTY) return 0;
    if (s->state == SLOT_OCCUPIED && s->key == key) {
      s->state = SLOT_TOMBSTONE;
      m->count -= 1;
      m->tombstones += 1;
      return 1;
    }
    idx = (idx + 1) & mask;
  }
}

int64_t awl_intmap_count(const AwlIntMap *m) {
  return m ? m->count : 0;
}

void awl_intmap_destroy(AwlIntMap *m) {
  if (m == NULL) return;
  free(m->slots);
  free(m);
}

// ---- Monotonic Clock & Minimal File I/O -------------------------------------

uint64_t awl_monotonic_ns(void) {
  struct timespec ts;
#if defined(__APPLE__) && defined(CLOCK_UPTIME_RAW)
  clock_gettime(CLOCK_UPTIME_RAW, &ts);
#else
  clock_gettime(CLOCK_MONOTONIC, &ts);
#endif
  return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
}

int32_t awl_file_write_cstr(const char *path, const char *content) {
  if (path == NULL || content == NULL) return 0;
  FILE *f = fopen(path, "wb");
  if (f == NULL) return 0;
  size_t len = strlen(content);
  size_t wrote = fwrite(content, 1, len, f);
  int close_rc = fclose(f);
  return (wrote == len && close_rc == 0) ? 1 : 0;
}

int64_t awl_file_size(const char *path) {
  if (path == NULL) return -1;
  struct stat st;
  if (stat(path, &st) != 0) return -1;
  return (int64_t)st.st_size;
}

// ---- Generic ARC-managed Dynamic Vector Backing for Awl `[T]` ---------------

typedef struct AwlVec {
  awl_object_header hdr;
  uint8_t *data;
  int64_t count;
  int64_t cap;
  int64_t elem_size;
  int32_t elem_is_arc;
} AwlVec;

static void awl_vec_deinit(void *raw) {
  AwlVec *v = (AwlVec *)raw;
  if (v->elem_is_arc && v->data && v->elem_size == (int64_t)sizeof(void *)) {
    void **ptrs = (void **)v->data;
    for (int64_t i = 0; i < v->count; ++i) {
      if (ptrs[i]) awl_release(ptrs[i]);
    }
  }
  free(v->data);
  v->data = NULL;
  v->count = 0;
  v->cap = 0;
}

static const awl_type_descriptor kAwlVecDesc = {
    "AwlArray",
    (uint32_t)sizeof(AwlVec),
    (uint32_t)_Alignof(AwlVec),
    awl_vec_deinit,
    NULL,
    NULL,
};

static void awl_vec_reserve_internal(AwlVec *v, int64_t min_cap) {
  if (min_cap <= v->cap) return;
  int64_t new_cap = v->cap > 0 ? v->cap : 8;
  while (new_cap < min_cap) {
    if (__builtin_mul_overflow(new_cap, 2, &new_cap)) {
      new_cap = min_cap;
      break;
    }
  }
  size_t bytes = 0;
  if (__builtin_mul_overflow((size_t)new_cap, (size_t)v->elem_size, &bytes)) {
    awl_stdlib_trap("vector byte size overflow");
  }
  uint8_t *nd = (uint8_t *)realloc(v->data, bytes);
  if (nd == NULL) awl_stdlib_trap("out of memory growing [T] array");
  v->data = nd;
  v->cap = new_cap;
}

void *awl_vec_new(int64_t elem_size, int64_t initial_cap, int32_t elem_is_arc) {
  if (elem_size <= 0 || initial_cap < 0) {
    awl_stdlib_trap("invalid [T] array parameters");
  }
  AwlVec *v = (AwlVec *)awl_alloc_object(&kAwlVecDesc);
  v->elem_size = elem_size;
  v->elem_is_arc = elem_is_arc;
  if (initial_cap > 0) {
    awl_vec_reserve_internal(v, initial_cap);
  }
  return v;
}

int64_t awl_vec_count(const void *vec) {
  if (vec == NULL) return 0;
  return ((const AwlVec *)vec)->count;
}

void awl_vec_push(void *vec, const void *elem_ptr) {
  if (vec == NULL || elem_ptr == NULL) awl_stdlib_trap("null [T] push");
  AwlVec *v = (AwlVec *)vec;
  int64_t next = 0;
  if (__builtin_add_overflow(v->count, 1, &next)) {
    awl_stdlib_trap("[T] array count overflow");
  }
  if (next > v->cap) {
    awl_vec_reserve_internal(v, next);
  }
  uint8_t *dst = v->data + (size_t)v->count * (size_t)v->elem_size;
  memcpy(dst, elem_ptr, (size_t)v->elem_size);
  if (v->elem_is_arc && v->elem_size == (int64_t)sizeof(void *)) {
    void *obj = *(void **)dst;
    if (obj) awl_retain(obj);
  }
  v->count = next;
}

void *awl_vec_elem_ptr(void *vec, int64_t index) {
  if (vec == NULL) awl_stdlib_trap("null [T] index");
  AwlVec *v = (AwlVec *)vec;
  if (index < 0 || index >= v->count) {
    awl_stdlib_trap("[T] array index out of bounds");
  }
  return v->data + (size_t)index * (size_t)v->elem_size;
}

void awl_vec_pop(void *vec, void *out_elem) {
  if (vec == NULL || out_elem == NULL) awl_stdlib_trap("null [T] pop");
  AwlVec *v = (AwlVec *)vec;
  if (v->count <= 0) {
    awl_stdlib_trap("pop on empty [T] array");
  }
  v->count -= 1;
  uint8_t *src = v->data + (size_t)v->count * (size_t)v->elem_size;
  memcpy(out_elem, src, (size_t)v->elem_size);
}

// ---- Native Awl String Operations (thread-safe atexit-cleaned pool) ---------

typedef struct AwlStrChunk {
  struct AwlStrChunk *next;
  char bytes[1];
} AwlStrChunk;

static pthread_mutex_t g_str_mu = PTHREAD_MUTEX_INITIALIZER;
static AwlStrChunk *g_str_chunks = NULL;
static int g_str_atexit_reg = 0;

static void awl_str_pool_cleanup(void) {
  pthread_mutex_lock(&g_str_mu);
  AwlStrChunk *c = g_str_chunks;
  g_str_chunks = NULL;
  pthread_mutex_unlock(&g_str_mu);
  while (c) {
    AwlStrChunk *next = c->next;
    free(c);
    c = next;
  }
}

static char *awl_str_alloc(size_t len) {
  size_t total = 0;
  if (__builtin_add_overflow(sizeof(AwlStrChunk), len, &total)) {
    awl_stdlib_trap("string length overflow");
  }
  AwlStrChunk *c = (AwlStrChunk *)malloc(total);
  if (!c) awl_stdlib_trap("out of memory allocating String");
  pthread_mutex_lock(&g_str_mu);
  if (!g_str_atexit_reg) {
    g_str_atexit_reg = 1;
    atexit(awl_str_pool_cleanup);
  }
  c->next = g_str_chunks;
  g_str_chunks = c;
  pthread_mutex_unlock(&g_str_mu);
  c->bytes[len] = '\0';
  return c->bytes;
}

AwlString awl_str_concat(const char *a, int64_t alen, const char *b, int64_t blen) {
  if (alen < 0) alen = 0;
  if (blen < 0) blen = 0;
  int64_t total = 0;
  if (__builtin_add_overflow(alen, blen, &total)) {
    awl_stdlib_trap("string concatenation overflow");
  }
  char *buf = awl_str_alloc((size_t)total);
  if (alen > 0 && a) memcpy(buf, a, (size_t)alen);
  if (blen > 0 && b) memcpy(buf + alen, b, (size_t)blen);
  AwlString out;
  out.ptr = buf;
  out.len = total;
  return out;
}

AwlString awl_str_from_i64(int64_t v) {
  char tmp[32];
  int n = snprintf(tmp, sizeof(tmp), "%" PRId64, v);
  if (n < 0) n = 0;
  char *buf = awl_str_alloc((size_t)n);
  memcpy(buf, tmp, (size_t)n);
  AwlString out = {buf, (int64_t)n};
  return out;
}

AwlString awl_str_from_u64(uint64_t v) {
  char tmp[32];
  int n = snprintf(tmp, sizeof(tmp), "%" PRIu64, v);
  if (n < 0) n = 0;
  char *buf = awl_str_alloc((size_t)n);
  memcpy(buf, tmp, (size_t)n);
  AwlString out = {buf, (int64_t)n};
  return out;
}

AwlString awl_str_from_f64(double v) {
  char tmp[64];
  int n = snprintf(tmp, sizeof(tmp), "%.6g", v);
  if (n < 0) n = 0;
  char *buf = awl_str_alloc((size_t)n);
  memcpy(buf, tmp, (size_t)n);
  AwlString out = {buf, (int64_t)n};
  return out;
}

AwlString awl_str_from_bool(int32_t v) {
  AwlString out;
  if (v != 0) {
    out.ptr = "true";
    out.len = 4;
  } else {
    out.ptr = "false";
    out.len = 5;
  }
  return out;
}

int32_t awl_str_eq(const char *a, int64_t alen, const char *b, int64_t blen) {
  if (alen != blen) return 0;
  if (alen <= 0) return 1;
  if (!a || !b) return 0;
  return memcmp(a, b, (size_t)alen) == 0 ? 1 : 0;
}
