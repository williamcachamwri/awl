#include <atomic>
#include <cstdint>
#include <iostream>
#include <string>
#include <thread>
#include <vector>

#include "DiagnosticEngine.h"
#include "Lexer.h"
#include "Parser.h"
#include "Sema.h"
#include "SourceManager.h"
#include "TypeSystem.h"
#include "awl_concurrency.h"
#include "awl_runtime.h"

namespace {

int g_failures = 0;

void expect(bool cond, const char *msg) {
  if (!cond) {
    std::cerr << "FAIL: " << msg << "\n";
    ++g_failures;
  }
}

struct SemaCheck {
  bool ok = false;
  std::string diags_text;
};

SemaCheck run_sema(const std::string &src) {
  awl::SourceManager sm;
  auto fid = sm.add_buffer("concurrency_test.awl", src);
  awl::StringInterner interner;
  awl::DiagnosticEngine diags;
  awl::Lexer lexer(sm, *fid, interner, diags);
  auto lex = lexer.lex_all();
  awl::Parser parser(sm, *fid, std::move(lex), interner, diags);
  auto ast = parser.parse_module();
  awl::TypeRegistry types(interner);
  awl::Sema sema(ast, interner, types, diags);
  (void)sema.analyze();
  return {!diags.has_errors(), diags.format_all(sm)};
}

struct FanoutCtx {
  std::atomic<int64_t> *sum;
  std::atomic<int32_t> *seen_worker_thread;
  int64_t value;
};

void fanout_worker(void *raw, AwlTaskGroup *group) {
  auto *c = static_cast<FanoutCtx *>(raw);
  if (awl_is_main_thread() == 0) {
    c->seen_worker_thread->fetch_add(1, std::memory_order_relaxed);
  }
  if (!awl_task_group_is_cancelled(group)) {
    c->sum->fetch_add(c->value, std::memory_order_relaxed);
  }
}

struct CancelCtx {
  std::atomic<int32_t> *observed_cancelled;
};

void cancel_worker(void *raw, AwlTaskGroup *group) {
  auto *c = static_cast<CancelCtx *>(raw);
  if (awl_task_group_is_cancelled(group)) {
    c->observed_cancelled->fetch_add(1, std::memory_order_relaxed);
  }
}

void test_runtime_main_thread_and_task_group() {
  expect(awl_is_main_thread() == 1, "main thread must report awl_is_main_thread == 1");
  awl_assert_main_actor();  // must not trap on main thread

  std::atomic<int32_t> bg_main_check{-1};
  std::thread t([&] { bg_main_check.store(awl_is_main_thread(), std::memory_order_release); });
  t.join();
  expect(bg_main_check.load(std::memory_order_acquire) == 0,
         "background pthread must report awl_is_main_thread == 0");

  // Structured task group fanout across 16 concurrent libdispatch tasks.
  std::atomic<int64_t> sum{0};
  std::atomic<int32_t> worker_count{0};
  std::vector<FanoutCtx> ctxs(16);
  AwlTaskGroup *group = awl_task_group_create();
  for (int i = 0; i < 16; ++i) {
    ctxs[static_cast<size_t>(i)] = FanoutCtx{&sum, &worker_count, i + 1};
    awl_task_group_spawn(group, fanout_worker, &ctxs[static_cast<size_t>(i)]);
  }
  awl_task_group_wait_all(group);
  awl_task_group_destroy(group);
  expect(sum.load() == 136, "16 structured tasks must sum 1..16 == 136 without races");
  expect(worker_count.load() == 16, "all 16 global-queue tasks must run off main thread");

  // Structured cancellation propagation.
  std::atomic<int32_t> obs_cancel{0};
  CancelCtx cctx{&obs_cancel};
  AwlTaskGroup *cg = awl_task_group_create();
  awl_task_group_cancel(cg);
  expect(awl_task_group_is_cancelled(cg) == 1, "group must report cancelled");
  for (int i = 0; i < 8; ++i) {
    awl_task_group_spawn(cg, cancel_worker, &cctx);
  }
  // Destroy implicitly waits so no task can outlive the scope.
  awl_task_group_destroy(cg);
  expect(obs_cancel.load() == 8, "all 8 tasks must observe cancellation before destroy returns");
}

void test_sema_main_actor_and_async() {
  // 1. Non-isolated caller calling @MainActor function must fail with S0029.
  {
    auto r = run_sema(R"(
@MainActor
func update_ui() -> Int64 { return 1 }

func background() -> Int64 {
  return update_ui()
}
)");
    expect(!r.ok && r.diags_text.find("S0029") != std::string::npos,
           "non-@MainActor calling @MainActor func must fail with S0029");
  }

  // 2. Non-isolated caller calling @MainActor class method must fail with S0029.
  {
    auto r = run_sema(R"(
@MainActor
class ViewModel {
  var count: Int64
  init(c: Int64) { self.count = c }
  func bump() -> Int64 {
    self.count += 1
    return self.count
  }
}

func background() -> Int64 {
  let vm = ViewModel(c: 0)
  return vm.bump()
}
)");
    expect(!r.ok && r.diags_text.find("S0029") != std::string::npos,
           "non-@MainActor calling @MainActor class init/method must fail with S0029");
  }

  // 3. @MainActor caller calling @MainActor class & func must succeed.
  {
    auto r = run_sema(R"(
@MainActor
class ViewModel {
  var count: Int64
  init(c: Int64) { self.count = c }
  func bump() -> Int64 {
    self.count += 1
    return self.count
  }
}

@MainActor
func render() -> Int64 {
  let vm = ViewModel(c: 41)
  return vm.bump()
}
)");
    expect(r.ok, "@MainActor calling @MainActor class init and method must succeed");
  }

  // 4. Calling async func without await or from sync func must fail with S0030.
  {
    auto r = run_sema(R"(
async func fetch() -> Int64 { return 7 }

func sync_caller() -> Int64 {
  return fetch()
}
)");
    expect(!r.ok && r.diags_text.find("S0030") != std::string::npos,
           "sync function calling async func must fail with S0030");
  }
  {
    auto r = run_sema(R"(
async func fetch() -> Int64 { return 7 }

async func missing_await() -> Int64 {
  return fetch()
}
)");
    expect(!r.ok && r.diags_text.find("S0030") != std::string::npos,
           "async function calling async func without await must fail with S0030");
  }
  {
    auto r = run_sema(R"(
func bad_await() -> Int64 {
  return await 42
}
)");
    expect(!r.ok && r.diags_text.find("S0030") != std::string::npos,
           "await inside sync function must fail with S0030");
  }

  // 5. Composition: @MainActor + async + typed throws + try await must succeed.
  {
    auto r = run_sema(R"(
enum LoadErr {
  case offline
  case badData
}

async func load_score(ok: Bool) throws(LoadErr) -> Int64 {
  if !ok {
    throw LoadErr.offline
  }
  return 99
}

@MainActor
async func reload(ok: Bool) throws(LoadErr) -> Int64 {
  let v = try await load_score(ok: ok)
  return v + 1
}
)");
    expect(r.ok, "@MainActor async throws + try await composition must succeed");
  }

  // 6. Sendable check S0036: capturing a mutable class across taskRun/TaskGroup fails.
  {
    auto r = run_sema(R"(
class MutableBox {
  var value: Int64
  init(value: Int64) { self.value = value }
}
async func bad_send() -> Int64 {
  let box = MutableBox(value: 1)
  return await taskRun({ () -> Int64 in return box.value })
}
)");
    expect(!r.ok && r.diags_text.find("S0036") != std::string::npos,
           "capturing mutable class in taskRun must fail with S0036");
  }

  // 7. ARC TaskGroup + awl_async_run_i64 runtime concurrency (TSan-verified).
  {
    static std::atomic<int64_t> g_bg_count{0};
    g_bg_count.store(0, std::memory_order_relaxed);
    void *grp = awl_arc_task_group_new();
    for (int i = 0; i < 8; ++i) {
      awl_arc_task_group_add_closure(
          grp,
          [](void *) {
            g_bg_count.fetch_add(1, std::memory_order_relaxed);
          },
          nullptr);
    }
    awl_arc_task_group_wait_all(grp);
    expect(g_bg_count.load(std::memory_order_acquire) == 8,
           "ARC TaskGroup must execute all 8 closures before wait_all returns");
    awl_release(grp);

    int64_t v = awl_async_run_i64(
        [](void *) -> int64_t {
          return awl_is_main_thread() == 0 ? 777 : -1;
        },
        nullptr);
    expect(v == 777, "awl_async_run_i64 must execute on background libdispatch thread");
  }
}

}  // namespace

int main() {
  test_runtime_main_thread_and_task_group();
  test_sema_main_actor_and_async();
  if (g_failures == 0) {
    std::cout << "PASS concurrency runtime, @MainActor, and async/await tests\n";
    return 0;
  }
  return 1;
}
