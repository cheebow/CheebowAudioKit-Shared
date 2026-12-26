// SPDX-License-Identifier: AGPL-3.0-or-later
// SafeFile と FolderLock に、わざと失敗を起こさせる (テスト専用)。
//
// 注入口は、Core のソースを CHEEBOW_AUDIO_FILE_FAULTS=1 でコンパイルしたときだけ存在する (tests/CMakeLists.txt の
// cheebow_kit_files_tests)。製品がリンクする CheebowAudioKit::core には入らない (CTest no_file_faults_in_basicsynth が、
// プラグインのバイナリーに注入口の印 ".cheebow-file-faults-collision.tmp" がないことを確かめる)。
// 既定値では何もしない。
// Windows (core/src/SafeFileWindows.cpp) でも同じ注入口を使う。「errno」と書いた値は、Windows では GetLastError() の値を入れる
// (値はそのまま Result::systemError になる)。rename・renamex_np・link・flock は、Windows では対応する操作を指す
// (名前の変更、置き換えない名前の変更、LockFileEx)。ハードリンクの段は Windows にないので、noHardLinks と
// failUnlinkAfterLink は Windows では何も変えない (D-159)。
#pragma once

#include <atomic>
#include <cstdint>
#include <functional>
#include <string>

namespace cheebow::audio::files::testing
{
struct FileFaults
{
    std::atomic<int> createTemporaryError { 0 };       // 一時ファイルを作る代わりに、この errno で失敗する
    std::atomic<int> temporaryNameCollisions { 0 };    // 最初のこの回数は、一時ファイルの名前に collisionName を使う
    std::atomic<std::int64_t> failWriteAfterBytes { -1 }; // 一時ファイルがこのバイト数になったら、書き込みが失敗する
    std::atomic<int> maxBytesPerWrite { 0 };           // 1 回の write(2) に渡す最大のバイト数 (部分書き込みを起こす)
    std::atomic<bool> failSync { false };
    std::atomic<bool> failClose { false };
    std::atomic<bool> failPublish { false };           // 名前を与える操作 (rename、renamex_np、link、名前の確保)
    std::atomic<bool> noExclusiveRename { false };     // renamex_np (RENAME_EXCL) のないディスクのように振る舞う
    std::atomic<bool> noHardLinks { false };           // link(2) のないディスクのように振る舞う (POSIX だけ)
    std::atomic<bool> failUnlinkAfterLink { false };   // link のあと、古い名前を消せない (POSIX だけ)
    std::atomic<int> lockError { 0 };                  // flock を試す代わりに、この errno で失敗する
    // Windows だけ (M11.1-3b。POSIX では何も起こさない): 名前を与える操作の最初のこの回数は、共有違反
    // (ERROR_SHARING_VIOLATION) で失敗する。ほかのソフトが対象を一時的に開いている場合の、試し直しの確認
    std::atomic<int> publishSharingViolations { 0 };
    std::function<void()> beforeReservedMove;          // moveFileAsNew の 3 (名前の確保) で、確認と rename の直前
    std::function<void()> beforeReplace;               // publishReplacing で、対象のロックを取ったあと、照合の直前
    std::function<void (const std::string&)> beforeDiscard; // 一時ファイルを消す直前 (その名前)

    static constexpr const char* collisionName = ".cheebow-file-faults-collision.tmp";
    void reset();
};

FileFaults& fileFaults();
} // namespace cheebow::audio::files::testing
