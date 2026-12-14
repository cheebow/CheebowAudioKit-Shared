// SPDX-License-Identifier: AGPL-3.0-or-later
// 音色の適用の範囲: 「ホストへの通知の保留 → 状態のロック」の順を、型で決める (段階 6G-4、QUALITY_LESSONS Q08・Q09)。
// 由来: SONOVEIL Source/PluginProcessor.h の ApplyScope の考え方 (docs/REUSE_LOG.md)。新しい製品の標準の形。
//
// 状態の復元とプリセットの適用は、この範囲の中で行う:
//   {
//       const ApplyScope scope (hostNotifier, stateLock, applySerial);   // 保留を始め、ロックを取り、通し番号を進める
//       applyState (...);                                                // パラメーターを確定する。ホストへの通知は貯まる
//       ...プリセット名など、状態と一緒に動くものもここで確定する...
//   }                                                                    // ロックを離し、その後で、貯めた通知を同じスレッドから渡す
//
// 守られること:
//   - ホストは、状態のロックを持たれていないときにだけ呼ばれる (通知の中でホストが別のスレッドの状態の保存・復元を待っても、止まらない)。
//   - ホストが通知を受けたとき、音色はもう全部確定している (通知の中から状態を読むと、適用の済んだ音色が返る)。
//   - 通知は、適用を呼んだスレッドの上で、JUCE が出した順のまま渡る (メッセージスレッドへ移さない)。
//   - 貯めた後で別の適用が済んでいたら (別のスレッド、または通知の中からの再入)、古い値ではなく今の値が渡る。何も省かない
//     (ジェスチャーの begin / end はそのまま渡るので、対が崩れない)。
//
// 使う側の約束:
//   - 状態を読む側 (getStateInformation など) は、同じ stateLock を juce::ScopedLock で取る (保留は要らない)。
//   - applySerial は、プロセッサーのメンバー (最初は 0)。この範囲だけが、ロックの下で進める。
//   - オーディオスレッドでは作らない (ロックを待ち、通知を貯めるときに確保する)。
//   - 入れ子にできる (stateLock は再帰的)。内側の通知は、同じスレッドの最も外側の範囲が終わるときに渡る。
//   - HostNotifier は、プロセッサーの最初のメンバーにし、addListener / removeListener をそこへ回す (HostNotifier.h の使い方)。
// ファイルを書く間は stateLock を持たない (独立コードレビュー 1 の K-4 は、共通プリセット管理基盤で解消): プリセットの保存は、
// stateLock の下でいまの音を読み、離してからファイルを書き、書いた後で「その間に音色が入れ替わっていないか」を stateLock の下で
// 確かめる (presets/PresetSession.h、plugin/KitPreset.h の ApvtsSoundPort)。別のスレッドの状態の保存・復元は、フォルダーの
// ロックやファイル I/O を待たない。オーディオスレッドは stateLock を取らない。
// 解決しないこと (HostNotifier.h の既知の制限): ふつうの編集 (ノブ、オートメーション) の通知は、この範囲を通らず、その場で渡る。
#pragma once

#include <cheebow/audio/plugin/HostNotifier.h>

#include <cstdint>

namespace cheebow::audio::plugin
{
class ApplyScope final
{
public:
    ApplyScope (HostNotifier& notifier, const juce::CriticalSection& stateLock, std::uint64_t& applySerial)
        : notifications (notifier), lock (stateLock)
    {
        notifier.soundApplied (++applySerial); // ロックの下。これより前に貯まった値は「古い」になる
    }

private:
    // メンバーの順が、この型の意味: 保留が先に作られ、ロックが先に壊れる (ロックを離してから通知が渡る)
    const HostNotifier::Deferral notifications;
    const juce::ScopedLock lock;

    JUCE_DECLARE_NON_COPYABLE (ApplyScope)
};
} // namespace cheebow::audio::plugin
