// SPDX-FileCopyrightText: 2026 Michael Schmiedgen
// SPDX-License-Identifier: 0BSD

#ifndef TESTS_TEST_
#define TESTS_TEST_

#include <cmath>
#include <cstdlib>
#include <iostream>
#include <string_view>

namespace test {

// returns process-wide failure counter shared by test checks
[[nodiscard]] inline int &failures() noexcept {
  static int count = 0;
  return count;
}

// records a failure when cond is false
inline void check(bool cond, std::string_view expr, int line) {
  if (!cond) {
    std::cerr << "FAIL line " << line << ": " << expr << '\n';
    ++failures();
  }
}

// records a failure when actual is non-finite or differs from expected by more than tol
inline void check_near(float actual, float expected, float tol, std::string_view name, int line) {
  if (!std::isfinite(actual) || std::abs(actual - expected) > tol) {
    std::cerr << "FAIL line " << line << ": " << name << " actual=" << actual << " expected=" << expected
              << " tol=" << tol << '\n';
    ++failures();
  }
}

// verifies fn throws Exception and records a failure otherwise
template <typename Exception, typename Fn> inline void check_throws(Fn &&fn, std::string_view name, int line) {
  bool caught = false;
  try {
    fn();
  } catch (const Exception &) {
    caught = true;
  } catch (...) {
  }
  check(caught, name, line);
}

// prints failure summary when non-zero and returns process exit code
[[nodiscard]] inline int finish() {
  const int count = failures();
  if (count != 0) {
    std::cerr << count << " check(s) failed\n";
    return EXIT_FAILURE;
  }
  return EXIT_SUCCESS;
}

} // namespace test

#define CHECK(...) ::test::check((__VA_ARGS__), #__VA_ARGS__, __LINE__)
#define CHECK_NEAR(actual, expected, tol) ::test::check_near((actual), (expected), (tol), #actual, __LINE__)
#define CHECK_THROWS(ex, ...) ::test::check_throws<ex>([&] { __VA_ARGS__; }, #__VA_ARGS__, __LINE__)

#endif // TESTS_TEST_
