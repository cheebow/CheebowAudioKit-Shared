// SPDX-License-Identifier: AGPL-3.0-or-later
// 短い MIDI チャンネルメッセージを、生のバイトから読む (QUALITY_LESSONS Q07)。
// 由来: FXtend src/engine/FxEngine.h の isNoteOn / isNoteOff ほか (docs/REUSE_LOG.md)。
//
// juce::MidiMessage を作らずに読むため。MidiMessage は長いメッセージ (SysEx など) でヒープを確保するので、
// オーディオスレッドで作らない。JUCE の MidiBuffer から使うときは plugin/MidiInput.h。
//
// 受け付けるのは、チャンネルメッセージ (ステータス 0x80〜0xEF) で、バイト数が種類に合うものだけ:
//   0x80 Note Off、0x90 Note On、0xA0 ポリフォニックプレッシャー、0xB0 コントロールチェンジ、0xE0 ピッチベンド = 3 バイト
//   0xC0 プログラムチェンジ、0xD0 チャンネルプレッシャー = 2 バイト
// データバイトは 0〜127 (最上位ビットが 0)。それ以外 (SysEx、システムメッセージ、長さの違うもの、
// 壊れたもの) は読まない。ランニングステータスは扱わない (MidiBuffer の中のメッセージはステータスを持つ)。
// 意味 (Note On の velocity 0 は Note Off、など) は juce::MidiMessage の is…() と同じにする。
// RT 安全: 確保しない、待たない。
#pragma once

#include <cstdint>

namespace cheebow::audio::midi
{
struct ShortMessage
{
    std::uint8_t status = 0; // 0x80〜0xEF
    std::uint8_t data1 = 0;  // 0〜127
    std::uint8_t data2 = 0;  // 0〜127 (2 バイトのメッセージでは 0)

    int type() const noexcept    { return status & 0xf0; }
    int channel() const noexcept { return (status & 0x0f) + 1; } // 1〜16 (juce::MidiMessage::getChannel と同じ)

    bool isNoteOn() const noexcept  { return type() == 0x90 && data2 > 0; }                        // velocity 0 は含めない
    bool isNoteOff() const noexcept { return type() == 0x80 || (type() == 0x90 && data2 == 0); }   // velocity 0 の Note On を含める
    int noteNumber() const noexcept { return data1; }                                              // Note On / Off、ポリフォニックプレッシャー
    float velocity() const noexcept { return static_cast<float> (data2) / 127.0f; }                // juce::MidiMessage::getFloatVelocity と同じ

    bool isController() const noexcept        { return type() == 0xb0; }
    int controllerNumber() const noexcept     { return data1; }
    int controllerValue() const noexcept      { return data2; }
    bool isAllSoundOff() const noexcept       { return isController() && data1 == 120; }
    bool isAllNotesOff() const noexcept       { return isController() && data1 == 123; }

    bool isPitchWheel() const noexcept        { return type() == 0xe0; }
    int pitchWheelValue() const noexcept      { return data1 | (data2 << 7); } // 0〜16383、中央 8192
    bool isChannelPressure() const noexcept   { return type() == 0xd0; }
    bool isAftertouch() const noexcept        { return type() == 0xa0; }
    bool isProgramChange() const noexcept     { return type() == 0xc0; }
};

/** 種類の決まったバイト数のチャンネルメッセージなら、out に入れて true。それ以外は false (out は変えない)。 */
bool readShortMessage (const std::uint8_t* data, int numBytes, ShortMessage& out) noexcept;
} // namespace cheebow::audio::midi
