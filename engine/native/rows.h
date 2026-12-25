// Shares the rows of a picture between threads, one row at a time. What a row becomes must not depend on the others.
#pragma once
#include <algorithm>
#include <atomic>
#include <exception>
#include <mutex>
#include <system_error>
#include <thread>
#include <vector>

namespace film {
inline int threadsFor(int rows) { return std::clamp((int)std::thread::hardware_concurrency(), 1, std::clamp(rows, 1, 8)); }
// work(row, thread): thread counts from 0 to threadsFor(rows) - 1. The first exception ends the work and comes back to the caller.
template <class Work> void eachRow(int rows, const Work &work) {
    std::atomic<int> next = 0; std::exception_ptr wrong; std::mutex one;
    auto run = [&](int thread) {
        try { for (int y; (y = next++) < rows;) work(y, thread); }
        catch (...) { next = rows; const std::lock_guard hold(one); if (!wrong) wrong = std::current_exception(); }
    };
    {
        std::vector<std::jthread> others; const int threads = threadsFor(rows); others.reserve(threads);
        try { for (int t = 1; t < threads; t++) others.emplace_back(run, t); } catch (const std::system_error &) {}    // then with those that did start
        run(0);
    }
    if (wrong) std::rethrow_exception(wrong);
}
// The whole part of a place in a table, 0 for what is no number.
inline int whole(float x) { return x > 0 ? (int)x : 0; }
}
