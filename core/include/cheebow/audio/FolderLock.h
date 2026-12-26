// SPDX-License-Identifier: AGPL-3.0-or-later
// フォルダーを変更する書き手どうしの排他 (Q05)。JUCE に依存しない。
//
// 同じフォルダーを使うすべてのインスタンス (同じホストの中の複数のインスタンス、別のプロセス、製品版と Dev 版) は、
// 変更を次の順で行う: ロックを取る (ほかは待つ) -> 今のフォルダーを見る -> 決める -> 書く -> 外す。
//  - ロックは、フォルダーの中の鍵ファイル (名前は呼び出し側が決める。Kit のプリセットは ".presets.lock") への助言ロック
//    (flock)。開いたファイルごとのロックなので、同じプロセスの別のインスタンスとも、別のプロセスとも排他になる。
//  - ファイルを閉じたとき (このオブジェクトの破棄)、またはプロセスが終わったとき (異常終了を含む) に OS が外す。
//    鍵ファイルは消さない (使用中に消すと、2 つの書き手がそれぞれ「その」ロックを持てるようになる)。
//  - 取れなければ held() が false で、呼び出し側は何も変えない。理由は status() で区別する:
//      lockTimeout      ほかの書き手が待ち時間の間ずっと持っていた
//      lockUnsupported  ディスクがロックに対応しない (保存しない。ロックなしで書くフォールバックはしない)
//      lockUnavailable  ENOLCK (システムのロックが足りない)
//      lockRecursive    このスレッドが、同じ鍵ファイルのロックを既に持っている (待たずに失敗する。自分を待たない)
//      ioError          フォルダーがない、鍵ファイルを開けない、そのほか (systemError)。どれかは outcome().stage で区別する:
//                         Stage::lockFolder  フォルダーがない・フォルダーでない (ENOENT、ENOTDIR など)
//                         Stage::lockFile    鍵ファイルを開けない・調べられない (EACCES、EISDIR、ELOOP など)
//                         Stage::lock        ロックの取得そのもの (flock の失敗。時間切れ・非対応・ENOLCK・再帰もこれ)
//                       製品は文面を解析せず、status と stage で分ける (K-2)。
//  - 助言ロックなので、ロックを取らない書き手 (Finder、ほかのソフト、旧版) は止められない。
//
// 別のスレッドで破棄してよい (K-1)。同じスレッドの 2 回目の検出は、取ったスレッドについて行い、記録はこのオブジェクトごとに持つ
// (破棄したスレッドに関係なく、このロックの記録だけを消す)。コピーもムーブもできない。
//
// 使うのはメッセージスレッドなど、オーディオでないスレッドだけ。待つ間、呼んだスレッドは止まる (最大 waitMilliseconds)。
// オーディオスレッドでは決して使わない。ロックを持ったまま、ホストへの通知や UI のコールバックを呼ばない。
//
// Windows (M11.1-3b、D-158): flock の代わりに、鍵ファイルの先頭の 1 バイトへの LockFileEx (排他、待たない) を 2 ms ごとに試す。
// 性質は同じ (開いたファイルごと、閉じるかプロセスが終われば OS が外す)。強制のロックだが、鍵ファイルは誰も読み書きしない。
// 異常終了した持ち主のロックは OS が外すが、外れるまでの時間は保証されていない (実測と扱いは docs/WINDOWS_FILE_CONTRACT.md §2.8)。
// systemError は GetLastError() の値。鍵ファイルがリパースポイント (リンク) なら開かない (Stage::lockFile)。
//
// 由来: Kit juce/src/plugin/Presets.cpp の DirectoryLock (Phase 2.2)、FMLUME / FXtend の FolderLock (失敗の種類)。
#pragma once

#include "cheebow/audio/SafeFile.h"

#include <string>

namespace cheebow::audio::files
{
class FolderLock
{
public:
    // folder は既にあること (作らない)。waitMilliseconds の間、取れるまで待つ (0 なら 1 回だけ試す)。
    FolderLock (const std::string& folder, const std::string& lockFileName, int waitMilliseconds);
    ~FolderLock(); // ロックを外す (鍵ファイルは残す)
    FolderLock (const FolderLock&) = delete;
    FolderLock& operator= (const FolderLock&) = delete;

    bool held() const noexcept { return result.ok(); }
    Status status() const noexcept { return result.status; }
    const Result& outcome() const noexcept { return result; }

private:
    Result result;
    detail::NativeFileHandle handle = -1;
    std::uint64_t device = 0, inode = 0;
};
} // namespace cheebow::audio::files
