#pragma once

#include <cstdlib>
#include <functional>
#include <iostream>
#include <string>
#include <vector>

namespace awl::test {

struct TestCase {
  std::string name;
  std::function<void()> fn;
};

inline std::vector<TestCase> &registry() {
  static std::vector<TestCase> tests;
  return tests;
}

inline int &failure_count() {
  static int failures = 0;
  return failures;
}

struct Registrar {
  Registrar(const char *name, std::function<void()> fn) {
    registry().push_back(TestCase{name, std::move(fn)});
  }
};

#define AWL_TEST(name)                                                   \
  static void awl_test_##name();                                         \
  static ::awl::test::Registrar awl_reg_##name(#name, awl_test_##name);  \
  static void awl_test_##name()

#define AWL_CHECK(cond)                                                  \
  do {                                                                   \
    if (!(cond)) {                                                       \
      std::cerr << "FAIL " << __FILE__ << ":" << __LINE__                \
                << ": condition failed: " #cond << "\n";                 \
      ++::awl::test::failure_count();                                    \
      return;                                                            \
    }                                                                    \
  } while (0)

#define AWL_CHECK_EQ(a, b)                                               \
  do {                                                                   \
    const auto &awl_lhs_ = (a);                                          \
    const auto &awl_rhs_ = (b);                                          \
    if (!(awl_lhs_ == awl_rhs_)) {                                       \
      std::cerr << "FAIL " << __FILE__ << ":" << __LINE__ << ": " #a     \
                << " != " #b << " (" << awl_lhs_ << " vs " << awl_rhs_   \
                << ")\n";                                                \
      ++::awl::test::failure_count();                                    \
      return;                                                            \
    }                                                                    \
  } while (0)

inline int run_all_tests() {
  int passed = 0;
  int failed = 0;
  for (const auto &tc : registry()) {
    int before = failure_count();
    tc.fn();
    if (failure_count() == before) {
      ++passed;
    } else {
      std::cerr << "  in test: " << tc.name << "\n";
      ++failed;
    }
  }
  std::cout << "Ran " << (passed + failed) << " test(s): " << passed
            << " passed, " << failed << " failed.\n";
  return failed == 0 ? 0 : 1;
}

}  // namespace awl::test
