#include "test.hpp"

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <thread>

namespace {
// guard against hanging tests: if a test runs longer than g_timeout_s, the program aborts with its name (return 2)
// instead of running on endlessly. occasion 2026-11-28: a test with a dangling reference to a local variable ran for more than 20 minutes.
int g_timeout_s = 120;                         // default; SFA_TEST_TIMEOUT=<s> sets another limit
constexpr double kSlowS = 5.0;                 // from this duration on the time is shown behind the test
using Clock = std::chrono::steady_clock;
std::atomic<const char*> g_current{nullptr};
std::atomic<Clock::rep> g_started{0};

void watchdog() {
    for (;;) {
        std::this_thread::sleep_for(std::chrono::seconds(1));
        const char* name = g_current.load();
        if (!name) continue;
        const auto ran = Clock::now() - Clock::time_point(Clock::duration(g_started.load()));
        if (ran > std::chrono::seconds(g_timeout_s)) {
            std::printf("  HANGS %s\n        aborted after %d s (guard in tests/test_main.cpp)\n", name, g_timeout_s);
            std::fflush(stdout);
            std::_Exit(2);
        }
    }
}
}  // namespace

int main(int argc, char** argv) {
    const char* filter = argc > 1 ? argv[1] : nullptr;
    int ok = 0, failed = 0, skipped = 0;
    if (const char* t = std::getenv("SFA_TEST_TIMEOUT")) g_timeout_s = std::atoi(t);
    std::thread(watchdog).detach();
    const auto t0 = Clock::now();
    for (const auto& c : test::registry()) {
        if (filter && !std::strstr(c.name, filter)) continue;
        const auto start = Clock::now();
        g_started = start.time_since_epoch().count();
        g_current = c.name;
        try {
            c.fn();
            ++ok;
            const double secs = std::chrono::duration<double>(Clock::now() - start).count();
            if (secs >= kSlowS) std::printf("  ok    %s (%.1f s)\n", c.name, secs);
            else std::printf("  ok    %s\n", c.name);
        } catch (const test::Skipped& s) {
            ++skipped;
            std::printf("  skip  %s (%s)\n", c.name, s.reason.c_str());
        } catch (const test::Failure& f) {
            ++failed;
            std::printf("  FAIL  %s\n        %s\n", c.name, f.message.c_str());
        } catch (const std::exception& e) {
            ++failed;
            std::printf("  FAIL  %s\n        exception: %s\n", c.name, e.what());
        }
    }
    g_current = nullptr;
    std::printf("\n%d ok, %d failed, %d skipped, %d checks, %.0f s\n", ok, failed, skipped, test::checks(),
                std::chrono::duration<double>(Clock::now() - t0).count());
    return failed ? 1 : 0;
}
