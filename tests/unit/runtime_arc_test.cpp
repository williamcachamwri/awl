#include <thread>
#include <vector>

#include "awl_runtime.h"
#include "test_harness.h"

struct TestNode {
  awl_object_header header;
  int64_t value;
  TestNode *next;
};

static int g_deinit_count = 0;

static void test_node_deinit(void *raw) {
  TestNode *node = static_cast<TestNode *>(raw);
  ++g_deinit_count;
  if (node->next) {
    awl_release(node->next);
  }
}

static const awl_type_descriptor kTestNodeDesc = {
    "TestNode",
    sizeof(TestNode),
    alignof(TestNode),
    test_node_deinit,
    nullptr,
    nullptr,
};

AWL_TEST(runtime_arc_lifecycle_and_chain_destruction) {
  awl_debug_reset_counters();
  g_deinit_count = 0;
  uint64_t live_before = awl_debug_live_objects();

  TestNode *n1 = static_cast<TestNode *>(awl_alloc_object(&kTestNodeDesc));
  n1->value = 10;
  TestNode *n2 = static_cast<TestNode *>(awl_alloc_object(&kTestNodeDesc));
  n2->value = 20;
  n2->next = n1;  // takes ownership of n1

  AWL_CHECK_EQ(awl_retain_count(n2), 1);
  awl_retain(n2);
  AWL_CHECK_EQ(awl_retain_count(n2), 2);
  awl_release(n2);
  AWL_CHECK_EQ(awl_retain_count(n2), 1);
  AWL_CHECK_EQ(g_deinit_count, 0);

  awl_release(n2);
  AWL_CHECK_EQ(g_deinit_count, 2);
  AWL_CHECK_EQ(awl_debug_live_objects(), live_before);
}

AWL_TEST(runtime_arc_multithreaded_retain_release_tsan_safe) {
  uint64_t live_before = awl_debug_live_objects();
  TestNode *shared = static_cast<TestNode *>(awl_alloc_object(&kTestNodeDesc));
  shared->value = 42;

  constexpr int kThreads = 4;
  constexpr int kIters = 2000;
  std::vector<std::thread> workers;
  for (int t = 0; t < kThreads; ++t) {
    workers.emplace_back([shared]() {
      for (int i = 0; i < kIters; ++i) {
        awl_retain(shared);
        awl_release(shared);
      }
    });
  }
  for (auto &w : workers) w.join();
  AWL_CHECK_EQ(awl_retain_count(shared), 1);
  awl_release(shared);
  AWL_CHECK_EQ(awl_debug_live_objects(), live_before);
}

AWL_TEST(runtime_weak_zeroing_and_multithreaded_race_safety) {
  uint64_t live_before = awl_debug_live_objects();
  for (int round = 0; round < 64; ++round) {
    TestNode *obj = static_cast<TestNode *>(awl_alloc_object(&kTestNodeDesc));
    obj->value = round;
    void *weak_slot1 = nullptr;
    void *weak_slot2 = nullptr;
    awl_weak_assign(&weak_slot1, obj);
    awl_weak_assign(&weak_slot2, obj);

    // Concurrent readers try to promote weak_slot1 while releaser drops obj.
    std::thread reader([&weak_slot1, round]() {
      for (int i = 0; i < 100; ++i) {
        void *strong = awl_weak_load_strong(&weak_slot1);
        if (strong) {
          TestNode *n = static_cast<TestNode *>(strong);
          AWL_CHECK_EQ(n->value, round);
          awl_release(strong);
        }
      }
    });
    std::thread releaser([obj]() { awl_release(obj); });
    reader.join();
    releaser.join();

    // After last strong release, both weak slots must be zeroed to nullptr!
    AWL_CHECK(awl_weak_load_strong(&weak_slot1) == nullptr);
    AWL_CHECK(awl_weak_load_strong(&weak_slot2) == nullptr);
    awl_weak_destroy(&weak_slot1);
    awl_weak_destroy(&weak_slot2);
  }
  AWL_CHECK_EQ(awl_debug_live_objects(), live_before);
}

int main() { return awl::test::run_all_tests(); }
