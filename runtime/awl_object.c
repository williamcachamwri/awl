#include "awl_runtime.h"

#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static _Atomic uint64_t g_retain_ops = 0;
static _Atomic uint64_t g_release_ops = 0;
static _Atomic uint64_t g_live_objects = 0;

// Low 60 bits store strong_rc; bit 60 marks whether this object has ever been
// registered in the weak reference side-table so strong-only objects pay zero
// lock overhead on retain/release/dealloc.
static const int64_t kWeakBit = ((int64_t)1 << 60);
static const int64_t kCountMask = (((int64_t)1 << 60) - 1);

typedef struct AwlWeakSlotNode {
  void **slot;
  struct AwlWeakSlotNode *next;
} AwlWeakSlotNode;

typedef struct AwlWeakBucket {
  void *obj;
  AwlWeakSlotNode *slots;
  struct AwlWeakBucket *next;
} AwlWeakBucket;

#define AWL_WEAK_BUCKETS 256u
static pthread_mutex_t g_weak_mu = PTHREAD_MUTEX_INITIALIZER;
static AwlWeakBucket *g_weak_table[AWL_WEAK_BUCKETS];

static uint32_t weak_hash_ptr(const void *p) {
  uintptr_t x = (uintptr_t)p;
  x ^= x >> 16;
  x *= 0x45d9f3bu;
  x ^= x >> 16;
  return (uint32_t)(x & (AWL_WEAK_BUCKETS - 1u));
}

static void weak_unregister_locked(void *obj, void **slot) {
  if (!obj || !slot) return;
  uint32_t h = weak_hash_ptr(obj);
  AwlWeakBucket **bp = &g_weak_table[h];
  while (*bp) {
    AwlWeakBucket *b = *bp;
    if (b->obj == obj) {
      AwlWeakSlotNode **np = &b->slots;
      while (*np) {
        if ((*np)->slot == slot) {
          AwlWeakSlotNode *dead = *np;
          *np = dead->next;
          free(dead);
          break;
        }
        np = &(*np)->next;
      }
      if (b->slots == NULL) {
        *bp = b->next;
        free(b);
      }
      return;
    }
    bp = &b->next;
  }
}

static void weak_register_locked(void *obj, void **slot) {
  uint32_t h = weak_hash_ptr(obj);
  AwlWeakBucket *b = g_weak_table[h];
  while (b && b->obj != obj) b = b->next;
  if (!b) {
    b = (AwlWeakBucket *)calloc(1, sizeof(AwlWeakBucket));
    if (!b) awl_trap_assert("out of memory in weak table");
    b->obj = obj;
    b->next = g_weak_table[h];
    g_weak_table[h] = b;
  }
  AwlWeakSlotNode *node = (AwlWeakSlotNode *)malloc(sizeof(AwlWeakSlotNode));
  if (!node) awl_trap_assert("out of memory in weak slot node");
  node->slot = slot;
  node->next = b->slots;
  b->slots = node;
}

static void weak_zero_all_for_obj_locked(void *obj) {
  uint32_t h = weak_hash_ptr(obj);
  AwlWeakBucket **bp = &g_weak_table[h];
  while (*bp) {
    AwlWeakBucket *b = *bp;
    if (b->obj == obj) {
      *bp = b->next;
      AwlWeakSlotNode *n = b->slots;
      while (n) {
        AwlWeakSlotNode *next = n->next;
        *(n->slot) = NULL;
        free(n);
        n = next;
      }
      free(b);
      return;
    }
    bp = &b->next;
  }
}

void *awl_alloc_object(const awl_type_descriptor *desc) {
  if (!desc || desc->instance_size < sizeof(awl_object_header)) {
    awl_trap_assert("invalid awl_type_descriptor");
  }
  size_t align = desc->instance_align < sizeof(void *) ? sizeof(void *) : desc->instance_align;
  size_t size = (desc->instance_size + align - 1u) / align * align;
  void *mem = NULL;
  if (posix_memalign(&mem, align, size) != 0 || !mem) {
    fputs("awl runtime trap: out of memory\n", stderr);
    __builtin_trap();
  }
  memset(mem, 0, size);
  awl_object_header *hdr = (awl_object_header *)mem;
  hdr->descriptor = desc;
  atomic_init(&hdr->strong_rc, 1);
  atomic_fetch_add_explicit(&g_live_objects, 1, memory_order_relaxed);
  return mem;
}

