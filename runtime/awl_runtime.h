#ifndef AWL_RUNTIME_H
#define AWL_RUNTIME_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
#include <atomic>
#define AWL_NORETURN [[noreturn]]
#define AWL_ATOMIC_I64 std::atomic<int64_t>
extern "C" {
#else
#include <stdatomic.h>
#define AWL_NORETURN _Noreturn
#define AWL_ATOMIC_I64 _Atomic int64_t
#endif

// Deterministic safety traps (never return)
AWL_NORETURN void awl_trap_overflow(void);
AWL_NORETURN void awl_trap_div_zero(void);
AWL_NORETURN void awl_trap_shift(void);
AWL_NORETURN void awl_trap_assert(const char *msg);

// Minimal I/O helpers
void awl_print_i64(int64_t value);
void awl_print_f64(double value);
void awl_print_str(const char *ptr, int64_t len);

// Minimal modular reference-counted object runtime (zero static constructors)
typedef void (*awl_deinit_fn)(void *obj);

typedef struct awl_type_descriptor {
  const char *name;
  uint32_t instance_size;
  uint32_t instance_align;
  awl_deinit_fn deinit;
  const struct awl_type_descriptor *super_desc;
  const void *const *vtable;
} awl_type_descriptor;

typedef struct awl_object_header {
  const awl_type_descriptor *descriptor;
  AWL_ATOMIC_I64 strong_rc;
} awl_object_header;

void *awl_alloc_object(const awl_type_descriptor *desc);
void awl_retain(void *obj);
void awl_release(void *obj);
int64_t awl_retain_count(const void *obj);

// Thread-safe zeroing weak reference side-table operations.
// `slot` is the address of a `void *` storage location holding a weak ref.
void awl_weak_assign(void **slot, void *obj);
void *awl_weak_load_strong(void **slot);
void awl_weak_destroy(void **slot);

// Runtime diagnostics counters (for ARC benchmark verification)
uint64_t awl_debug_retain_ops(void);
uint64_t awl_debug_release_ops(void);
uint64_t awl_debug_live_objects(void);
void awl_debug_reset_counters(void);

#ifdef __cplusplus
}
#endif

#endif  // AWL_RUNTIME_H
