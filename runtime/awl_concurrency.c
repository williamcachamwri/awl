#include "awl_concurrency.h"

#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>

#if defined(__APPLE__)
#include <dispatch/dispatch.h>
#include <pthread.h>
#endif

int32_t awl_is_main_thread(void) {
#if defined(__APPLE__)
  return pthread_main_np() != 0 ? 1 : 0;
#else
  return 1;
#endif
}

void awl_assert_main_actor(void) {
  if (!awl_is_main_thread()) {
    fputs("awl runtime trap: @MainActor isolated function called off the main thread\n",
          stderr);
    fflush(stderr);
    __builtin_trap();
  }
}

struct AwlTaskGroup {
#if defined(__APPLE__)
  dispatch_group_t dg;
#endif
  _Atomic(int32_t) cancelled;
  _Atomic(int32_t) active_tasks;
};

typedef struct AwlTaskTrampoline {
  AwlTaskGroup *group;
  AwlTaskFn fn;
  void *ctx;
} AwlTaskTrampoline;

static void awl_task_trampoline_run(void *raw) {
  AwlTaskTrampoline *t = (AwlTaskTrampoline *)raw;
  AwlTaskGroup *g = t->group;
  AwlTaskFn fn = t->fn;
  void *ctx = t->ctx;
  free(t);
  if (fn != NULL) {
    fn(ctx, g);
  }
  atomic_fetch_sub_explicit(&g->active_tasks, 1, memory_order_acq_rel);
}

AwlTaskGroup *awl_task_group_create(void) {
  AwlTaskGroup *g = (AwlTaskGroup *)calloc(1, sizeof(AwlTaskGroup));
  if (g == NULL) {
    fputs("awl runtime trap: out of memory allocating task group\n", stderr);
    fflush(stderr);
    __builtin_trap();
  }
#if defined(__APPLE__)
  g->dg = dispatch_group_create();
  if (g->dg == NULL) {
    free(g);
    fputs("awl runtime trap: dispatch_group_create failed\n", stderr);
    fflush(stderr);
    __builtin_trap();
  }
#endif
  atomic_init(&g->cancelled, 0);
  atomic_init(&g->active_tasks, 0);
  return g;
}

static void awl_task_group_spawn_on_queue(AwlTaskGroup *group, AwlTaskFn fn,
                                          void *ctx, int on_main) {
  if (group == NULL || fn == NULL) return;
  AwlTaskTrampoline *t = (AwlTaskTrampoline *)malloc(sizeof(AwlTaskTrampoline));
  if (t == NULL) {
    fputs("awl runtime trap: out of memory allocating task trampoline\n", stderr);
    fflush(stderr);
    __builtin_trap();
  }
  t->group = group;
  t->fn = fn;
  t->ctx = ctx;
  atomic_fetch_add_explicit(&group->active_tasks, 1, memory_order_acq_rel);
#if defined(__APPLE__)
  dispatch_queue_t q =
      on_main ? dispatch_get_main_queue()
              : dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0);
  dispatch_group_async_f(group->dg, q, t, awl_task_trampoline_run);
#else
  (void)on_main;
  awl_task_trampoline_run(t);
#endif
}

void awl_task_group_spawn(AwlTaskGroup *group, AwlTaskFn fn, void *ctx) {
  awl_task_group_spawn_on_queue(group, fn, ctx, 0);
}

void awl_task_group_spawn_main(AwlTaskGroup *group, AwlTaskFn fn, void *ctx) {
  awl_task_group_spawn_on_queue(group, fn, ctx, 1);
}

void awl_task_group_cancel(AwlTaskGroup *group) {
  if (group == NULL) return;
  atomic_store_explicit(&group->cancelled, 1, memory_order_release);
}

int32_t awl_task_group_is_cancelled(const AwlTaskGroup *group) {
  if (group == NULL) return 0;
  return atomic_load_explicit(&group->cancelled, memory_order_acquire);
}

void awl_task_group_wait_all(AwlTaskGroup *group) {
  if (group == NULL) return;
#if defined(__APPLE__)
  dispatch_group_wait(group->dg, DISPATCH_TIME_FOREVER);
#endif
}

void awl_task_group_destroy(AwlTaskGroup *group) {
  if (group == NULL) return;
  // Structured guarantee: child tasks never outlive their task group.
  awl_task_group_wait_all(group);
#if defined(__APPLE__)
  dispatch_release(group->dg);
#endif
  free(group);
}

void awl_dispatch_async_global(void (*fn)(void *), void *ctx) {
  if (fn == NULL) return;
#if defined(__APPLE__)
  dispatch_async_f(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ctx,
                   fn);
#else
  fn(ctx);
#endif
}

void awl_dispatch_async_main(void (*fn)(void *), void *ctx) {
  if (fn == NULL) return;
#if defined(__APPLE__)
  dispatch_async_f(dispatch_get_main_queue(), ctx, fn);
#else
  fn(ctx);
#endif
}
