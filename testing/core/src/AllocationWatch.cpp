// SPDX-License-Identifier: AGPL-3.0-or-later
// 由来: FXtend tests/RealtimeTests.cpp (d7f15bb の版。docs/REUSE_LOG.md)。前のフックを呼び続ける処理を追加。
// 契約は cheebow/testing/AllocationWatch.h。
#include <cheebow/testing/AllocationWatch.h>

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstdlib>
#include <new>

#if defined(_WIN32)
 #ifndef WIN32_LEAN_AND_MEAN
  #define WIN32_LEAN_AND_MEAN
 #endif
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #include <windows.h>
 #include <malloc.h>
 #include <cstring>
#else
 #include <pthread.h>
#endif

#if defined(__APPLE__)
// libmalloc のフック (<malloc/malloc.h> には宣言がない。macOS の libmalloc が定義する公開のシンボル)
extern "C" void (*malloc_logger) (std::uint32_t type, std::uintptr_t arg1, std::uintptr_t arg2, std::uintptr_t arg3,
                                  std::uintptr_t result, std::uint32_t numHotFramesToSkip);
#endif

namespace
{
// スレッドの名前。どちらも、確保せず、thread_local に触れずに取れる (Windows: GetCurrentThreadId は TEB を読むだけ。M11.2-1)
#if defined(_WIN32)
using ThreadName = DWORD;
ThreadName thisThread() noexcept { return GetCurrentThreadId(); }
bool sameThread (ThreadName a, ThreadName b) noexcept { return a == b; }
#else
using ThreadName = pthread_t;
ThreadName thisThread() noexcept { return pthread_self(); }
bool sameThread (ThreadName a, ThreadName b) noexcept { return pthread_equal (a, b) != 0; }
#endif

static_assert (std::atomic<ThreadName>::is_always_lock_free, "the watched thread must be read without a lock");

std::atomic<bool> watchingAThread { false };
std::atomic<ThreadName> watchedThread {};
std::atomic<int> heapEvents { 0 };

// 網ごとの内訳 (自己検証用。合計は heapEvents)
std::atomic<int> newDeleteEvents { 0 };
std::atomic<int> crtImportEvents { 0 };
std::atomic<int> win32HeapEvents { 0 };
std::atomic<int> loggerEvents { 0 };

/** 呼んだスレッドが監視中のスレッドか。確保せず、thread_local に触れない (フックの中から呼ぶ)。 */
bool onWatchedThread() noexcept
{
    return watchingAThread.load (std::memory_order_acquire)
        && sameThread (watchedThread.load (std::memory_order_relaxed), thisThread());
}

/** 監視中のスレッドの上なら 1 回数える。確保しない (フックの中から呼ぶ)。 */
void note (std::atomic<int>& net) noexcept
{
    if (onWatchedThread())
    {
        heapEvents.fetch_add (1, std::memory_order_relaxed);
        net.fetch_add (1, std::memory_order_relaxed);
    }
}

void* allocate (std::size_t size)
{
    note (newDeleteEvents);

    if (void* memory = std::malloc (size > 0 ? size : 1))
        return memory;

    throw std::bad_alloc();
}

void* allocateAligned (std::size_t size, std::align_val_t alignment)
{
    note (newDeleteEvents);

    void* memory = nullptr;

   #if defined(_WIN32)
    // Windows の CRT: 整列つきの確保は _aligned_malloc。返すのは _aligned_free だけ (free では返せない)
    memory = _aligned_malloc (size > 0 ? size : 1, std::max (sizeof (void*), static_cast<std::size_t> (alignment)));
    if (memory == nullptr)
        throw std::bad_alloc();
   #else
    if (posix_memalign (&memory, std::max (sizeof (void*), static_cast<std::size_t> (alignment)), size > 0 ? size : 1) != 0)
        throw std::bad_alloc();
   #endif

    return memory;
}

// macOS では、解放は malloc_logger が数える。Windows でも operator delete で数える (空のポインターは数えない)
void release (void* memory) noexcept
{
   #if defined(_WIN32)
    if (memory != nullptr)
        note (newDeleteEvents);
   #endif
    std::free (memory);
}

void releaseAligned (void* memory) noexcept
{
   #if defined(_WIN32)
    if (memory != nullptr)
        note (newDeleteEvents);
    _aligned_free (memory);
   #else
    std::free (memory);
   #endif
}

#if defined(__APPLE__)
using MallocLogger = void (*) (std::uint32_t, std::uintptr_t, std::uintptr_t, std::uintptr_t, std::uintptr_t, std::uint32_t);

// フックを入れる前の値。監視の外では書かない (入れ替えは AllocationWatch の構築と破棄だけ)。
std::atomic<MallocLogger> previousLogger { nullptr };
std::atomic<bool> hookInstalled { false };

void countHeapEvent (std::uint32_t type, std::uintptr_t a1, std::uintptr_t a2, std::uintptr_t a3, std::uintptr_t result, std::uint32_t skip)
{
    note (loggerEvents);

    if (const auto previous = previousLogger.load (std::memory_order_relaxed))
        previous (type, a1, a2, a3, result, skip + 1);
}
#endif

#if defined(_WIN32)
// ---- Windows の網 (M11.2-3): このプロセスの中の、インポートの表 (IAT) の差し替え ------------------------------------------
// malloc_logger にあたる公開のフックが Release の CRT (ucrtbase.dll) にないので、呼び出しの入口を、このプロセスの中だけで差し替える。
//   (1) テストの実行ファイルのインポート: malloc・calloc・realloc・free・_recalloc・_expand・_aligned_* (CRT の DLL から)、
//       HeapAlloc・HeapReAlloc・HeapFree (kernel32 から)。製品・JUCE・Kit のコードはテストの実行ファイルに静的にリンクされるので、
//       そこからの直接の呼び出しは、すべてここを通る (/MD では `call [__imp_malloc]`。Release の最適化でも変わらない)。
//   (2) CRT の DLL (ucrtbase.dll) のインポート: HeapAlloc・HeapReAlloc・HeapFree。CRT の確保は、どこから呼ばれても
//       (MSVCP140.dll の中、CRT の中の _strdup など) 最後にここを通る。
// 書き換えるのは、このプロセスに読み込まれた 2 つのモジュールのインポートの表の中の、関数のアドレスだけ。コードは書き換えない。
// ほかのプロセス、システム全体のフック、レジストリー、ドライバーには触れない。権限は要らない。
// 差し替えは最初の AllocationWatch で 1 度だけ行い、プロセスの終わりまで残す (監視の外では数えずに元の関数を呼ぶだけ)。
// フックは確保せず、ロックを取らず、thread_local に触れない。
namespace winnet
{
using MallocFn = void* (__cdecl*) (std::size_t);
using CallocFn = void* (__cdecl*) (std::size_t, std::size_t);
using ReallocFn = void* (__cdecl*) (void*, std::size_t);
using RecallocFn = void* (__cdecl*) (void*, std::size_t, std::size_t);
using FreeFn = void (__cdecl*) (void*);
using AlignedMallocFn = void* (__cdecl*) (std::size_t, std::size_t);
using AlignedReallocFn = void* (__cdecl*) (void*, std::size_t, std::size_t);
using AlignedRecallocFn = void* (__cdecl*) (void*, std::size_t, std::size_t, std::size_t);
using AlignedOffsetMallocFn = void* (__cdecl*) (std::size_t, std::size_t, std::size_t);
using AlignedOffsetReallocFn = void* (__cdecl*) (void*, std::size_t, std::size_t, std::size_t);
using AlignedOffsetRecallocFn = void* (__cdecl*) (void*, std::size_t, std::size_t, std::size_t, std::size_t);
using HeapAllocFn = LPVOID (WINAPI*) (HANDLE, DWORD, SIZE_T);
using HeapReAllocFn = LPVOID (WINAPI*) (HANDLE, DWORD, LPVOID, SIZE_T);
using HeapFreeFn = BOOL (WINAPI*) (HANDLE, DWORD, LPVOID);

// 元の関数。差し替えの前に書き、その後は読むだけ。
MallocFn realMalloc = nullptr;
CallocFn realCalloc = nullptr;
ReallocFn realRealloc = nullptr;
RecallocFn realRecalloc = nullptr;
ReallocFn realExpand = nullptr;
FreeFn realFree = nullptr;
AlignedMallocFn realAlignedMalloc = nullptr;
AlignedReallocFn realAlignedRealloc = nullptr;
AlignedRecallocFn realAlignedRecalloc = nullptr;
FreeFn realAlignedFree = nullptr;
AlignedOffsetMallocFn realAlignedOffsetMalloc = nullptr;
AlignedOffsetReallocFn realAlignedOffsetRealloc = nullptr;
AlignedOffsetRecallocFn realAlignedOffsetRecalloc = nullptr;
// Win32 のヒープは、モジュールごとに元の関数を覚える (0: テストの実行ファイル、1: CRT の DLL)。同じ名前でも、モジュールによって
// 指す先が違う (実測: HeapFree は、実行ファイルでは kernel32、ucrtbase.dll では kernelbase を指す。HeapAlloc はどちらも ntdll)
HeapAllocFn realHeapAlloc[2] = {};
HeapReAllocFn realHeapReAlloc[2] = {};
HeapFreeFn realHeapFree[2] = {};

void* __cdecl hookMalloc (std::size_t n)                                { note (crtImportEvents); return realMalloc (n); }
void* __cdecl hookCalloc (std::size_t c, std::size_t n)                 { note (crtImportEvents); return realCalloc (c, n); }
void* __cdecl hookRealloc (void* p, std::size_t n)                      { note (crtImportEvents); return realRealloc (p, n); }
void* __cdecl hookRecalloc (void* p, std::size_t c, std::size_t n)      { note (crtImportEvents); return realRecalloc (p, c, n); }
void* __cdecl hookExpand (void* p, std::size_t n)                       { note (crtImportEvents); return realExpand (p, n); }
void __cdecl hookFree (void* p)                                         { if (p != nullptr) note (crtImportEvents); realFree (p); }
void* __cdecl hookAlignedMalloc (std::size_t n, std::size_t a)          { note (crtImportEvents); return realAlignedMalloc (n, a); }
void* __cdecl hookAlignedRealloc (void* p, std::size_t n, std::size_t a) { note (crtImportEvents); return realAlignedRealloc (p, n, a); }
void* __cdecl hookAlignedRecalloc (void* p, std::size_t c, std::size_t n, std::size_t a) { note (crtImportEvents); return realAlignedRecalloc (p, c, n, a); }
void __cdecl hookAlignedFree (void* p)                                  { if (p != nullptr) note (crtImportEvents); realAlignedFree (p); }
void* __cdecl hookAlignedOffsetMalloc (std::size_t n, std::size_t a, std::size_t o) { note (crtImportEvents); return realAlignedOffsetMalloc (n, a, o); }
void* __cdecl hookAlignedOffsetRealloc (void* p, std::size_t n, std::size_t a, std::size_t o) { note (crtImportEvents); return realAlignedOffsetRealloc (p, n, a, o); }
void* __cdecl hookAlignedOffsetRecalloc (void* p, std::size_t c, std::size_t n, std::size_t a, std::size_t o) { note (crtImportEvents); return realAlignedOffsetRecalloc (p, c, n, a, o); }

template <int M> LPVOID WINAPI hookHeapAlloc (HANDLE heap, DWORD flags, SIZE_T n)             { note (win32HeapEvents); return realHeapAlloc[M] (heap, flags, n); }
template <int M> LPVOID WINAPI hookHeapReAlloc (HANDLE heap, DWORD flags, LPVOID p, SIZE_T n) { note (win32HeapEvents); return realHeapReAlloc[M] (heap, flags, p, n); }
template <int M> BOOL WINAPI hookHeapFree (HANDLE heap, DWORD flags, LPVOID p)                { if (p != nullptr) note (win32HeapEvents); return realHeapFree[M] (heap, flags, p); }

struct Hook
{
    const char* name;
    void* replacement;
    void** original;
};

template <typename Fn>
Hook hook (const char* name, Fn replacement, Fn* original) noexcept
{
    return { name, reinterpret_cast<void*> (replacement), reinterpret_cast<void**> (original) };
}

const Hook crtHooks[] = {
    hook ("malloc", hookMalloc, &realMalloc),
    hook ("calloc", hookCalloc, &realCalloc),
    hook ("realloc", hookRealloc, &realRealloc),
    hook ("_recalloc", hookRecalloc, &realRecalloc),
    hook ("_expand", hookExpand, &realExpand),
    hook ("free", hookFree, &realFree),
    hook ("_aligned_malloc", hookAlignedMalloc, &realAlignedMalloc),
    hook ("_aligned_realloc", hookAlignedRealloc, &realAlignedRealloc),
    hook ("_aligned_recalloc", hookAlignedRecalloc, &realAlignedRecalloc),
    hook ("_aligned_free", hookAlignedFree, &realAlignedFree),
    hook ("_aligned_offset_malloc", hookAlignedOffsetMalloc, &realAlignedOffsetMalloc),
    hook ("_aligned_offset_realloc", hookAlignedOffsetRealloc, &realAlignedOffsetRealloc),
    hook ("_aligned_offset_recalloc", hookAlignedOffsetRecalloc, &realAlignedOffsetRecalloc),
};

const Hook programHeapHooks[] = {
    hook<HeapAllocFn> ("HeapAlloc", hookHeapAlloc<0>, &realHeapAlloc[0]),
    hook<HeapReAllocFn> ("HeapReAlloc", hookHeapReAlloc<0>, &realHeapReAlloc[0]),
    hook<HeapFreeFn> ("HeapFree", hookHeapFree<0>, &realHeapFree[0]),
};

const Hook crtHeapHooks[] = {
    hook<HeapAllocFn> ("HeapAlloc", hookHeapAlloc<1>, &realHeapAlloc[1]),
    hook<HeapReAllocFn> ("HeapReAlloc", hookHeapReAlloc<1>, &realHeapReAlloc[1]),
    hook<HeapFreeFn> ("HeapFree", hookHeapFree<1>, &realHeapFree[1]),
};

/** module のインポートの表のうち、hooks にある名前の関数のアドレスを差し替える。差し替えた数を返す。確保しない。 */
template <std::size_t N>
int patchImports (HMODULE module, const Hook (&hooks)[N]) noexcept
{
    if (module == nullptr)
        return 0;

    auto* base = reinterpret_cast<std::uint8_t*> (module);
    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*> (base);
    if (dos->e_magic != IMAGE_DOS_SIGNATURE)
        return 0;

    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS*> (base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE)
        return 0;

    const auto& directory = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    if (directory.VirtualAddress == 0)
        return 0;

    int patched = 0;

    for (auto* library = reinterpret_cast<const IMAGE_IMPORT_DESCRIPTOR*> (base + directory.VirtualAddress); library->Name != 0; ++library)
    {
        if (library->OriginalFirstThunk == 0 || library->FirstThunk == 0)
            continue;

        auto* names = reinterpret_cast<const IMAGE_THUNK_DATA*> (base + library->OriginalFirstThunk);
        auto* slots = reinterpret_cast<IMAGE_THUNK_DATA*> (base + library->FirstThunk);

        for (; names->u1.AddressOfData != 0; ++names, ++slots)
        {
            if (IMAGE_SNAP_BY_ORDINAL (names->u1.Ordinal))
                continue;

            const auto* byName = reinterpret_cast<const IMAGE_IMPORT_BY_NAME*> (base + names->u1.AddressOfData);

            for (const auto& h : hooks)
            {
                if (std::strcmp (byName->Name, h.name) != 0)
                    continue;

                auto* slot = reinterpret_cast<void**> (&slots->u1.Function);
                void* const current = *slot;

                if (current == h.replacement)
                    break; // もう差し替えてある

                // 同じ名前の関数が、モジュールによって違う実体を指しているなら、差し替えない (元の関数を 1 つしか覚えないため)
                if (*h.original != nullptr && *h.original != current)
                    break;

                DWORD oldProtection = 0;
                if (! VirtualProtect (slot, sizeof (void*), PAGE_READWRITE, &oldProtection))
                    break;

                *h.original = current;                          // 先に元の関数を覚える (差し替えた瞬間から、ほかのスレッドが呼ぶ)
                MemoryBarrier();
                InterlockedExchangePointer (slot, h.replacement);
                VirtualProtect (slot, sizeof (void*), oldProtection, &oldProtection);
                ++patched;
                break;
            }
        }
    }

    return patched;
}

std::atomic<bool> installed { false };

void install() noexcept
{
    if (installed.exchange (true))
        return;

    const HMODULE program = GetModuleHandleW (nullptr);

    // (1) テストの実行ファイル
    patchImports (program, crtHooks);
    patchImports (program, programHeapHooks);

    // (2) CRT の DLL: 実行ファイルが呼んでいた malloc の実体のあるモジュール (ucrtbase.dll。デバッグの CRT なら ucrtbased.dll)
    if (realMalloc != nullptr)
    {
        HMODULE crt = nullptr;
        if (GetModuleHandleExW (GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                                reinterpret_cast<LPCWSTR> (realMalloc), &crt)
            && crt != program)
            patchImports (crt, crtHeapHooks);
    }
}
} // namespace winnet
#endif
} // namespace

