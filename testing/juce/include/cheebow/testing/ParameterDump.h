// SPDX-License-Identifier: AGPL-3.0-or-later
// AudioProcessor が公開するパラメーター定義を、登録順に 1 行ずつ書き出す。
// 互換性の基準 (docs/COMPATIBILITY.md): ID、登録順、範囲、既定値、skew、刻み、versionHint、選択肢。
// 出力を保存しておき、変更の前後で比べる。新規 (Kit 由来ではない)。
#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

namespace cheebow::audio::test
{
inline juce::String dumpParameters (const juce::AudioProcessor& processor)
{
    juce::String out;
    int index = 0;

    for (auto* p : processor.getParameters())
    {
        out << index++;

        if (auto* ranged = dynamic_cast<juce::RangedAudioParameter*> (p))
        {
            const auto& range = ranged->getNormalisableRange();
            out << "\tid=" << ranged->getParameterID()
                << "\tversionHint=" << ranged->getVersionHint()
                << "\tname=" << ranged->getName (128)
                << "\tmin=" << juce::String (range.start, 9)
                << "\tmax=" << juce::String (range.end, 9)
                << "\tinterval=" << juce::String (range.interval, 9)
                << "\tskew=" << juce::String (range.skew, 9)
                << "\tsymmetricSkew=" << (range.symmetricSkew ? 1 : 0)
                << "\tdefault=" << juce::String (ranged->convertFrom0to1 (ranged->getDefaultValue()), 9);
        }
        else
        {
            out << "\tid=(not ranged)\tname=" << p->getName (128)
                << "\tdefault01=" << juce::String (p->getDefaultValue(), 9);
        }

        out << "\tlabel=" << p->getLabel()
            << "\tsteps=" << p->getNumSteps()
            << "\tdiscrete=" << (p->isDiscrete() ? 1 : 0)
            << "\tboolean=" << (p->isBoolean() ? 1 : 0)
            << "\tautomatable=" << (p->isAutomatable() ? 1 : 0)
            << "\tmeta=" << (p->isMetaParameter() ? 1 : 0);

        if (auto* choice = dynamic_cast<juce::AudioParameterChoice*> (p))
            out << "\tchoices=" << choice->choices.joinIntoString ("|");

        out << "\n";
    }

    return out;
}
} // namespace cheebow::audio::test
