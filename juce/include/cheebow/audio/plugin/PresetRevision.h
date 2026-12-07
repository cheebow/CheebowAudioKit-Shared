// SPDX-License-Identifier: AGPL-3.0-or-later
// 共有のフォルダーにあるプリセットの「版」と、版で決める規則 (6F-8)。ヘッダーだけ。
//
// プリセットのフォルダーは、動いているすべてのインスタンスとプロセスが共有する。製品が持つ一覧は、最後に見たときの写しに
// すぎない。だから、フォルダーの変更はどれも次の順で行う (製品の側の手順。cheebow/audio/FolderLock.h):
//   フォルダーのロックを取る -> フォルダーを読み直す -> 今ある版をここの規則で確かめる -> 書く (cheebow/audio/SafeFile.h) -> 外す
// ここにあるのは、その「確かめる」の部分だけ:
//   - 版の文字列: どのファイルの、どの中身か ("<内容の SHA-256>:<ファイル名>"。読めないファイルにも版がある)
//   - 置き換えの規則: 置き換えてよいのは、呼び出し側が知っている版だけ。利用者に確かめた直後に版が違えば、もう一度尋ねずに断る
//   - 改名・削除の規則: 利用者が見ていた版のままのときだけ行う
// 複製されたファイルの扱い (新製品の標準。独立コードレビュー 1 の S-2): 利用者が Finder でプリセットのファイルを複製すると、
// 同じ ID・同じ名前のファイルが 2 つできる。そのとき、
//   - 上書き保存の対象は、ID や名前で探し直さず、**読み込んだファイル** (読み込み・保存のときに控えたファイル名と版) で決める。
//     そのファイルがなくなっていれば、ほかの同じ ID のファイルへ黙って書かない (利用者に確かめるか、別名での保存を求める)。
//     中身まで同じ複製どうしは版では区別できないので、ファイル名も控える。
//   - 同じ ID・名前のファイルが複数あることは、一覧のエラーとして見せる (どれか 1 つを黙って選ばない)。
// ファイルの形式、置き場、名前の決め方、一覧、文面、画面の流れは製品のもの。版はメモリーの中だけで使い、ファイルにも
// ホストの状態にも保存しない (形を変えても、保存済みのデータには影響しない)。
//
// メッセージスレッドなど、オーディオでないスレッドで使う (ファイルを読む)。
// 由来: POLYBRISK src/state/PresetManager.cpp、FXtend src/preset/PresetManager.cpp (同じ形の実装)。docs/REUSE_LOG.md。
#pragma once

#include <cheebow/audio/SafeFile.h>

#include <juce_core/juce_core.h>
#include <juce_cryptography/juce_cryptography.h>

#include <string>

namespace cheebow::audio::presets
{
// ある名前のファイルの、ある中身。同じ版 = 同じファイル名で、同じバイト列。
inline juce::String revisionOf (const juce::String& fileName, const void* data, size_t numBytes)
{
    return juce::SHA256 (data, numBytes).toHexString() + ":" + fileName;
}

inline juce::String revisionOf (const juce::String& fileName, const juce::MemoryBlock& bytes)
{
    return revisionOf (fileName, bytes.getData(), bytes.getSize());
}

// プリセットであり得る大きさ (maxBytes) までのファイルを読む。ない・通常ファイルでない・大きすぎる・読む間に変わった・読めない
// なら false (bytes は空)。開いたファイルそのものを調べてから読む (files::readRegularFile。6H-R1 の K-1): FIFO やデバイスで
// 止まらず、上限を超えて読まない。通常ファイルへのシンボリックリンクは、これまでどおりたどる (LinkPolicy::follow)。
inline bool readLimited (const juce::File& file, juce::int64 maxBytes, juce::MemoryBlock& bytes)
{
    bytes.reset();
    std::string content;

    if (files::readRegularFile (file.getFullPathName().toStdString(), maxBytes, files::LinkPolicy::follow, content) != files::ReadStatus::ok)
        return false;

    bytes.append (content.data(), content.size());
    return true;
}

// その名前のファイルの今の版。プリセットとして読めなくても (大きすぎる、開けない)、何かの版は返す:
// "unread:<大きさ>:<更新時刻 ms>:<ファイル名>"。読める版とは決して等しくならない。
inline juce::String revisionOfFile (const juce::File& file, juce::int64 maxBytes)
{
    juce::MemoryBlock bytes;

    if (! readLimited (file, maxBytes, bytes))
        return "unread:" + juce::String (file.getSize()) + ":" + juce::String (file.getLastModificationTime().toMilliseconds()) + ":" + file.getFileName();

    return revisionOf (file.getFileName(), bytes);
}

// 版が指すファイル名。ファイル名に ":" があっても、そのまま返す。版の形でなければ空。
inline juce::String fileNameOfRevision (const juce::String& revision)
{
    // "unread:" の後ろは、大きさ、更新時刻、ファイル名の順 (前の 2 つは数字だけ)
    auto rest = revision.startsWith ("unread:") ? revision.fromFirstOccurrenceOf (":", false, false).fromFirstOccurrenceOf (":", false, false)
                                                : revision;
    return rest.fromFirstOccurrenceOf (":", false, false);
}

// 既にあるプリセットを置き換えてよいか。
enum class ReplaceDecision
{
    replace,          // 今ある版は、呼び出し側が知っていて置き換える版
    askUser,          // 違う版 (または、知っている版がない): 何も書かず、利用者に尋ねる
    changedSinceAsked // 利用者に尋ねた直後なのに、尋ねた版ではなくなっている: もう一度尋ねず、断る (答えは別の版についてのもの)
};

// onDisk: ロックの中で読み直した、今ある版。allowed: 置き換えてよい版 (このインスタンスが自分で読み込んだ・保存した版、
// または利用者に尋ねたときに見せた版)。空なら、どの版も置き換えない。userWasJustAsked: 利用者の確認の直後の保存か。
inline ReplaceDecision decideReplace (const juce::String& onDisk, const juce::String& allowed, bool userWasJustAsked)
{
    if (allowed.isNotEmpty() && onDisk == allowed)
        return ReplaceDecision::replace;

    return userWasJustAsked ? ReplaceDecision::changedSinceAsked : ReplaceDecision::askUser;
}

// 利用者が見ていたプリセットが、ロックの中で読み直した今も同じ版か (改名・削除の前に確かめる)。
enum class SeenVersion
{
    unchanged,
    gone,   // そのファイルのプリセットがもうない (ほかで削除・改名された)
    changed // あるが、見ていた版ではない
};

// onDisk: 読み直した一覧にある、そのファイルの版 (なければ nullptr)。seen: 利用者が見ていた版 (空なら、どの版とも一致しない)。
inline SeenVersion compareWithSeen (const juce::String* onDisk, const juce::String& seen)
{
    if (onDisk == nullptr)
        return SeenVersion::gone;

    return seen.isNotEmpty() && *onDisk == seen ? SeenVersion::unchanged : SeenVersion::changed;
}
} // namespace cheebow::audio::presets