namespace cheebow::audio::test
{
AllocationWatch::AllocationWatch() noexcept
{
    watchingAThread.store (false, std::memory_order_release);

   #if defined(_WIN32)
    winnet::install(); // 監視を始める前に (差し替えそのものは数えない)
   #endif

    heapEvents.store (0, std::memory_order_relaxed);
    newDeleteEvents.store (0, std::memory_order_relaxed);
    crtImportEvents.store (0, std::memory_order_relaxed);
    win32HeapEvents.store (0, std::memory_order_relaxed);
    loggerEvents.store (0, std::memory_order_relaxed);

   #if defined(__APPLE__)
    if (! hookInstalled.exchange (true))
    {
        previousLogger.store (malloc_logger, std::memory_order_relaxed);
        malloc_logger = countHeapEvent;
    }
   #endif

    watchedThread.store (thisThread(), std::memory_order_relaxed);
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

AllocationWatch::Breakdown AllocationWatch::breakdown() noexcept
{
    return { newDeleteEvents.load (std::memory_order_relaxed), crtImportEvents.load (std::memory_order_relaxed),
             win32HeapEvents.load (std::memory_order_relaxed), loggerEvents.load (std::memory_order_relaxed) };
}

bool AllocationWatch::seesDirectHeapCalls() noexcept
{
    bool seen = false;
    {
        const AllocationWatch watch;
        void* volatile direct = std::malloc (64);
        std::free (direct);

       #if defined(_WIN32)
        // Windows: CRT のヒープの出口 (HeapAlloc・HeapFree) で見えること。ここで見えれば、CRT を通る確保は、呼んだ場所に関係なく見える。
        // 実行ファイルのインポートの網 (crtImports) だけが見えている状態は、CRT の中の確保が見えないので「未検査」にする。
        seen = win32HeapEvents.load (std::memory_order_relaxed) >= 2;
       #else
        seen = count() >= 2;
       #endif
    }
    // 陽性対照の回数を、後の count() に残さない
    heapEvents.store (0, std::memory_order_relaxed);
    newDeleteEvents.store (0, std::memory_order_relaxed);
    crtImportEvents.store (0, std::memory_order_relaxed);
    win32HeapEvents.store (0, std::memory_order_relaxed);
    loggerEvents.store (0, std::memory_order_relaxed);
    return seen;
}
} // namespace cheebow::audio::test

void* operator new (std::size_t size)                                   { return allocate (size); }
void* operator new[] (std::size_t size)                                 { return allocate (size); }
void* operator new (std::size_t size, std::align_val_t alignment)       { return allocateAligned (size, alignment); }
void* operator new[] (std::size_t size, std::align_val_t alignment)     { return allocateAligned (size, alignment); }
void operator delete (void* memory) noexcept                            { release (memory); }
void operator delete[] (void* memory) noexcept                          { release (memory); }
void operator delete (void* memory, std::size_t) noexcept               { release (memory); }
void operator delete[] (void* memory, std::size_t) noexcept             { release (memory); }
void operator delete (void* memory, std::align_val_t) noexcept          { releaseAligned (memory); }
void operator delete[] (void* memory, std::align_val_t) noexcept        { releaseAligned (memory); }
void operator delete (void* memory, std::size_t, std::align_val_t) noexcept    { releaseAligned (memory); }
void operator delete[] (void* memory, std::size_t, std::align_val_t) noexcept  { releaseAligned (memory); }
