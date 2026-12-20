#include "awl_harden.h"

#include <pthread.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#if defined(__APPLE__)
#include <TargetConditionals.h>
#include <dlfcn.h>
#include <sys/sysctl.h>
#include <sys/types.h>
#endif

volatile uint64_t awl_harden_opaque_seed = 0x517cc1b727220a95ull;

static uint64_t awl_harden_mix64(uint64_t x) {
  x += 0x9e3779b97f4a7c15ull;
  x = (x ^ (x >> 30)) * 0xbf58476d1ce4e5b9ull;
  x = (x ^ (x >> 27)) * 0x94d049bb133111ebull;
  return x ^ (x >> 31);
}

typedef struct AwlHardenStrNode {
  struct AwlHardenStrNode *next;
  char bytes[1];
} AwlHardenStrNode;

static pthread_mutex_t g_harden_mu = PTHREAD_MUTEX_INITIALIZER;
static AwlHardenStrNode *g_harden_chunks = NULL;
static int g_harden_atexit_reg = 0;

static void awl_harden_pool_cleanup(void) {
  pthread_mutex_lock(&g_harden_mu);
  AwlHardenStrNode *cur = g_harden_chunks;
  g_harden_chunks = NULL;
  pthread_mutex_unlock(&g_harden_mu);
  while (cur != NULL) {
    AwlHardenStrNode *next = cur->next;
    free(cur);
    cur = next;
  }
}

const char *awl_harden_decrypt_cached(void **cache_slot,
                                      const uint8_t *encrypted,
                                      uint64_t len,
                                      uint64_t key,
                                      uint64_t salt) {
  if (encrypted == NULL) return "";

  if (cache_slot != NULL) {
    _Atomic(void *) *atomic_slot = (_Atomic(void *) *)cache_slot;
    void *cached = atomic_load_explicit(atomic_slot, memory_order_acquire);
    if (cached != NULL) {
      return (const char *)cached;
    }
  }

  pthread_mutex_lock(&g_harden_mu);
  if (cache_slot != NULL) {
    _Atomic(void *) *atomic_slot = (_Atomic(void *) *)cache_slot;
    void *cached = atomic_load_explicit(atomic_slot, memory_order_acquire);
    if (cached != NULL) {
      pthread_mutex_unlock(&g_harden_mu);
      return (const char *)cached;
    }
  }

  if (!g_harden_atexit_reg) {
    g_harden_atexit_reg = 1;
    atexit(awl_harden_pool_cleanup);
  }

  size_t alloc_size = sizeof(AwlHardenStrNode) + (size_t)len;
  AwlHardenStrNode *node = (AwlHardenStrNode *)malloc(alloc_size);
  if (node == NULL) {
    pthread_mutex_unlock(&g_harden_mu);
    __builtin_trap();
  }

  uint64_t state = awl_harden_mix64(key ^ salt);
  for (uint64_t i = 0; i < len; ++i) {
    if ((i & 7u) == 0u) {
      state = awl_harden_mix64(state ^ (i + 0x243f6a8885a308d3ull));
    }
    uint8_t ks = (uint8_t)((state >> ((i & 7u) * 8u)) & 0xFFu);
    uint8_t rot = (uint8_t)(((i * 13u) ^ (key & 0xFFu)) & 0xFFu);
    node->bytes[i] = (char)(encrypted[i] ^ ks ^ rot);
  }
  node->bytes[len] = '\0';

  node->next = g_harden_chunks;
  g_harden_chunks = node;

  if (cache_slot != NULL) {
    _Atomic(void *) *atomic_slot = (_Atomic(void *) *)cache_slot;
    atomic_store_explicit(atomic_slot, (void *)node->bytes, memory_order_release);
  }
  pthread_mutex_unlock(&g_harden_mu);
  return node->bytes;
}

void awl_harden_init_guard(int32_t enable_anti_debug) {
#if defined(__APPLE__)
  uint64_t rnd = 0;
  arc4random_buf(&rnd, sizeof(rnd));
  awl_harden_opaque_seed = rnd | 1ull;

  if (!enable_anti_debug) return;

  // 1. Check sysctl KERN_PROC_PID P_TRACED flag (public Darwin sysctl API).
  struct kinfo_proc info;
  memset(&info, 0, sizeof(info));
  int mib[4] = {CTL_KERN, KERN_PROC, KERN_PROC_PID, getpid()};
  size_t sz = sizeof(info);
  if (sysctl(mib, 4, &info, &sz, NULL, 0) == 0) {
    if ((info.kp_proc.p_flag & P_TRACED) != 0) {
      _exit(0xAD);
    }
  }

#if !TARGET_OS_IPHONE
  // 2. macOS only: resolve "ptrace" dynamically (avoiding direct import stub)
  // and issue PT_DENY_ATTACH (31) to block subsequent debugger attachment.
  static const uint8_t kEncPtrace[6] = {
      (uint8_t)('p' ^ 0x5Au), (uint8_t)('t' ^ 0x5Bu), (uint8_t)('r' ^ 0x5Cu),
      (uint8_t)('a' ^ 0x5Du), (uint8_t)('c' ^ 0x5Eu), (uint8_t)('e' ^ 0x5Fu),
  };
  char sym[7];
  for (int i = 0; i < 6; ++i) {
    sym[i] = (char)(kEncPtrace[i] ^ (uint8_t)(0x5Au + (uint8_t)i));
  }
  sym[6] = '\0';
  typedef int (*ptrace_fn_t)(int, pid_t, char *, int);
  void *raw_fn = dlsym(RTLD_DEFAULT, sym);
  if (raw_fn != NULL) {
    ptrace_fn_t fn = NULL;
    memcpy(&fn, &raw_fn, sizeof(fn));
    (void)fn(31 /* PT_DENY_ATTACH */, 0, NULL, 0);
  }
#endif
#else
  (void)enable_anti_debug;
#endif
}
