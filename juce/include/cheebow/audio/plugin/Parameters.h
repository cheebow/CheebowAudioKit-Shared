// SPDX-License-Identifier: AGPL-3.0-or-later
// 記述子の表から APVTS のレイアウトを作る。ID・登録順・範囲・既定値・versionHint は表のとおりになる。
// 表 (と、それが指す文字列) は APVTS より長く生きていること。
//
// 由来: SONOVEIL Source/PluginProcessor.cpp (createParameterLayout、formatValue、parseValue) (docs/REUSE_LOG.md)。
#pragma once

#include <cheebow/audio/ParameterDescriptor.h>
#include <cheebow/audio/ValueText.h>

#include <juce_audio_processors/juce_audio_processors.h>

namespace cheebow::audio::plugin
{
juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout (std::span<const ParameterDescriptor> table);

juce::NormalisableRange<float> rangeFor (const ParameterDescriptor& d);

// 値の表示 (単位つき)。"-inf dB" は、下限が無音のパラメーター (silentAtMinimum) の下限だけ。
juce::String formatValue (const ParameterDescriptor& d, float value);
// 入力した文字列の解釈 ("2.4 kHz"、"300 ms"、"-6 dB")。規則は cheebow/audio/ValueText.h。
// 文字列の全体が「数値 + このパラメーターの単位」でなければ nullopt (呼び出し側は今の値を保つ)。
std::optional<float> parseValue (const ParameterDescriptor& d, const juce::String& text);
// createParameterLayout が作る continuous のパラメーターは CheckedFloatParameter (cheebow/audio/plugin/CheckedParameter.h):
// ホストから受け付けない文字列を渡されると、今の正規化値をそのまま返す (値を動かさない)。

// 表の順に、APVTS の生の値 (実値の atomic) を集める。オーディオスレッドが添字で読むための準備 (初期化時に呼ぶ)。
std::vector<std::atomic<float>*> rawValues (juce::AudioProcessorValueTreeState& apvts, std::span<const ParameterDescriptor> table);
} // namespace cheebow::audio::plugin
