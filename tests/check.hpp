// Minimal test harness: CHECK / CHECK_NEAR print the failing expression and
// continue; main returns nonzero if any check failed.
#pragma once
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <vector>
#include <string>

namespace t {
inline int& failures() { static int f = 0; return f; }
inline int& checks() { static int c = 0; return c; }
struct Case { const char* name; void (*fn)(); };
inline std::vector<Case>& cases() { static std::vector<Case> v; return v; }
struct Reg { Reg(const char* n, void (*f)()) { cases().push_back({n, f}); } };
inline int run() {
  for (auto& c : cases()) {
    const int before = failures();
    c.fn();
    std::printf("[%s] %s\n", failures() == before ? " ok " : "FAIL", c.name);
  }
  std::printf("%d checks, %d failures\n", checks(), failures());
  return failures() ? 1 : 0;
}
}  // namespace t

#define TEST(name) static void name(); static t::Reg reg_##name(#name, name); static void name()
#define CHECK(cond) do { ++t::checks(); if (!(cond)) { ++t::failures(); std::printf("  CHECK failed %s:%d: %s\n", __FILE__, __LINE__, #cond); } } while (0)
#define CHECK_NEAR(a, b, tol) do { ++t::checks(); const double va_ = (a), vb_ = (b); if (!(std::fabs(va_ - vb_) <= (tol))) { ++t::failures(); std::printf("  CHECK_NEAR failed %s:%d: %s=%.12g vs %s=%.12g (tol %g)\n", __FILE__, __LINE__, #a, va_, #b, vb_, double(tol)); } } while (0)
#define TEST_MAIN() int main() { return t::run(); }
