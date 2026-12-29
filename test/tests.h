// SPDX-License-Identifier: AGPL-3.0-only
// Lightweight C++26 module-friendly unit test harness.
// Include AFTER `import std;` in a non-module test translation unit so static
// test registrars run unconditionally before main().
#ifndef PRADIO_TESTS_H
#define PRADIO_TESTS_H

namespace pradio::tests {

inline std::vector<std::string>& failures() {
  static std::vector<std::string> items;
  return items;
}

inline std::size_t& checks() {
  static std::size_t count = 0;
  return count;
}

inline void note_check() { ++checks(); }

inline void failed(std::string_view message,
                   std::source_location where = std::source_location::current()) {
  failures().push_back(std::string{where.file_name()} + ":" +
                       std::to_string(where.line()) + ": " +
                       std::string{message});
}

struct test_case {
  void (*fn)() = nullptr;
  std::string_view name;
};

inline std::vector<test_case>& registry() {
  static std::vector<test_case> items;
  return items;
}

struct registrar {
  registrar(void (*fn)(), std::string_view name) {
    registry().push_back(test_case{fn, name});
  }
};

inline void expect_true(bool ok,
                        std::string_view expr,
                        std::source_location where = std::source_location::current()) {
  note_check();
  if (!ok) failed(expr, where);
}

template <class Op, class Left, class Right>
void expect_op(Op&& op,
               const Left& lhs,
               const Right& rhs,
               std::string_view expr,
               std::source_location where = std::source_location::current()) {
  note_check();
  if (!op(lhs, rhs)) failed(expr, where);
}

inline void expect_near(double lhs,
                        double rhs,
                        double eps,
                        std::string_view expr,
                        std::source_location where = std::source_location::current()) {
  note_check();
  if (!(std::fabs(lhs - rhs) <= eps)) {
    failed(std::string{expr} + " (lhs=" + std::to_string(lhs) +
               ", rhs=" + std::to_string(rhs) + ")",
           where);
  }
}

inline int run() {
  if (registry().empty()) {
    std::printf("FAIL: 0 test cases registered (harness misconfigured)\n");
    std::fflush(nullptr);
    return 1;
  }
  for (const test_case& tc : registry()) {
    const std::size_t before = failures().size();
    tc.fn();
    std::printf("%s %s\n",
                failures().size() == before ? "PASS" : "FAIL",
                tc.name.data());
  }
  if (!failures().empty()) {
    std::printf("\n%zu of %zu checks failed across %zu tests:\n",
                failures().size(), checks(), registry().size());
    for (const std::string& msg : failures()) {
      std::printf("  %s\n", msg.c_str());
    }
    std::fflush(nullptr);
    return 1;
  }
  if (checks() == 0) {
    std::printf("\nFAIL: %zu test(s) ran but 0 checks executed.\n",
                registry().size());
    std::fflush(nullptr);
    return 1;
  }
  std::printf("\nAll %zu checks passed across %zu tests.\n",
              checks(), registry().size());
  std::fflush(nullptr);
  return 0;
}

}  // namespace pradio::tests

#define PRADIO_TEST(group, name)                                                \
  static void pradio_test_##group##_##name();                                   \
  static const ::pradio::tests::registrar pradio_reg_##group##_##name{          \
      &pradio_test_##group##_##name, #group "." #name};                         \
  static void pradio_test_##group##_##name()

#define EXPECT_TRUE(cond)                                                       \
  ::pradio::tests::expect_true(static_cast<bool>(cond), "true: " #cond)
#define EXPECT_FALSE(cond)                                                      \
  ::pradio::tests::expect_true(!static_cast<bool>(cond), "false: " #cond)
#define EXPECT_EQ(lhs, rhs)                                                     \
  ::pradio::tests::expect_op(                                                   \
      [](const auto& a, const auto& b) { return a == b; },                      \
      (lhs), (rhs), #lhs " == " #rhs)
#define EXPECT_NE(lhs, rhs)                                                     \
  ::pradio::tests::expect_op(                                                   \
      [](const auto& a, const auto& b) { return !(a == b); },                   \
      (lhs), (rhs), #lhs " != " #rhs)
#define EXPECT_LT(lhs, rhs)                                                     \
  ::pradio::tests::expect_op(                                                   \
      [](const auto& a, const auto& b) { return a < b; },                       \
      (lhs), (rhs), #lhs " < " #rhs)
#define EXPECT_LE(lhs, rhs)                                                     \
  ::pradio::tests::expect_op(                                                   \
      [](const auto& a, const auto& b) { return a <= b; },                      \
      (lhs), (rhs), #lhs " <= " #rhs)
#define EXPECT_GT(lhs, rhs)                                                     \
  ::pradio::tests::expect_op(                                                   \
      [](const auto& a, const auto& b) { return a > b; },                       \
      (lhs), (rhs), #lhs " > " #rhs)
#define EXPECT_GE(lhs, rhs)                                                     \
  ::pradio::tests::expect_op(                                                   \
      [](const auto& a, const auto& b) { return a >= b; },                      \
      (lhs), (rhs), #lhs " >= " #rhs)
#define EXPECT_NEAR(lhs, rhs, eps)                                              \
  ::pradio::tests::expect_near(static_cast<double>(lhs),                        \
                               static_cast<double>(rhs),                        \
                               static_cast<double>(eps),                        \
                               #lhs " ~= " #rhs)

#endif
