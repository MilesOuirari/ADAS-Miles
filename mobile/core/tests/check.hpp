#ifndef MILES_TESTS_CHECK_HPP
#define MILES_TESTS_CHECK_HPP

/// Minimal test helper: CHECK/NEAR count failures, REPORT() is the exit code.
#include <cmath>
#include <cstdio>

namespace check { inline int failed = 0, passed = 0; }

#define CHECK(c) do { if (c) ++check::passed; else { ++check::failed; \
    std::printf("FAILED %s:%d  %s\n", __FILE__, __LINE__, #c); } } while (0)
#define NEAR(a, b, tol) do { const double a_ = (a), b_ = (b); \
    if (std::fabs(a_ - b_) <= (tol)) ++check::passed; else { ++check::failed; \
    std::printf("FAILED %s:%d  %s = %g, expected %g +- %g\n", __FILE__, __LINE__, #a, a_, b_, double(tol)); } } while (0)
#define REPORT() (std::printf("%d passed, %d failed\n", check::passed, check::failed), check::failed ? 1 : 0)

#endif
