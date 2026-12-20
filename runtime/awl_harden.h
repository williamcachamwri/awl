#ifndef AWL_HARDEN_H
#define AWL_HARDEN_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// Runtime volatile seed used by mathematically invariant opaque predicates
// (e.g. ((x * (x + 1)) & 1) == 0). Never constant-folded by static analyzers.
extern volatile uint64_t awl_harden_opaque_seed;

// Decrypts a compile-time encrypted string literal on first use into a
// thread-safe, null-terminated, atexit-cleaned runtime pool and caches the
// resulting pointer in `*cache_slot` for O(1) subsequent reads.
const char *awl_harden_decrypt_cached(void **cache_slot,
                                      const uint8_t *encrypted,
                                      uint64_t len,
                                      uint64_t key,
                                      uint64_t salt);

// Initializes the runtime opaque seed and, when `enable_anti_debug != 0`,
// applies public Darwin debugger-resistance checks (dlsym-resolved
// PT_DENY_ATTACH on macOS + sysctl KERN_PROC_PID P_TRACED check).
// Safe under normal execution; never crashes ordinary users.
void awl_harden_init_guard(int32_t enable_anti_debug);

#ifdef __cplusplus
}
#endif

#endif  // AWL_HARDEN_H
