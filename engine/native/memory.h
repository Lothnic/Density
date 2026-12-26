// Big pieces of memory. A plain vector clears itself first, with one thread, and that takes as long as some of the work done in it.
#pragma once
#include "rows.h"
#include <cstdint>
#include <memory>
#include <sys/mman.h>
#include <vector>

namespace film {
// For vectors whose every value is written before it is read: nothing is cleared, and the threads that fill it are the first to touch it.
template <class T> struct Uncleared : std::allocator<T> {
    template <class U> struct rebind { using other = Uncleared<U>; };
    template <class U> void construct(U *) noexcept {}
    template <class U, class First, class... More> void construct(U *p, First &&first, More &&...more) { ::new ((void *)p) U(std::forward<First>(first), std::forward<More>(more)...); }
};
using Bytes = std::vector<uint8_t, Uncleared<uint8_t>>;

// n cleared values in a plain vector, whose pages several threads ask for. Where the system does not know that call (before Linux 5.14), nothing is lost.
// Large pages are no gain: under memory pressure the kernel stops to make room for them.
template <class T> std::vector<T> cleared(size_t n) {
    std::vector<T> v; v.reserve(n);
#ifdef MADV_POPULATE_WRITE
    constexpr uintptr_t page = 4096, part = 4 << 20; const uintptr_t from = ((uintptr_t)v.data() + page - 1) / page * page, to = ((uintptr_t)v.data() + n * sizeof(T)) / page * page;
    if (to > from) eachRow(int((to - from + part - 1) / part), [&](int k, int) { const uintptr_t at = from + k * part; madvise((void *)at, std::min(part, to - at), MADV_POPULATE_WRITE); });
#endif
    v.resize(n); return v;
}
}
