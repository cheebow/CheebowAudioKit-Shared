// SPDX-License-Identifier: AGPL-3.0-or-later
// 由来: SONOVEIL Source/UI/Common/Header.cpp (元は FMLUME Source/UI/Common/Header.cpp) (docs/REUSE_LOG.md)。
// 変更: 製品名と色をテーマから読む。SIMPLE / ADVANCED の固定ボタンを「製品が足す部品の場所」に。
// 出力とプリセットを省略可能に。ロゴは製品が描く (既定は頭文字)。
// 段階 6D: プリセット名をアクセシブルなボタンに。メーターの目盛りと落ち方を MeterScale に。無効な OUT を薄く。字はテーマの書体。
// 段階 6E-1: 狭い幅ではロゴだけ (compactLogoOnly)、狭い幅のときの製品の部品の幅 (SONOVEIL のヘッダーの配置)。
// 段階 6E-2: ロゴと製品名の場所の固定の幅 (Options::logoAreaWidth)、製品名を製品が描く (drawWordmark)。FMLUME のヘッダーの配置。
#include "cheebow/audio/ui/Header.h"

#include <juce_audio_basics/juce_audio_basics.h>

namespace cheebow::audio::ui
{
void drawLogoTile (juce::Graphics& g, juce::Rectangle<float> area, const Theme& theme)
{
    const float size = juce::jmin (area.getWidth(), area.getHeight());
    const auto box = area.withSizeKeepingCentre (size, size);
    g.setGradientFill (juce::ColourGradient (theme.panelRaised.brighter (0.05f), box.getX(), box.getY(), theme.background, box.getRight(), box.getBottom(), false));
    g.fillRoundedRectangle (box, size * 0.22f);
}

Header::Header() : Header (Options()) {}

Header::Header (Options options) : opts (options)
{
    nameButton.setWantsKeyboardFocus (false); // キーはホストのもの
    nameButton.setMouseCursor (juce::MouseCursor::PointingHandCursor);
    nameButton.setTooltip ("Presets");
    nameButton.onClick = [this] { if (onNameClicked) onNameClicked(); };
    addChildComponent (nameButton);
    nameButton.setVisible (opts.showPresets);
    nameButton.setTitle ("Preset: " + presetName);
    logoButton_.setWantsKeyboardFocus (false);
    logoButton_.setMouseCursor (juce::MouseCursor::PointingHandCursor);
    logoButton_.onClick = [this] { if (onLogoClicked) onLogoClicked(); };
    addChildComponent (logoButton_);
    for (auto* b : { &prev, &next, &save })
    {
        b->setWantsKeyboardFocus (false);
        addChildComponent (b);
    }
    prev.setVisible (opts.showPresets);
    next.setVisible (opts.showPresets);
    save.setVisible (opts.showSave);
    prev.setTooltip ("Previous preset");
    next.setTooltip ("Next preset");
    save.setTooltip ("Save the current sound as a user preset");
    prev.onClick = [this] { if (onStep) onStep (-1); };
    next.onClick = [this] { if (onStep) onStep (1); };
    save.onClick = [this] { if (onSave) onSave(); };
}

void Header::setOnLogoClicked (std::function<void()> callback)
{
    onLogoClicked = std::move (callback);
    const auto name = themeOf (*this).productName;
    logoButton_.setTooltip ("About " + name);
    logoButton_.setTitle ("About " + name);
    logoButton_.setVisible (onLogoClicked != nullptr);
    resized();
}

void Header::lookAndFeelChanged()
{
    if (onLogoClicked != nullptr)
    {
        logoButton_.setTooltip ("About " + themeOf (*this).productName);
        logoButton_.setTitle ("About " + themeOf (*this).productName);
    }
    resized(); // 製品名の幅が変わる
    repaint();
}

void Header::parentHierarchyChanged()
{
    // 親に付いた LookAndFeel (製品名) が、ここで初めて見えることがある
    resized();
    repaint();
}

Header::~Header()
{
    // 製品の部品を外す (持ち主は製品)
    if (extra != nullptr) removeChildComponent (extra);
}

void Header::setPresetName (const juce::String& name)
{
    if (name == presetName) return;
    presetName = name;
    nameButton.setTitle ("Preset: " + presetName + (dirty ? " (modified)" : ""));
    repaint (nameArea);
}

void Header::setDirty (bool isDirty)
{
    if (isDirty == dirty) return;
    dirty = isDirty;
    nameButton.setTitle ("Preset: " + presetName + (dirty ? " (modified)" : ""));
    repaint (nameArea);
}

void Header::setPresetMenuOpen (bool open)
{
    if (open == menuOpen) return;
    menuOpen = open;
    repaint (nameArea);
}

void Header::setExtraComponent (juce::Component* component, int width, int compactWidth)
{
    if (extra != nullptr && extra != component) removeChildComponent (extra);
    extra = component;
    extraWidth = component != nullptr ? width : 0;
    extraCompactWidth = component != nullptr && compactWidth > 0 ? compactWidth : extraWidth;
    if (component != nullptr) addAndMakeVisible (component);
    resized();
}

void Header::attachOutput (juce::AudioProcessorValueTreeState& apvts, const juce::String& outputGainParamId, ValueParser parser)
{
    auto* p = apvts.getParameter (outputGainParamId);
    jassert (p != nullptr);
    if (p == nullptr) return;
    outAttachment.reset();
    out = std::make_unique<ValueSlider>();
    out->setSliderStyle (juce::Slider::LinearHorizontal);
    out->setTextBoxStyle (juce::Slider::TextBoxRight, false, 62, 20);
    out->setDoubleClickReturnValue (false, 0.0);
    outAttachment = std::make_unique<juce::SliderParameterAttachment> (*p, *out);
    bindParameterText (*out, *p, std::move (parser)); // 表示・入力の検査・既定値へ戻す操作は、ノブやスライダーと同じ結線
    out->setTooltip ("Output level. The line below shows the output meter.");
    addAndMakeVisible (*out);
    resized();
}

void Header::paint (juce::Graphics& g)
{
    const auto& tok = themeOf (*this);
    g.setColour (tok.panel);
    g.fillRect (getLocalBounds());
    g.setColour (tok.outline);
    g.fillRect (0, getHeight() - 1, getWidth(), 1);

    // ロゴ + 製品名 (アクセントのグラデーション)。About のボタンのときは、ポインターが乗ると下地を明るくする
    if (logoButton_.isVisible() && (logoButton_.isOver() || logoButton_.isDown()))
    {
        g.setColour (logoButton_.isDown() ? tok.panelRaised.brighter (0.06f) : tok.panelRaised);
        g.fillRoundedRectangle (logoButton_.getBounds().toFloat(), tok.controlRadius);
    }
    auto logo = logoArea;
    const auto mark = logo.removeFromLeft (logo.getHeight()).toFloat();
    if (drawLogo != nullptr)
    {
        drawLogo (g, mark, tok);
    }
    else
    {
        drawLogoTile (g, mark, tok);
        g.setGradientFill (juce::ColourGradient (tok.accentGradientStart, mark.getX(), mark.getY(), tok.accentPartner, mark.getRight(), mark.getBottom(), false));
        g.setFont (tok.font (mark.getHeight() * 0.6f, true));
        g.drawText (tok.productName.substring (0, 1).toUpperCase(), mark, juce::Justification::centred);
    }
    logo.removeFromLeft (8);
    // 製品名の場所があれば名前を描く。前は 60 px を超えるときだけで、resized が名前の幅に合わせて取った場所でも、短い名前
    // (約 52 px 以下) では名前が出なかった (2026-12-08、Kit D-099)。60 px を超える場所の扱いは前と同じ。
    const int nameWidth = juce::GlyphArrangement::getStringWidthInt (tok.font (23.0f, true), tok.productName);
    const bool showName = logo.getWidth() > 60 || (logo.getWidth() > 0 && logo.getWidth() >= nameWidth);
    if (showName && drawWordmark != nullptr)
    {
        drawWordmark (g, logo, tok, opts.devBuild);
    }
    else if (showName)
    {
        const auto wordFont = tok.font (23.0f, true);
        const auto wordWidth = static_cast<float> (juce::GlyphArrangement::getStringWidthInt (wordFont, tok.productName));
        const auto left = static_cast<float> (logo.getX());
        g.setGradientFill (juce::ColourGradient (tok.accentGradientStart, left, 0.0f, tok.accentPartner, left + wordWidth, 0.0f, false));
        g.setFont (wordFont);
        g.drawText (tok.productName, logo, juce::Justification::centredLeft);
        if (opts.devBuild)
        {
            const juce::Rectangle<float> tag (left + wordWidth + 8.0f, static_cast<float> (logo.getCentreY()) - 8.0f, 32.0f, 16.0f);
            g.setColour (tok.devTag);
            g.fillRoundedRectangle (tag, 4.0f);
            g.setColour (juce::Colours::white);
            g.setFont (tok.font (10.5f, true));
            g.drawText ("DEV", tag, juce::Justification::centred);
        }
    }

    if (opts.showPresets)
    {
        const bool over = nameButton.isOver() || nameButton.isDown();
        g.setColour (over || menuOpen ? tok.panelRaised : tok.panel.brighter (0.04f));
        g.fillRoundedRectangle (nameArea.toFloat(), tok.controlRadius);
        g.setColour (menuOpen ? tok.accent : tok.outline);
        g.drawRoundedRectangle (nameArea.toFloat().reduced (0.5f), tok.controlRadius, 1.0f);
        g.setColour (nameButton.isEnabled() ? tok.text : tok.textSecondary);
        g.setFont (tok.font (15.0f, true));
        g.drawText (presetName + (dirty ? " *" : ""), nameArea.reduced (26, 0), juce::Justification::centred, true);
        juce::Path chevron;
        const float cx = static_cast<float> (nameArea.getRight()) - 16.0f, cy = static_cast<float> (nameArea.getCentreY());
        chevron.startNewSubPath (cx - 4.5f, cy - 2.0f);
        chevron.lineTo (cx, cy + 2.5f);
        chevron.lineTo (cx + 4.5f, cy - 2.0f);
        g.setColour (tok.textSecondary);
        g.strokePath (chevron, juce::PathStrokeType (1.6f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    }

    if (out != nullptr)
    {
        const float alpha = out->isEnabled() ? 1.0f : tok.disabledAlpha; // 無効なら OUT の名前とメーターも薄く
        g.setColour (tok.textSecondary.withMultipliedAlpha (alpha));
        g.setFont (tok.font (12.0f, true));
        g.drawText ("OUT", outLabelArea, juce::Justification::centredRight);

        // スライダーの下の細いステレオメーター (目盛りと色の帯は meterScale。既定は -48 .. 0 dB)
        const float top = juce::jmax (peak[0], peak[1]);
        drawMeterBars (g, meterArea.toFloat().withHeight (5.0f), peak, 2, meterScale, tok, false, 2.0f, 1.0f, alpha);
        if (meterScale.limitLevel > 0.0f && top > meterScale.limitLevel)
        {
            g.setColour (tok.meterHigh.withMultipliedAlpha (alpha));
            g.setFont (tok.font (9.5f, true));
            g.drawText ("LIMIT", outLabelArea.translated (0, 13).withHeight (10), juce::Justification::centredRight);
        }
    }
}

void Header::resized()
{
    const auto& tok = themeOf (*this);
    const bool compact = getWidth() < 1100;
    const int wordWidth = juce::GlyphArrangement::getStringWidthInt (tok.font (23.0f, true), tok.productName);

    // 製品名を出すと、プリセット名の幅が minimumNameWidth を割る場合は、ロゴだけにする
    auto layout = [&] (bool wordmark) {
        auto r = getLocalBounds().reduced (12, 9);
        const int wordmarkWidth = opts.logoAreaWidth > 0 ? opts.logoAreaWidth : 36 + 8 + wordWidth + (opts.devBuild ? 48 : 8);
        logoArea = r.removeFromLeft (wordmark ? wordmarkWidth : 38);
        r.removeFromLeft (compact ? 10 : 22);

        if (out != nullptr)
        {
            const auto valueArea = r.removeFromRight (62);
            const auto sliderArea = r.removeFromRight (compact ? 64 : 92);
            out->setBounds (sliderArea.withTrimmedBottom (4).withRight (valueArea.getRight()));
            meterArea = sliderArea.reduced (6, 0).removeFromBottom (6);
            outLabelArea = r.removeFromRight (36).withTrimmedRight (6);
            r.removeFromRight (compact ? 4 : 10);
        }
        if (extra != nullptr)
        {
            extra->setBounds (r.removeFromRight (juce::jmin (compact ? extraCompactWidth : extraWidth, r.getWidth() / 2)));
            r.removeFromRight (compact ? 8 : 16);
        }
        if (opts.showSave)
        {
            save.setBounds (r.removeFromRight (compact ? 52 : 64));
            r.removeFromRight (6);
        }
        if (opts.showPresets)
        {
            prev.setBounds (r.removeFromLeft (30));
            r.removeFromLeft (4);
            next.setBounds (r.removeFromRight (30));
            r.removeFromRight (4);
            nameArea = r;
            nameButton.setBounds (nameArea);
        }
        else
        {
            nameArea = {};
        }
        return r.getWidth();
    };
    constexpr int minimumNameWidth = 150;
    if (opts.compactLogoOnly && compact) layout (false);
    else if (layout (true) < minimumNameWidth && opts.showPresets) layout (false);
    // About のボタンは、ロゴと製品名 (描いた幅) を少し広げた範囲
    auto hit = logoArea;
    if (opts.logoAreaWidth == 0 && logoArea.getWidth() > 38) hit = hit.withWidth (36 + 8 + wordWidth + (opts.devBuild ? 44 : 0));
    logoButton_.setBounds (hit.expanded (5, 3).getIntersection (getLocalBounds()));
}

void Header::setMeterScale (const MeterScale& scale)
{
    meterScale = scale;
    repaint();
}

void Header::setOutputEnabled (bool enabled)
{
    if (out == nullptr) return;
    out->setEnabled (enabled);
    repaint();
}

void Header::setMeter (float peakL, float peakR)
{
    if (out == nullptr) return;
    bool changed = false;
    const float in[2] = { peakL, peakR };
    for (int ch = 0; ch < 2; ++ch)
    {
        const float v = nextMeterLevel (peak[ch], in[ch], meterScale.decay);
        changed = changed || std::abs (v - peak[ch]) > 1.0e-4f;
        peak[ch] = v < 1.0e-4f ? 0.0f : v;
    }
    if (changed)
    {
        repaint (meterArea);
        repaint (outLabelArea.translated (0, 13));
    }
}
} // namespace cheebow::audio::ui
