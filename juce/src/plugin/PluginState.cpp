// SPDX-License-Identifier: AGPL-3.0-or-later
// 由来: SONOVEIL Source/Plugin/StateIO.cpp の形式と方針 (docs/REUSE_LOG.md)。
#include "cheebow/audio/plugin/PluginState.h"

#include <cheebow/audio/JsonSafety.h>
#include <cheebow/audio/NumberText.h>

#include <string_view>

namespace cheebow::audio::plugin
{
namespace
{
juce::String str (std::string_view s) { return juce::String::fromUTF8 (s.data(), static_cast<int> (s.size())); }

// ロケールに依存せず、文字列の全体が数値であることを要求する (cheebow/audio/NumberText.h)
bool readNumber (const juce::String& text, double& out)
{
    const auto parsed = parseNumber (text.toStdString());
    if (! parsed.has_value()) return false;
    out = *parsed;
    return true;
}

int countChildren (const juce::XmlElement& parent, const char* tag)
{
    int n = 0;
    for (const auto* child : parent.getChildWithTagNameIterator (tag))
    {
        juce::ignoreUnused (child);
        ++n;
    }
    return n;
}
} // namespace

juce::MemoryBlock encodeState (const StateFormat& format, const StateSnapshot& snapshot)
{
    juce::XmlElement root (format.rootTag);
    root.setAttribute ("stateVersion", snapshot.stateVersion);
    auto* params = root.createNewChildElement ("PARAMS");
    for (const auto& e : snapshot.entries)
    {
        auto* p = params->createNewChildElement ("PARAM");
        p->setAttribute ("id", juce::String::fromUTF8 (e.id.c_str()));
        p->setAttribute ("value", juce::String (formatNumber (e.value))); // 往復できる桁数。小さな値は指数表記
    }
    jassert (snapshot.extra.isVoid() || snapshot.extra.getDynamicObject() != nullptr); // extra はオブジェクトか、なし
    if (snapshot.extra.getDynamicObject() != nullptr)
        root.createNewChildElement ("EXTRA")->addTextElement (juce::JSON::toString (snapshot.extra, true));

    juce::MemoryBlock block;
    juce::AudioProcessor::copyXmlToBinary (root, block);
    return block;
}

DecodeResult decodeState (const StateFormat& format, const void* data, int sizeInBytes)
{
    DecodeResult r;
    if (data == nullptr || sizeInBytes <= 0)
    {
        r.error = "empty state";
        return r;
    }
    const auto xml = juce::AudioProcessor::getXmlFromBinary (data, sizeInBytes);
    if (xml == nullptr)
    {
        r.error = "state is not readable (not the expected format)";
        return r;
    }
    if (! xml->hasTagName (format.rootTag))
    {
        r.error = "state belongs to something else (<" + xml->getTagName() + ">, expected <" + format.rootTag + ">)";
        return r;
    }
    if (! xml->hasAttribute ("stateVersion"))
    {
        r.error = "state has no stateVersion";
        return r;
    }
    double version = 0.0;
    if (! readNumber (xml->getStringAttribute ("stateVersion"), version) || ! std::isfinite (version)
        || ! juce::exactlyEqual (version, std::floor (version)) || std::abs (version) > 1.0e6)
    {
        r.error = "state has an invalid stateVersion";
        return r;
    }
    r.snapshot.stateVersion = static_cast<int> (version);

    // 保存側は PARAMS を必ず 1 つ書く。ない・複数ある状態は、壊れているか別物なので、既定値へ戻さずに拒否する
    // (PARAMS の中で個別の ID が欠けているのは別の話で、そのパラメーターだけ既定値になる)。
    const int paramsCount = countChildren (*xml, "PARAMS");
    if (paramsCount != 1)
    {
        r.error = paramsCount == 0 ? "state has no PARAMS element" : "state has more than one PARAMS element";
        return r;
    }
    // PARAMS の直下は PARAM だけ。別の名前の要素 (綴り違いを含む) や文字があれば、壊れた状態として全体を拒否する
    // (読み飛ばすと、そのパラメーターが黙って既定値になる)。
    for (const auto* p : xml->getChildByName ("PARAMS")->getChildIterator())
    {
        if (p->isTextElement())
        {
            if (p->getText().trim().isEmpty()) continue; // 整形の空白
            r.error = "unexpected text inside PARAMS";
            return r;
        }
        if (p->getTagName() != "PARAM") // 大文字小文字も区別する (juce::XmlElement::hasTagName は区別しない)
        {
            r.error = "unexpected element <" + p->getTagName() + "> inside PARAMS";
            return r;
        }
        if (r.snapshot.entries.size() >= state::maxEntries)
        {
            r.error = "too many parameter entries";
            return r;
        }
        state::Entry e;
        e.id = p->getStringAttribute ("id").toStdString();
        if (e.id.empty())
        {
            r.error = "a parameter entry has no id";
            return r;
        }
        if (! p->hasAttribute ("value") || ! readNumber (p->getStringAttribute ("value"), e.value))
        {
            r.error = "value of " + juce::String::fromUTF8 (e.id.c_str()) + " is not a number";
            return r;
        }
        r.snapshot.entries.push_back (std::move (e));
    }

    // EXTRA は省略可、最大 1 つ、中身は JSON のオブジェクト (プリセットの extra と同じ約束)
    const int extraCount = countChildren (*xml, "EXTRA");
    if (extraCount > 1)
    {
        r.error = "state has more than one EXTRA element";
        return r;
    }
    if (const auto* extra = xml->getChildByName ("EXTRA"))
    {
        const auto extraText = extra->getAllSubText();
        // 長さは保持しているバイトで数える (KitPreset.cpp の parseRoot の注を参照)
        if (jsonHasUnsafeNumber (std::string_view (extraText.toRawUTF8())))
        {
            r.error = "extra data has a number that is too long to read safely";
            return r;
        }
        if (juce::JSON::parse (extraText, r.snapshot.extra).failed())
        {
            r.error = "extra data is not valid JSON";
            return r;
        }
        if (r.snapshot.extra.getDynamicObject() == nullptr)
        {
            r.error = "extra data is not a JSON object";
            return r;
        }
    }
    r.ok = true;
    return r;
}

StateSnapshot captureState (const StateFormat& format, const juce::AudioProcessorValueTreeState& apvts, juce::var extra)
{
    StateSnapshot s;
    s.stateVersion = format.currentVersion;
    s.entries.reserve (format.parameters.size());
    for (const auto& d : format.parameters)
        if (const auto* raw = apvts.getRawParameterValue (str (d.id)))
            s.entries.push_back ({ std::string (d.id), static_cast<double> (raw->load()) });
    s.extra = std::move (extra);
    return s;
}

ApplyResult applyState (const StateFormat& format, juce::AudioProcessorValueTreeState& apvts, StateSnapshot snapshot)
{
    ApplyResult r;
    if (snapshot.stateVersion >= 1 && snapshot.stateVersion < format.oldestSupportedVersion)
    {
        r.error = "state is too old for this " + format.productName + " (stateVersion " + juce::String (snapshot.stateVersion)
                + ", this build reads " + juce::String (format.oldestSupportedVersion) + " and later)";
        return r;
    }
    if (! snapshot.extra.isVoid() && snapshot.extra.getDynamicObject() == nullptr)
    {
        r.error = "extra data is not a JSON object";
        return r;
    }
    if (snapshot.stateVersion >= 1 && snapshot.stateVersion < format.currentVersion && format.migrate != nullptr)
    {
        if (const auto error = format.migrate (snapshot); error.isNotEmpty())
        {
            r.error = error;
            return r;
        }
        snapshot.stateVersion = format.currentVersion;
    }

    const auto checked = state::validate (format.parameters, snapshot.stateVersion, format.currentVersion, snapshot.entries,
                                          format.productName.toStdString());
    if (! checked.ok)
    {
        r.error = juce::String::fromUTF8 (checked.error.c_str());
        return r;
    }

    // ここまで来たら全部適用する。パラメーターが APVTS にない (表と食い違う) 場合は、適用の前に止める
    std::vector<juce::RangedAudioParameter*> targets;
    targets.reserve (format.parameters.size());
    for (const auto& d : format.parameters)
    {
        auto* p = apvts.getParameter (str (d.id));
        if (p == nullptr)
        {
            r.error = "parameter table does not match the plug-in: " + str (d.id);
            return r;
        }
        targets.push_back (p);
    }
    for (std::size_t i = 0; i < targets.size(); ++i)
        targets[i]->setValueNotifyingHost (targets[i]->convertTo0to1 (checked.values[i]));

    for (const auto& w : checked.warnings) r.warnings.add (juce::String::fromUTF8 (w.c_str()));
    r.extra = snapshot.extra;
    r.ok = true;
    return r;
}

void saveState (const StateFormat& format, const juce::AudioProcessorValueTreeState& apvts, juce::MemoryBlock& destination, juce::var extra)
{
    destination = encodeState (format, captureState (format, apvts, std::move (extra)));
}

ApplyResult loadState (const StateFormat& format, juce::AudioProcessorValueTreeState& apvts, const void* data, int sizeInBytes)
{
    auto decoded = decodeState (format, data, sizeInBytes);
    if (! decoded.ok)
    {
        ApplyResult r;
        r.error = decoded.error;
        return r;
    }
    return applyState (format, apvts, std::move (decoded.snapshot));
}
} // namespace cheebow::audio::plugin
