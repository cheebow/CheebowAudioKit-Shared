// SPDX-License-Identifier: AGPL-3.0-or-later
// 由来: POLYBRISK・FMLUME・SONOVEIL の HostNotifier の共通の骨組み (docs/REUSE_LOG.md)。
#include <cheebow/audio/plugin/HostNotifier.h>

namespace cheebow::audio::plugin
{
namespace
{
// このスレッドでいま貯めているもの (外側は、どの中継のものでも previous でたどる)
thread_local HostNotifierBase::Deferral* activeDeferral = nullptr;
} // namespace

HostNotifierBase::HostNotifierBase (Collect collectIn, Nesting nestingIn) noexcept
    : collect (collectIn), nesting (nestingIn)
{
}

void HostNotifierBase::add (juce::AudioProcessorListener* listener)
{
    const juce::ScopedLock sl (listenerLock);
    listeners.addIfNotAlreadyThere (listener);
}

void HostNotifierBase::remove (juce::AudioProcessorListener* listener)
{
    const juce::ScopedLock sl (listenerLock);
    listeners.removeFirstMatchingValue (listener);
}

juce::AudioProcessorListener* HostNotifierBase::listenerAt (int index) const
{
    const juce::ScopedLock sl (listenerLock);
    return listeners[index];
}

int HostNotifierBase::numListeners() const
{
    const juce::ScopedLock sl (listenerLock);
    return listeners.size();
}

HostNotifierBase::Deferral* HostNotifierBase::collecting() const noexcept
{
    for (auto* d = activeDeferral; d != nullptr; d = d->previous)
        if (d->owner == this)
            return d;

    return nullptr;
}

// JUCE と同じ順 (後ろから)。通知の中で一覧が変わってもよいように、1 つずつ取り出す
void HostNotifierBase::deliver (const Call& call)
{
    for (int i = numListeners(); --i >= 0;)
    {
        if (auto* l = listenerAt (i))
        {
            switch (call.kind)
            {
                case Kind::changed:          l->audioProcessorParameterChanged (call.processor, call.index, call.value); break;
                case Kind::gestureBegin:     l->audioProcessorParameterChangeGestureBegin (call.processor, call.index); break;
                case Kind::gestureEnd:       l->audioProcessorParameterChangeGestureEnd (call.processor, call.index); break;
                case Kind::processorChanged: l->audioProcessorChanged (call.processor, call.details); break;
            }
        }
    }
}

void HostNotifierBase::pass (Call call)
{
    const bool collects = call.kind == Kind::changed
                          || (call.kind == Kind::processorChanged ? collect.processorChanged : collect.gestures);

    if (collects)
    {
        if (auto* d = collecting())
        {
            collected (call);
            d->pending.push_back (call);
            return;
        }
    }

    deliver (call);
}

void HostNotifierBase::audioProcessorParameterChanged (juce::AudioProcessor* processor, int parameterIndex, float newValue)
{
    pass ({ processor, parameterIndex, newValue, Kind::changed, {}, 0 });
}

void HostNotifierBase::audioProcessorParameterChangeGestureBegin (juce::AudioProcessor* processor, int parameterIndex)
{
    pass ({ processor, parameterIndex, 0.0f, Kind::gestureBegin, {}, 0 });
}

void HostNotifierBase::audioProcessorParameterChangeGestureEnd (juce::AudioProcessor* processor, int parameterIndex)
{
    pass ({ processor, parameterIndex, 0.0f, Kind::gestureEnd, {}, 0 });
}

void HostNotifierBase::audioProcessorChanged (juce::AudioProcessor* processor, const ChangeDetails& details)
{
    pass ({ processor, 0, 0.0f, Kind::processorChanged, details, 0 });
}

void HostNotifierBase::markScopes (std::uint64_t mark) noexcept
{
    for (auto* d = activeDeferral; d != nullptr; d = d->previous)
        if (d->owner == this)
            d->setMark (mark);
}

void HostNotifierBase::collected (Call&) noexcept {}

HostNotifierBase::Deferral::Deferral (HostNotifierBase& ownerIn) : Deferral (&ownerIn) {}

HostNotifierBase::Deferral::Deferral (HostNotifierBase* ownerIn) : owner (ownerIn)
{
    if (owner == nullptr)
        return;

    outer = owner->collecting();
    previous = activeDeferral;
    activeDeferral = this;
}

HostNotifierBase::Deferral::~Deferral()
{
    if (owner == nullptr)
        return;

    // 先に「貯める」のをやめる: ここから先の通知 (ホストが通知の中で呼び返したものを含む) は、その場で渡るか、外側が貯める
    jassert (activeDeferral == this); // 作ったスレッドで、作った逆の順に壊す
    activeDeferral = previous;

    if (outer != nullptr && owner->nesting == Nesting::outermostDelivers)
    {
        // 同じ中継の外側がある (状態のロックが再帰的で、まだ持たれているかもしれない): 全部を引き継ぐ。ここでは渡さない
        outer->pending.insert (outer->pending.end(), pending.begin(), pending.end());

        if (hasMark)
            outer->setMark (mark);

        return;
    }

    owner->flush (pending, hasMark, mark);
}

void HostNotifier::flush (const std::vector<Call>& calls, bool, std::uint64_t)
{
    for (auto call : calls)
    {
        // 貯めた後で別の音色が適用された: 古い値ではなく、今の値を渡す。ジェスチャーと audioProcessorChanged は値を持たない
        if (call.kind == Kind::changed && appliedSerial.load() != call.mark)
        {
            const auto& parameters = call.processor->getParameters();

            if (juce::isPositiveAndBelow (call.index, parameters.size()))
                call.value = parameters[call.index]->getValue();
        }

        deliver (call);
    }
}
} // namespace cheebow::audio::plugin
