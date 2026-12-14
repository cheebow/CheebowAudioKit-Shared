// SPDX-License-Identifier: AGPL-3.0-or-later
// バージョン付きの状態の保存・復元。ホストへ渡す塊は JUCE の binary-wrapped XML:
//   <ROOT stateVersion="1">
//     <PARAMS><PARAM id="out.gain" value="-12"/>...</PARAMS>     必須、ちょうど 1 つ。直下は PARAM だけ (空でもよい)
//     <EXTRA>{ ...製品が決める JSON のオブジェクト... }</EXTRA>   省略可、最大 1 つ
//   </ROOT>
// 値は実値 (正規化していない)。数値は小数点 '.' の十進表記 (必要なら指数表記) で、float がビット単位で往復する。
// 読み書きはプロセスの数値ロケールに左右されない。
// 読み込みは「全部か、なし」: 形式違い、PARAMS や EXTRA の欠落・重複・型違い、PARAMS の中の PARAM 以外の要素、新しすぎる (または古すぎる) 版、
// 数値でない値があれば、今のパラメーターにも追加データにも手を付けない。
// PARAMS の中で個別の ID が欠けている場合だけ、そのパラメーターが既定値になる (警告)。
// 検証の方針は cheebow/audio/StateValidation.h。
//
// 製品が所有するもの: ルートのタグ名、版の番号、パラメーターの表、古い版からの移行 (migrate)、EXTRA の中身
// (プリセット名、マクロの表示名、画面の大きさなど)。
//
// スレッド: ホストが get/setStateInformation を呼ぶスレッド、またはメッセージスレッド。オーディオスレッドでは呼ばない
// (確保と文字列処理をする)。
//
// ホストへの通知とロック (段階 6G-4): applyState / loadState は、呼んだスレッドの上で、全パラメーターを
// setValueNotifyingHost で設定する (メッセージスレッドへ移さない)。ここはロックを取らない。プロセッサーは、
//   - 適用 (applyState、loadState、プリセットの適用) を ApplyScope (plugin/ApplyScope.h) の中で呼ぶ:
//     通知は貯まり、状態のロックを離した後で、同じスレッドから同じ順で渡る。
//   - 読み取り (captureState、saveState) を、同じ状態のロックの下で呼ぶ: 適用の途中の、新旧の混ざった状態を保存しない。
// 標準の実装は plugin/KitPreset.h の ApvtsSoundPort (examples/BasicSynth が使う)。
//
// 由来: SONOVEIL Source/Plugin/StateIO.{h,cpp} の形式と方針 (docs/REUSE_LOG.md)。
#pragma once

#include <cheebow/audio/StateValidation.h>

#include <juce_audio_processors/juce_audio_processors.h>

#include <functional>

namespace cheebow::audio::plugin
{
// ある時点の状態: 版、(ID, 実値) の列、製品が決める追加データ (JSON のオブジェクト。なければ void)。
struct StateSnapshot
{
    int stateVersion = 0;
    std::vector<state::Entry> entries;
    juce::var extra; // JSON のオブジェクトか、なし (void)。それ以外は保存・適用とも拒否される
};

struct StateFormat
{
    juce::String rootTag;      // 例 "MYSYNTH_STATE"。公開したら変えない。プリセットの product にも使う
    int currentVersion = 1;
    // 読める最も古い版。これより古い状態は、移行を呼ばずに拒否する。製品は、移行を書いた版だけをここに含める
    // (例: 版 1 と 2 からの移行があり、今が 3 なら 1。版 1 の移行をやめたら 2 に上げる)。
    int oldestSupportedVersion = 1;
    std::span<const ParameterDescriptor> parameters; // APVTS と同じ表
    juce::String productName;  // エラーの文面用
    // currentVersion より古い状態を今の形へ書き換える (ID の改名、値の換算など)。検証の前に呼ばれる。
    // 元の版は snapshot.stateVersion で分かる。どの旧版からも 1 回で今の形にする。
    // 読めない場合はエラーの文面を返す (空 = 成功)。未設定なら、古い版もそのまま検証する。
    std::function<juce::String (StateSnapshot&)> migrate;
};

// ---- 塊 <-> スナップショット (構造と型だけを見る。意味の検証は applyState) ----
juce::MemoryBlock encodeState (const StateFormat& format, const StateSnapshot& snapshot);

struct DecodeResult
{
    bool ok = false;
    juce::String error;
    StateSnapshot snapshot;
};
DecodeResult decodeState (const StateFormat& format, const void* data, int sizeInBytes);

// ---- APVTS <-> スナップショット ----
StateSnapshot captureState (const StateFormat& format, const juce::AudioProcessorValueTreeState& apvts, juce::var extra = {});

struct ApplyResult
{
    bool ok = false;
    juce::String error;        // ok でないとき。パラメーターは変わっていない
    juce::StringArray warnings;
    juce::var extra;           // ok のとき、スナップショットの追加データ
};
// 移行 -> 検証 -> 適用。検証を通ったときだけ、全パラメーターをホストへ通知しながら設定する (ジェスチャーは出さない)。
// ApplyScope の中で呼ぶこと (上の「ホストへの通知とロック」)。
ApplyResult applyState (const StateFormat& format, juce::AudioProcessorValueTreeState& apvts, StateSnapshot snapshot);

// ---- getStateInformation / setStateInformation からそのまま呼べる形 ----
void saveState (const StateFormat& format, const juce::AudioProcessorValueTreeState& apvts, juce::MemoryBlock& destination, juce::var extra = {});
ApplyResult loadState (const StateFormat& format, juce::AudioProcessorValueTreeState& apvts, const void* data, int sizeInBytes);
} // namespace cheebow::audio::plugin
