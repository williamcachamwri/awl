#include "awl_runtime.h"

#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static _Atomic uint64_t g_retain_ops = 0;
static _Atomic uint64_t g_release_ops = 0;
static _Atomic uint64_t g_live_objects = 0;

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
  if (prev <= 0) {
    awl_trap_assert("retain on deallocated object");
  }
  atomic_fetch_add_explicit(&g_retain_ops, 1, memory_order_relaxed);
}

void awl_release(void *obj) {
  if (!obj) return;
  awl_object_header *hdr = (awl_object_header *)obj;
  atomic_fetch_add_explicit(&g_release_ops, 1, memory_order_relaxed);
  int64_t prev = atomic_fetch_sub_explicit(&hdr->strong_rc, 1, memory_order_release);
  if (prev <= 0) {
    awl_trap_assert("over-release of awl object");
  }
  if (prev == 1) {
    atomic_thread_fence(memory_order_acquire);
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
  return atomic_load_explicit(&hdr->strong_rc, memory_order_acquire);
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
