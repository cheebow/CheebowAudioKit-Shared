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

    /** 陽性対照: 監視の中で malloc と free を直接 1 回ずつ呼び、それが見えるか (malloc_logger が働いているか)。
        false なら、malloc を直接呼ぶ確保は見えていない (未検査)。監視の外で呼ぶ。 */
    static bool seesDirectHeapCalls() noexcept;
};
} // namespace cheebow::audio::test
