// SPDX-License-Identifier: AGPL-3.0-or-later
// 由来: SONOVEIL Source/UI/Common/Widgets.cpp (元は FMLUME Source/UI/Common/Widgets.cpp) (docs/REUSE_LOG.md)。
// 変更: 操作を Interaction の設定に。色をテーマから読む。名前は Label でなく直接描く (テーマの差し替えに追従)。
// SONOVEIL 固有の変調 (ModulationHost、ドロップ、リング) とレジストリへの依存は持ち込まない。
// 段階 6D: 数値の解析を製品が渡せる (ValueParser)。字はテーマの書体。右クリックのメニューは部品のテーマで出す。
// 段階 6E-2: 入力をそのまま解釈する ValueSlider::parseTypedText (FMLUME の規則: 単位を含めた全体を製品が検査する)。
// 段階 6E-3: メニューを出さないときの右クリックを、ふつうのクリックとして渡せる (Interaction::rightClickDrags。POLYBRISK)。
// 無効なスライダーでは、ダブルクリック・Alt クリック・右クリックのメニューも何もしない (juce::Slider と同じ。以前は既定値へ戻した)。
#include "cheebow/audio/ui/Widgets.h"
#include "cheebow/audio/ui/Popups.h"

#include <cmath>

#include <cheebow/audio/ValueText.h>

