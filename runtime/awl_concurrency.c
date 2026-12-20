#include "awl_concurrency.h"
#include "awl_runtime.h"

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

// ---- ARC-Managed Native Awl TaskGroup & Closure Dispatch --------------------

typedef struct AwlArcTaskGroup {
  awl_object_header hdr;
  AwlTaskGroup *inner;
} AwlArcTaskGroup;

static void awl_arc_task_group_deinit(void *raw) {
  AwlArcTaskGroup *g = (AwlArcTaskGroup *)raw;
  if (g && g->inner) {
    awl_task_group_destroy(g->inner);
    g->inner = NULL;
  }
}

static const awl_type_descriptor kAwlTaskGroupDesc = {
    "TaskGroup",
    (uint32_t)sizeof(AwlArcTaskGroup),
    (uint32_t)_Alignof(AwlArcTaskGroup),
    awl_arc_task_group_deinit,
    NULL,
    NULL,
};

typedef struct AwlClosureTaskBox {
  void (*fn)(void *env);
  void *env;
} AwlClosureTaskBox;

static void awl_closure_task_adapter(void *ctx, AwlTaskGroup *group) {
  (void)group;
  AwlClosureTaskBox *box = (AwlClosureTaskBox *)ctx;
  void (*fn)(void *) = box->fn;
  void *env = box->env;
  free(box);
  if (fn) fn(env);
  if (env) awl_release(env);
}

void *awl_arc_task_group_new(void) {
  AwlArcTaskGroup *g = (AwlArcTaskGroup *)awl_alloc_object(&kAwlTaskGroupDesc);
  g->inner = awl_task_group_create();
  return g;
}

void awl_arc_task_group_add_closure(void *group, void (*fn)(void *env), void *env) {
  if (!group || !fn) return;
  AwlArcTaskGroup *g = (AwlArcTaskGroup *)group;
  if (env) awl_retain(env);
  AwlClosureTaskBox *box = (AwlClosureTaskBox *)malloc(sizeof(AwlClosureTaskBox));
  if (!box) awl_trap_assert("out of memory allocating closure task");
  box->fn = fn;
  box->env = env;
  awl_task_group_spawn(g->inner, awl_closure_task_adapter, box);
}

void awl_arc_task_group_wait_all(void *group) {
  if (!group) return;
  AwlArcTaskGroup *g = (AwlArcTaskGroup *)group;
  awl_task_group_wait_all(g->inner);
}

void awl_arc_task_group_cancel(void *group) {
  if (!group) return;
  AwlArcTaskGroup *g = (AwlArcTaskGroup *)group;
  awl_task_group_cancel(g->inner);
}

int32_t awl_arc_task_group_is_cancelled(const void *group) {
  if (!group) return 0;
  const AwlArcTaskGroup *g = (const AwlArcTaskGroup *)group;
  return awl_task_group_is_cancelled(g->inner);
}

typedef struct AwlAsyncRunI64Ctx {
  int64_t (*fn)(void *env);
  void *env;
  int64_t result;
#if defined(__APPLE__)
  dispatch_semaphore_t sem;
#endif
} AwlAsyncRunI64Ctx;

static void awl_async_run_i64_worker(void *raw) {
  AwlAsyncRunI64Ctx *c = (AwlAsyncRunI64Ctx *)raw;
  c->result = c->fn ? c->fn(c->env) : 0;
  if (c->env) awl_release(c->env);
#if defined(__APPLE__)
  dispatch_semaphore_signal(c->sem);
#endif
}

int64_t awl_async_run_i64(int64_t (*fn)(void *env), void *env) {
  if (!fn) return 0;
  if (env) awl_retain(env);
  AwlAsyncRunI64Ctx ctx;
  ctx.fn = fn;
  ctx.env = env;
  ctx.result = 0;
#if defined(__APPLE__)
  ctx.sem = dispatch_semaphore_create(0);
  dispatch_async_f(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0),
                   &ctx, awl_async_run_i64_worker);
  dispatch_semaphore_wait(ctx.sem, DISPATCH_TIME_FOREVER);
  dispatch_release(ctx.sem);
#else
  awl_async_run_i64_worker(&ctx);
#endif
  return ctx.result;
}
