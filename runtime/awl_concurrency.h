#ifndef AWL_CONCURRENCY_H
#define AWL_CONCURRENCY_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// Returns 1 if executing on the OS main thread, 0 otherwise.
int32_t awl_is_main_thread(void);

// Traps immediately if called off the OS main thread.
// Emitted at entry of @MainActor Awl functions and methods.
void awl_assert_main_actor(void);

// Opaque structured task group backed by Apple libdispatch (dispatch_group_t)
// with atomic cooperative cancellation and leak-free structured join on destroy.
typedef struct AwlTaskGroup AwlTaskGroup;
typedef void (*AwlTaskFn)(void *ctx, AwlTaskGroup *group);

AwlTaskGroup *awl_task_group_create(void);
void awl_task_group_spawn(AwlTaskGroup *group, AwlTaskFn fn, void *ctx);
void awl_task_group_spawn_main(AwlTaskGroup *group, AwlTaskFn fn, void *ctx);
void awl_task_group_cancel(AwlTaskGroup *group);
int32_t awl_task_group_is_cancelled(const AwlTaskGroup *group);
void awl_task_group_wait_all(AwlTaskGroup *group);
void awl_task_group_destroy(AwlTaskGroup *group);

// Direct libdispatch handoff helpers (no custom scheduler threads).
void awl_dispatch_async_global(void (*fn)(void *), void *ctx);
void awl_dispatch_async_main(void (*fn)(void *), void *ctx);

// ARC-managed structured TaskGroup and closure-native concurrent dispatch.
void *awl_arc_task_group_new(void);
void awl_arc_task_group_add_closure(void *group, void (*fn)(void *env), void *env);
void awl_arc_task_group_wait_all(void *group);
void awl_arc_task_group_cancel(void *group);
int32_t awl_arc_task_group_is_cancelled(const void *group);
int64_t awl_async_run_i64(int64_t (*fn)(void *env), void *env);

#ifdef __cplusplus
}
#endif

#endif  // AWL_CONCURRENCY_H