void awl_retain(void *obj) {
  if (!obj) return;
  awl_object_header *hdr = (awl_object_header *)obj;
  int64_t prev = atomic_fetch_add_explicit(&hdr->strong_rc, 1, memory_order_relaxed);
  if ((prev & kCountMask) <= 0) {
    awl_trap_assert("retain on deallocated object");
  }
  atomic_fetch_add_explicit(&g_retain_ops, 1, memory_order_relaxed);
}

void awl_release(void *obj) {
  if (!obj) return;
  awl_object_header *hdr = (awl_object_header *)obj;
  atomic_fetch_add_explicit(&g_release_ops, 1, memory_order_relaxed);
  int64_t prev = atomic_fetch_sub_explicit(&hdr->strong_rc, 1, memory_order_acq_rel);
  int64_t prev_count = prev & kCountMask;
  if (prev_count <= 0) {
    awl_trap_assert("over-release of awl object");
  }
  if (prev_count == 1) {
    if ((prev & kWeakBit) != 0) {
      pthread_mutex_lock(&g_weak_mu);
      weak_zero_all_for_obj_locked(obj);
      pthread_mutex_unlock(&g_weak_mu);
    }
    if (hdr->descriptor && hdr->descriptor->deinit) {
      hdr->descriptor->deinit(obj);
    }
    atomic_fetch_sub_explicit(&g_live_objects, 1, memory_order_relaxed);
    free(obj);
  }
}

int64_t awl_retain_count(const void *obj) {
  if (!obj) return 0;
  const awl_object_header *hdr = (const awl_object_header *)obj;
  return atomic_load_explicit(&hdr->strong_rc, memory_order_acquire) & kCountMask;
}

void awl_weak_assign(void **slot, void *obj) {
  if (!slot) return;
  pthread_mutex_lock(&g_weak_mu);
  void *old_obj = *slot;
  if (old_obj == obj) {
    pthread_mutex_unlock(&g_weak_mu);
    return;
  }
  if (old_obj != NULL) {
    weak_unregister_locked(old_obj, slot);
    *slot = NULL;
  }
  if (obj != NULL) {
    awl_object_header *hdr = (awl_object_header *)obj;
    int64_t cur = atomic_load_explicit(&hdr->strong_rc, memory_order_acquire);
    int alive = 0;
    while ((cur & kCountMask) > 0) {
      if ((cur & kWeakBit) != 0) {
        alive = 1;
        break;
      }
      if (atomic_compare_exchange_weak_explicit(
              &hdr->strong_rc, &cur, cur | kWeakBit, memory_order_acq_rel,
              memory_order_acquire)) {
        alive = 1;
        break;
      }
    }
    if (alive) {
      weak_register_locked(obj, slot);
      *slot = obj;
    } else {
      *slot = NULL;
    }
  }
  pthread_mutex_unlock(&g_weak_mu);
}

void *awl_weak_load_strong(void **slot) {
  if (!slot) return NULL;
  pthread_mutex_lock(&g_weak_mu);
  void *obj = *slot;
  void *result = NULL;
  if (obj != NULL) {
    awl_object_header *hdr = (awl_object_header *)obj;
    int64_t cur = atomic_load_explicit(&hdr->strong_rc, memory_order_acquire);
    while ((cur & kCountMask) > 0) {
      if (atomic_compare_exchange_weak_explicit(
              &hdr->strong_rc, &cur, cur + 1, memory_order_acq_rel,
              memory_order_acquire)) {
        atomic_fetch_add_explicit(&g_retain_ops, 1, memory_order_relaxed);
        result = obj;
        break;
      }
    }
  }
  pthread_mutex_unlock(&g_weak_mu);
  return result;
}

void awl_weak_destroy(void **slot) {
  if (!slot) return;
  pthread_mutex_lock(&g_weak_mu);
  void *old_obj = *slot;
  if (old_obj != NULL) {
    weak_unregister_locked(old_obj, slot);
    *slot = NULL;
  }
  pthread_mutex_unlock(&g_weak_mu);
}

uint64_t awl_debug_retain_ops(void) {
  return atomic_load_explicit(&g_retain_ops, memory_order_relaxed);
}

uint64_t awl_debug_release_ops(void) {
  return atomic_load_explicit(&g_release_ops, memory_order_relaxed);
}

uint64_t awl_debug_live_objects(void) {
  return atomic_load_explicit(&g_live_objects, memory_order_relaxed);
}

void awl_debug_reset_counters(void) {
  atomic_store_explicit(&g_retain_ops, 0, memory_order_relaxed);
  atomic_store_explicit(&g_release_ops, 0, memory_order_relaxed);
}
