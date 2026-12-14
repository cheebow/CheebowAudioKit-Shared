// SPDX-License-Identifier: AGPL-3.0-or-later
// 由来: SONOVEIL Source/PluginProcessor.cpp (docs/REUSE_LOG.md)。
#include "cheebow/audio/plugin/Parameters.h"

#include "cheebow/audio/plugin/CheckedParameter.h"

namespace cheebow::audio::plugin
{
namespace
{
juce::String str (std::string_view s) { return juce::String::fromUTF8 (s.data(), static_cast<int> (s.size())); }
} // namespace

juce::NormalisableRange<float> rangeFor (const ParameterDescriptor& d)
{
    juce::NormalisableRange<float> range (d.minValue, d.maxValue, d.interval);
    if (d.isSkewed() && d.skewCentre > d.minValue && d.skewCentre < d.maxValue) range.setSkewForCentre (d.skewCentre);
    return range;
}

juce::String formatValue (const ParameterDescriptor& d, float v)
{
    const auto unit = str (d.unit);
    const bool integral = d.interval >= 1.0f;
    // "-0.0" にしない
    auto num = [] (float x, int decimals) { return juce::String (std::abs (x) < 0.5f * std::pow (10.0f, static_cast<float> (-decimals)) ? 0.0f : x, decimals); };
    if (unit == "%") return num (v, 1) + " %";
    // "-inf" は、下限が無音を意味するパラメーターの下限だけ (DSP が下限で出力を 0 にする場合に製品が指定する)
    if (unit == "dB") return d.silentAtMinimum && v <= d.minValue ? juce::String ("-inf dB") : num (v, 1) + " dB";
    if (unit == "Hz") return v >= 1000.0f ? num (v / 1000.0f, 2) + " kHz" : num (v, v < 10.0f ? 2 : 1) + " Hz";
    if (unit == "s") return v < 1.0f ? num (v * 1000.0f, v < 0.01f ? 1 : 0) + " ms" : num (v, 2) + " s";
    if (integral) return juce::String (juce::roundToInt (v)) + (unit.isNotEmpty() ? " " + unit : juce::String());
    if (unit == "ms" || unit == "ct" || unit == "st") return num (v, 1) + " " + unit;
    return num (v, 2) + (unit.isNotEmpty() ? " " + unit : juce::String());
}

std::optional<float> parseValue (const ParameterDescriptor& d, const juce::String& text)
{
    return parseValueText (d, text.toStdString());
}

juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout (std::span<const ParameterDescriptor> table)
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;
    for (const auto& entry : table)
    {
        const ParameterDescriptor d = entry; // 値で持つ (指している文字列は呼び出し側が生かす)
        const juce::ParameterID pid { str (d.id), d.versionHint };
        switch (d.kind)
        {
            case ParamKind::continuous:
            {
                // 受け付けない文字列では、今の正規化値をそのまま返して値を動かさない (CheckedParameter.h)。
                // ここで渡すのは、文字列 -> 実値の規則 (parseValue) だけ。
                layout.add (std::make_unique<CheckedFloatParameter> (
                    [d] (const juce::RangedAudioParameter&, const juce::String& t) { return parseValue (d, t); },
                    pid, str (d.name), rangeFor (d), d.defaultValue,
                    juce::AudioParameterFloatAttributes()
                        .withLabel (str (d.unit))
                        .withAutomatable (d.automatable)
                        .withStringFromValueFunction ([d] (float v, int) { return formatValue (d, v); })));
                break;
            }
            case ParamKind::toggle:
                layout.add (std::make_unique<juce::AudioParameterBool> (pid, str (d.name), d.defaultValue >= 0.5f,
                                                                        juce::AudioParameterBoolAttributes().withAutomatable (d.automatable)));
                break;
            case ParamKind::choice:
            {
                juce::StringArray items;
                for (auto c : d.choices) items.add (str (c));
                layout.add (std::make_unique<juce::AudioParameterChoice> (pid, str (d.name), items, juce::roundToInt (d.defaultValue),
                                                                          juce::AudioParameterChoiceAttributes().withAutomatable (d.automatable)));
                break;
            }
        }
    }
    return layout;
}

std::vector<std::atomic<float>*> rawValues (juce::AudioProcessorValueTreeState& apvts, std::span<const ParameterDescriptor> table)
{
    std::vector<std::atomic<float>*> values;
    values.reserve (table.size());
    for (const auto& d : table)
    {
        auto* raw = apvts.getRawParameterValue (str (d.id));
        jassert (raw != nullptr);
        values.push_back (raw);
    }
    return values;
}
} // namespace cheebow::audio::plugin
