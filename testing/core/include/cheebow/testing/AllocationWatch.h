// SPDX-License-Identifier: AGPL-3.0-or-later
// ヒープの操作の検出 (リアルタイム安全性のテスト用。QUALITY_LESSONS Q10 の計測)。
// 由来: FXtend tests/RealtimeTests.cpp の AllocationWatch (d7f15bb の版。docs/REUSE_LOG.md)。
// 陽性対照と「未検査」の考え方は FMLUME tests/TestFramework.h、POLYBRISK tests/midi/RealtimeTests.cpp。
//
//   CHECK (AllocationWatch::seesDirectHeapCalls());   // 陽性対照。false なら計測できていない (未検査。成功に数えない)
//   {
//       const cheebow::audio::test::AllocationWatch watch;
//       processor.processBlock (buffer, midi);
//   }
//   CHECK (AllocationWatch::count() == 0);
//
// 2 つの網で数える (どちらか片方では穴がある):
// - operator new / delete の置き換え。malloc を直接呼ぶ確保 (juce::MidiMessage の長いメッセージ、
//   HeapBlock、realloc) は見えない。
// - macOS の malloc_logger。既定のアロケーターの malloc・calloc・realloc・free のすべてで、呼んだスレッドの上で
//   呼ばれる。ASan / TSan は自前のアロケーターを使うので呼ばれない → seesDirectHeapCalls() が false になる。
// - Windows (M11.2-1、M11.2-3): malloc_logger にあたる公開のフックが Release の CRT にないので、operator new / delete の置き換え
//   (解放も operator delete で数える) に、このプロセスの中のインポートの表 (IAT) の差し替えを足す:
//     (1) テストの実行ファイルのインポート: malloc・calloc・realloc・free・_recalloc・_expand・_aligned_*・_aligned_offset_*、
//         HeapAlloc・HeapReAlloc・HeapFree。製品・JUCE・Kit のコード (テストの実行ファイルに静的にリンクされる) からの直接の呼び出し。
//     (2) CRT の DLL (ucrtbase.dll) のインポート: HeapAlloc・HeapReAlloc・HeapFree。CRT のヒープを通る確保と解放は、呼んだ場所
//         (MSVCP140.dll、CRT の中の _strdup など) に関係なく、最後にここを通る。
//   見えないもの (Windows): VirtualAlloc・MapViewOfFile などページ単位の確保、システムの DLL (kernel32・user32・ole32 など) の
//   中での確保 (CoTaskMemAlloc、GlobalAlloc、LocalAlloc、RtlAllocateHeap の直接の呼び出し)、CRT を静的にリンクした別の DLL の中の確保、
//   遅延読み込み・序数でのインポート・GetProcAddress で取った関数の呼び出し。CRT を静的にリンクした実行ファイル (/MT) では
//   (1) の HeapAlloc だけで数える。seesDirectHeapCalls() は (2) (/MT では (1) の HeapAlloc) で malloc と free が見えたときだけ true。
//   見えなければ false (未検査。成功に数えない)。差し替えは最初の監視で 1 度だけ行い、プロセスの終わりまで残す
//   (監視の外では、数えずに元の関数を呼ぶだけ)。ほかのプロセスとシステム全体には触れない。スレッドは GetCurrentThreadId() で比べる (確保しない)。
// operator new は中で malloc を呼ぶので、同じ確保を 2 回数えることがある。count() は「見えたヒープの操作の回数」
// (free を含む)。意味があるのは 0 かどうかだけ。
//
// 契約:
// - 数えるのは、AllocationWatch を作ったスレッドが、その寿命のあいだに行ったヒープの操作だけ。
//   どのスレッドかは atomic に入れた pthread_t と pthread_self() で比べる。thread_local は使わない:
//   フックはプロセスのすべてのスレッドで呼ばれ、スレッドが thread_local に初めて触れると、それ自体が
//   確保をする (dyld の _tlv_get_addr が calloc を呼ぶ) ので、フックが再び呼ばれて再帰する
//   (FXtend 0.1.4: Rosetta 2 で停止、arm64 で異常終了)。pthread_self() はスレッドのレジスターを読むだけで確保しない。
// - 同時に 1 つだけ。入れ子にしない。監視中に別の AllocationWatch を作ると、前のものは無効になる。
// - フック (malloc_logger) は、作ったときに入れ、壊したときに前の値へ戻す。前の値 (Malloc Stack Logging など) が
//   あれば、フックの中から呼び続ける。malloc_logger は libmalloc が同期なしで読むグローバル変数なので、
//   入れ替えはほかのスレッドが確保していない時に行うのが望ましい (テストの準備と後片付けの間)。
// - 最適化が消した確保 (すぐ解放される new など) は数えない。出荷するのと同じ最適化で測るのが目的なので、それでよい。
// - ロックの待ち、システムコール、直接の mmap は検出しない。確保ゼロ = リアルタイム安全ではない。
// - 実行ファイルに CheebowAudioKit::testing_alloc をリンクして使う (リンクしないとリンクエラーになる)。
//   置き換えはプログラム全体に効くので、テスト実行ファイルだけにリンクする。**製品 (プラグイン) にはリンクしない**
//   (cheebow_add_plugin_tests はテストの実行ファイルにだけリンクする)。
// - ASan / TSan のビルドではリンクしない (operator new の置き換えがサニタイザーと衝突する。
//   malloc_logger も呼ばれない)。
#pragma once

namespace cheebow::audio::test
{
struct AllocationWatch
{
    AllocationWatch() noexcept;
    ~AllocationWatch() noexcept;

    AllocationWatch (const AllocationWatch&) = delete;
    AllocationWatch& operator= (const AllocationWatch&) = delete;

    /** 直近の監視で見えた、ヒープの操作の回数 (確保と解放。同じ確保を 2 回数えることがある)。 */
    static int count() noexcept;

    /** 直近の監視で、どの網が何回見たか (網の自己検証用。合計が count()。判定には count() を使う)。 */
    struct Breakdown
    {
        int newDelete;   // operator new / delete の置き換え (Windows は解放も。macOS は確保だけ)
        int crtImports;  // Windows: 実行ファイルのインポートの malloc・calloc・realloc・free・_aligned_* など
        int win32Heap;   // Windows: 実行ファイルと CRT の DLL のインポートの HeapAlloc・HeapReAlloc・HeapFree
        int mallocLogger; // macOS: malloc_logger
    };
    static Breakdown breakdown() noexcept;

    /** 陽性対照: 監視の中で malloc と free を直接 1 回ずつ呼び、それが見えるか (macOS: malloc_logger、Windows: CRT のヒープの出口)。
        false なら、malloc を直接呼ぶ確保は見えていない (未検査)。監視の外で呼ぶ。 */
    static bool seesDirectHeapCalls() noexcept;
};
} // namespace cheebow::audio::test
