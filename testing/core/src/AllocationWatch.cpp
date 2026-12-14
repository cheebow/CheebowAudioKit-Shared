// SPDX-License-Identifier: AGPL-3.0-or-later
// 由来: FXtend tests/RealtimeTests.cpp (d7f15bb の版。docs/REUSE_LOG.md)。前のフックを呼び続ける処理を追加。
// 契約は cheebow/testing/AllocationWatch.h。
#include <cheebow/testing/AllocationWatch.h>

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstdlib>
#include <new>

#include <pthread.h>

#if defined(__APPLE__)
// libmalloc のフック (<malloc/malloc.h> には宣言がない。macOS の libmalloc が定義する公開のシンボル)
extern "C" void (*malloc_logger) (std::uint32_t type, std::uintptr_t arg1, std::uintptr_t arg2, std::uintptr_t arg3,
                                  std::uintptr_t result, std::uint32_t numHotFramesToSkip);
#endif

namespace
{
static_assert (std::atomic<pthread_t>::is_always_lock_free, "the watched thread must be read without a lock");

std::atomic<bool> watchingAThread { false };
std::atomic<pthread_t> watchedThread {};
std::atomic<int> heapEvents { 0 };

/** 呼んだスレッドが監視中のスレッドか。確保せず、thread_local に触れない (フックの中から呼ぶ)。 */
bool onWatchedThread() noexcept
{
    return watchingAThread.load (std::memory_order_acquire)
        && pthread_equal (watchedThread.load (std::memory_order_relaxed), pthread_self()) != 0;
}

void* allocate (std::size_t size)
{
    if (onWatchedThread())
        heapEvents.fetch_add (1, std::memory_order_relaxed);

    if (void* memory = std::malloc (size > 0 ? size : 1))
        return memory;

    throw std::bad_alloc();
}

void* allocateAligned (std::size_t size, std::align_val_t alignment)
{
    if (onWatchedThread())
        heapEvents.fetch_add (1, std::memory_order_relaxed);

    void* memory = nullptr;

    if (posix_memalign (&memory, std::max (sizeof (void*), static_cast<std::size_t> (alignment)), size > 0 ? size : 1) != 0)
        throw std::bad_alloc();

    return memory;
}

#if defined(__APPLE__)
using MallocLogger = void (*) (std::uint32_t, std::uintptr_t, std::uintptr_t, std::uintptr_t, std::uintptr_t, std::uint32_t);

// フックを入れる前の値。監視の外では書かない (入れ替えは AllocationWatch の構築と破棄だけ)。
std::atomic<MallocLogger> previousLogger { nullptr };
std::atomic<bool> hookInstalled { false };

void countHeapEvent (std::uint32_t type, std::uintptr_t a1, std::uintptr_t a2, std::uintptr_t a3, std::uintptr_t result, std::uint32_t skip)
{
    if (onWatchedThread())
        heapEvents.fetch_add (1, std::memory_order_relaxed);

    if (const auto previous = previousLogger.load (std::memory_order_relaxed))
        previous (type, a1, a2, a3, result, skip + 1);
}
#endif
} // namespace

namespace cheebow::audio::test
{
AllocationWatch::AllocationWatch() noexcept
{
    watchingAThread.store (false, std::memory_order_release);
    heapEvents.store (0, std::memory_order_relaxed);

   #if defined(__APPLE__)
    if (! hookInstalled.exchange (true))
    {
        previousLogger.store (malloc_logger, std::memory_order_relaxed);
        malloc_logger = countHeapEvent;
    }
   #endif

    watchedThread.store (pthread_self(), std::memory_order_relaxed);
    watchingAThread.store (true, std::memory_order_release);
}

AllocationWatch::~AllocationWatch() noexcept
{
    watchingAThread.store (false, std::memory_order_release);

   #if defined(__APPLE__)
    if (hookInstalled.exchange (false))
        malloc_logger = previousLogger.load (std::memory_order_relaxed);
   #endif
}

int AllocationWatch::count() noexcept { return heapEvents.load (std::memory_order_relaxed); }

bool AllocationWatch::seesDirectHeapCalls() noexcept
{
    int seen = 0;
    {
        const AllocationWatch watch;
        void* volatile direct = std::malloc (64);
        std::free (direct);
        seen = count();
    }
    heapEvents.store (0, std::memory_order_relaxed); // 陽性対照の回数を、後の count() に残さない
    return seen >= 2;
}
} // namespace cheebow::audio::test

void* operator new (std::size_t size)                                   { return allocate (size); }
void* operator new[] (std::size_t size)                                 { return allocate (size); }
void* operator new (std::size_t size, std::align_val_t alignment)       { return allocateAligned (size, alignment); }
void* operator new[] (std::size_t size, std::align_val_t alignment)     { return allocateAligned (size, alignment); }
void operator delete (void* memory) noexcept                            { std::free (memory); }
void operator delete[] (void* memory) noexcept                          { std::free (memory); }
void operator delete (void* memory, std::size_t) noexcept               { std::free (memory); }
void operator delete[] (void* memory, std::size_t) noexcept             { std::free (memory); }
void operator delete (void* memory, std::align_val_t) noexcept          { std::free (memory); }
void operator delete[] (void* memory, std::align_val_t) noexcept        { std::free (memory); }
void operator delete (void* memory, std::size_t, std::align_val_t) noexcept    { std::free (memory); }
void operator delete[] (void* memory, std::size_t, std::align_val_t) noexcept  { std::free (memory); }
