// SPDX-License-Identifier: AGPL-3.0-or-later
// MidiBuffer の短いチャンネルメッセージだけを、juce::MidiMessage を作らずに順に渡す (QUALITY_LESSONS Q07)。
//
//   cheebow::audio::plugin::forEachShortMessage (midi, [&] (int samplePosition, const midi::ShortMessage& m)
//   {
//       if (m.isNoteOn()) noteOn (m.noteNumber(), m.velocity());
//       …
//   });
//
// - MidiBuffer の順 (サンプル位置の順、同じ位置では追加した順) のまま渡す。位置は MidiBuffer の値そのもの
//   (ブロックの範囲への丸めは呼ぶ側が決める)。
// - SysEx、システムメッセージ、種類に合わない長さのものは、読まずに飛ばす (core/MidiBytes.h)。
// - RT 安全: 確保しない、待たない (MidiBuffer の走査はバイト列を指すだけ)。fn も RT 安全であること。
// - JUCE のラッパーの中の確保 (VST3 の SysEx、AU の HandleSysEx) は、ここでは防げない (LEGACY-024)。
// 製品固有の処理 (ボイスの割り当て、1 ブロックのイベント数の上限、あふれたときの方針) は呼ぶ側に置く。
#pragma once

#include <cheebow/audio/MidiBytes.h>

#include <juce_audio_processors/juce_audio_processors.h>

#include <cstdint>

namespace cheebow::audio::plugin
{
template <typename Fn>
void forEachShortMessage (const juce::MidiBuffer& buffer, Fn&& fn)
{
    for (const auto metadata : buffer)
    {
        midi::ShortMessage message;

        if (midi::readShortMessage (metadata.data, metadata.numBytes, message))
            fn (metadata.samplePosition, message);
    }
}
} // namespace cheebow::audio::plugin