namespace cheebow::audio::ui
{
namespace
{
void drawCaption (juce::Graphics& g, const juce::Component& c, const juce::String& text, juce::Rectangle<int> area, float size, bool bold,
                  juce::Justification justification)
{
    const auto& theme = themeOf (c);
    g.setColour (c.isEnabled() ? theme.textSecondary : theme.textSecondary.withAlpha (0.5f));
    g.setFont (theme.font (size, bold));
    g.drawFittedText (text, area, justification, 1, 0.7f);
}

bool isSymmetricAroundZero (const juce::RangedAudioParameter& p)
{
    const auto& range = p.getNormalisableRange();
    return range.start < 0.0f && range.end > 0.0f && std::abs (range.start + range.end) < 1.0e-6f * (range.end - range.start);
}

} // namespace

std::optional<float> parseWithKitRules (const juce::String& text, const juce::RangedAudioParameter& param)
{
    const auto& range = param.getNormalisableRange();
    // 下限を "-inf" と表示するパラメーターだけが、"-inf" の入力を受け付ける (表示と入力を一致させる)
    const bool silentAtMinimum = param.getText (0.0f, 32).containsIgnoreCase ("inf");
    return parseValueText (text.toStdString(), param.getLabel().toStdString(), range.start, range.end, silentAtMinimum);
}

void bindParameterText (ValueSlider& slider, juce::RangedAudioParameter& param, ValueParser parser)
{
    auto* p = &param;
    auto* s = &slider;
    if (parser == nullptr) parser = parseWithKitRules;

    slider.textFromValueFunction = [p] (double v) { return p->getText (p->convertTo0to1 (static_cast<float> (v)), 16); };
    slider.valueFromTextFunction = [s, p, parse = std::move (parser)] (const juce::String& t) {
        const auto parsed = parse (t, *p);
        if (! parsed.has_value() || ! std::isfinite (*parsed)) return s->getValue(); // 受け付けない入力: 今の値のまま
        const auto& range = p->getNormalisableRange();
        return static_cast<double> (juce::jlimit (range.start, range.end, *parsed));
    };
    slider.updateText();
    slider.onReset = [p] { setParameterAsGesture (*p, p->getDefaultValue()); };
    slider.setTitle (p->getName (64)); // アクセシビリティの名前
    if (isSymmetricAroundZero (param)) setBipolar (slider);
}

// --------------------------------------------------------------------------------- ValueSlider
ValueSlider::ValueSlider()
{
    setWantsKeyboardFocus (false); // キーはホストのもの
}

// juce::Slider は数値の欄の色を、作った時点の LookAndFeel から写す。親に付いた LookAndFeel があとから効く場合
// (部品を作ってから親へ足す、普通の順序) に、欄を作り直して色を合わせる。
void ValueSlider::parentHierarchyChanged()
{
    juce::Slider::parentHierarchyChanged();
    if (auto* current = &getLookAndFeel(); current != seenLookAndFeel)
    {
        seenLookAndFeel = current;
        lookAndFeelChanged();
    }
}

double ValueSlider::getValueFromText (const juce::String& text)
{
    if (parseTypedText == nullptr) return juce::Slider::getValueFromText (text);
    const auto typed = parseTypedText (text);
    if (! typed.has_value() || ! std::isfinite (*typed)) return getValue(); // 受け付けない入力: 今の値のまま
    return *typed;
}

const Interaction& ValueSlider::interaction() const
{
    return interactionOverride.has_value() ? *interactionOverride : interactionOf (*this);
}

void ValueSlider::mouseDown (const juce::MouseEvent& e)
{
    const auto& rules = interaction();
    swallowed = false;
    // 無効なスライダーは何もしない (メニューも既定値もなし。juce::Slider も、無効なら押下を無視する。段階 6E-3)
    if (! isEnabled())
    {
        juce::Slider::mouseDown (e);
        return;
    }
    if (e.mods.isPopupMenu() && onContextMenu != nullptr && onContextMenu (e))
    {
        swallowed = true;
        return;
    }
    if (e.mods.isPopupMenu() && (rules.contextMenu || ! rules.rightClickDrags))
    {
        swallowed = true;
        if (! rules.contextMenu) return;
        juce::PopupMenu menu;
        menu.addItem (1, "Reset to default", onReset != nullptr);
        menu.addItem (2, "Type a value...");
        showMenu (std::move (menu), *this, [this] (int result) { // showMenu は、この部品が壊れていたら呼ばない
            if (result == 1 && onReset) onReset();
            else if (result == 2) showTextBox();
        }, juce::PopupMenu::Options().withTargetComponent (this));
        return;
    }
    if (rules.altClickResets && e.mods.isAltDown())
    {
        swallowed = true;
        if (onReset) onReset();
        return;
    }
    setMouseDragSensitivity (e.mods.isShiftDown() ? rules.fineDragPixels : rules.dragPixels);
    juce::Slider::mouseDown (e);
}

void ValueSlider::mouseDrag (const juce::MouseEvent& e)
{
    if (! swallowed) juce::Slider::mouseDrag (e);
}

void ValueSlider::mouseUp (const juce::MouseEvent& e)
{
    if (! swallowed) juce::Slider::mouseUp (e);
    swallowed = false;
}

void ValueSlider::mouseDoubleClick (const juce::MouseEvent&)
{
    if (! isEnabled()) return; // juce::Slider と同じく、無効なら何もしない (段階 6E-3)
    if (onDoubleClick)
    {
        onDoubleClick();
        return;
    }
    switch (interaction().doubleClick)
    {
        case Interaction::DoubleClick::typeValue: showTextBox(); break;
        case Interaction::DoubleClick::resetToDefault: if (onReset) onReset(); break;
        case Interaction::DoubleClick::none: break;
    }
}

// --------------------------------------------------------------------------------- Knob
Knob::Knob (const juce::String& text) : captionText (text)
{
    slider.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
    slider.setTextBoxStyle (juce::Slider::TextBoxBelow, false, 70, 16);
    slider.setDoubleClickReturnValue (false, 0.0); // ダブルクリックは ValueSlider が扱う
    slider.setTitle (text);
    addAndMakeVisible (slider);
    setInterceptsMouseClicks (false, true);
}

void Knob::setCaption (const juce::String& text)
{
    if (text == captionText) return;
    captionText = text;
    repaint();
}

void Knob::paint (juce::Graphics& g)
{
    // 字の範囲は、元の juce::Label の内側の余白 (左右 5、上下 1) を引いたもの: 長い名前の縮み方を元の製品と同じにする
    drawCaption (g, *this, captionText, getLocalBounds().removeFromTop (large ? 20 : 15).reduced (5, 1), large ? 15.0f : 12.0f, large,
                 juce::Justification::centred);
}

void Knob::resized()
{
    auto r = getLocalBounds();
    r.removeFromTop (large ? 20 : 15);
    slider.setTextBoxStyle (juce::Slider::TextBoxBelow, false, juce::jmin (r.getWidth(), 92), large ? 20 : 16);
    slider.setBounds (r);
}

// --------------------------------------------------------------------------------- ParamKnob
ParamKnob::ParamKnob (juce::AudioProcessorValueTreeState& apvts, const juce::String& paramId, const juce::String& text, ValueParser parser) : Knob (text)
{
    param = apvts.getParameter (paramId);
    jassert (param != nullptr);
    if (param == nullptr) return;
    attachment = std::make_unique<juce::SliderParameterAttachment> (*param, slider);
    bindParameterText (slider, *param, std::move (parser));
    slider.setTooltip (param->getName (64));
}

// --------------------------------------------------------------------------------- ParamSlider
ParamSlider::ParamSlider (juce::AudioProcessorValueTreeState& apvts, const juce::String& paramId, const juce::String& text, ValueParser parser)
    : captionText (text)
{
    slider.setSliderStyle (juce::Slider::LinearHorizontal);
    slider.setTextBoxStyle (juce::Slider::TextBoxRight, false, 70, 18);
    slider.setDoubleClickReturnValue (false, 0.0);
    addAndMakeVisible (slider);
    setInterceptsMouseClicks (false, true);
    param = apvts.getParameter (paramId);
    jassert (param != nullptr);
    if (param == nullptr) return;
    attachment = std::make_unique<juce::SliderParameterAttachment> (*param, slider);
    bindParameterText (slider, *param, std::move (parser));
    slider.setTooltip (param->getName (64));
}

void ParamSlider::paint (juce::Graphics& g)
{
    drawCaption (g, *this, captionText, getLocalBounds().removeFromTop (15), 12.0f, false, juce::Justification::centredLeft);
}

void ParamSlider::resized()
{
    auto r = getLocalBounds();
    r.removeFromTop (15);
    slider.setBounds (r.withSizeKeepingCentre (r.getWidth(), juce::jmin (24, r.getHeight())));
}

// --------------------------------------------------------------------------------- ParamChoice
ParamChoice::ParamChoice (juce::AudioProcessorValueTreeState& apvts, const juce::String& paramId, const juce::String& text) : captionText (text)
{
    auto* param = apvts.getParameter (paramId);
    jassert (param != nullptr);
    if (auto* choice = dynamic_cast<juce::AudioParameterChoice*> (param)) combo.addItemList (choice->choices, 1);
    combo.setWantsKeyboardFocus (false);
    combo.setTooltip (param != nullptr ? param->getName (64) : paramId);
    combo.setTitle (param != nullptr ? param->getName (64) : text);
    addAndMakeVisible (combo);
    setInterceptsMouseClicks (false, true);
    if (param != nullptr) attachment = std::make_unique<juce::ComboBoxParameterAttachment> (*param, combo);
}

void ParamChoice::paint (juce::Graphics& g)
{
    drawCaption (g, *this, captionText, getLocalBounds().removeFromTop (15), 12.0f, false, juce::Justification::centred);
}

void ParamChoice::resized()
{
    auto r = getLocalBounds();
    r.removeFromTop (15);
    combo.setBounds (r.withSizeKeepingCentre (r.getWidth(), juce::jmin (26, r.getHeight())));
}

// --------------------------------------------------------------------------------- ParamToggle
ParamToggle::ParamToggle (juce::AudioProcessorValueTreeState& apvts, const juce::String& paramId, const juce::String& text) : juce::ToggleButton (text)
{
    setWantsKeyboardFocus (false);
    auto* param = apvts.getParameter (paramId);
    jassert (param != nullptr);
    if (param == nullptr) return;
    attachment = std::make_unique<juce::ButtonParameterAttachment> (*param, *this);
    setTooltip (param->getName (64));
}

std::unique_ptr<juce::Component> makeControl (juce::AudioProcessorValueTreeState& apvts, const juce::String& paramId, const juce::String& caption,
                                              ValueParser parser)
{
    auto* param = apvts.getParameter (paramId);
    jassert (param != nullptr);
    if (dynamic_cast<juce::AudioParameterChoice*> (param) != nullptr) return std::make_unique<ParamChoice> (apvts, paramId, caption);
    if (dynamic_cast<juce::AudioParameterBool*> (param) != nullptr) return std::make_unique<ParamToggle> (apvts, paramId, caption);
    return std::make_unique<ParamKnob> (apvts, paramId, caption, std::move (parser));
}

// --------------------------------------------------------------------------------- ValueReadout
ValueReadout::ValueReadout (const juce::String& caption, const juce::String& value) : captionText (caption), valueText (value)
{
    setInterceptsMouseClicks (false, false);
}

void ValueReadout::setValueText (const juce::String& text)
{
    if (text == valueText) return;
    valueText = text;
    repaint();
}

void ValueReadout::setCaption (const juce::String& text)
{
    if (text == captionText) return;
    captionText = text;
    repaint();
}

void ValueReadout::setTone (Tone t)
{
    if (t == tone) return;
    tone = t;
    repaint();
}

void ValueReadout::paint (juce::Graphics& g)
{
    const auto& theme = themeOf (*this);
    auto r = getLocalBounds();
    drawCaption (g, *this, captionText, r.removeFromTop (15), 12.0f, false, juce::Justification::centred);
    const auto colour = tone == Tone::good ? theme.good : tone == Tone::warn ? theme.warn : tone == Tone::bad ? theme.bad : theme.text;
    g.setColour (isEnabled() ? colour : colour.withAlpha (theme.disabledAlpha));
    g.setFont (theme.font (14.0f, true));
    g.drawFittedText (valueText, r, juce::Justification::centred, 1, 0.7f);
}

void styleLabel (juce::Label& label, float size, juce::Colour colour, juce::Justification justification)
{
    label.setFont (font (size));
    label.setColour (juce::Label::textColourId, colour);
    label.setJustificationType (justification);
    label.setInterceptsMouseClicks (false, false);
}

void layoutRow (juce::Rectangle<int> row, const std::vector<juce::Component*>& items, int maxWidth, int pad)
{
    if (items.empty()) return;
    const int count = static_cast<int> (items.size());
    const int cellW = row.getWidth() / count;
    for (int i = 0; i < count; ++i)
    {
        const auto cell = row.withX (row.getX() + i * cellW).withWidth (cellW);
        items[static_cast<std::size_t> (i)]->setBounds (cell.withSizeKeepingCentre (juce::jmin (maxWidth, cellW - pad), cell.getHeight()));
    }
}
} // namespace cheebow::audio::ui
