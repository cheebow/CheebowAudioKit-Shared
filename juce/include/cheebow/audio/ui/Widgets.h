// SPDX-License-Identifier: AGPL-3.0-or-later
// 基本の UI 部品: 値のスライダー、ノブ、APVTS のパラメーターに結び付くノブ・スライダー・選択・トグル、値の表示。
// 部品は APVTS とパラメーター ID だけを受け取り、製品の Processor を知らない。色は描くたびにテーマから読む。
//
// 操作 (新製品の標準。Interaction で変えられる): ドラッグ 220 px、Shift で微調整 (1200 px)、
// ダブルクリック = 数値入力、Alt クリック = 既定値、右クリック = メニュー。
// オートメーションのジェスチャー (begin / end) は JUCE の attachment が送る。既定値へ戻す操作は 1 つのジェスチャーとして送る。
// attachment は部品が持ち、部品と一緒に壊れる。APVTS は部品より長く生きていること。
//
// 由来: SONOVEIL Source/UI/Common/Widgets.{h,cpp} (SeriesSlider、Knob、HostKnob、HostCombo、HostToggle、layoutKnobRow、
// styleLabel)。その元は FMLUME Source/UI/Common/Widgets.{h,cpp} (docs/REUSE_LOG.md)。
#pragma once

#include "cheebow/audio/ui/Theme.h"

#include <juce_audio_processors/juce_audio_processors.h>

#include <optional>

namespace cheebow::audio::ui
{
// パラメーター (正規化 0..1) を、1 回の完結したオートメーションのジェスチャーとして設定する。
inline void setParameterAsGesture (juce::RangedAudioParameter& p, float normalised)
{
    p.beginChangeGesture();
    p.setValueNotifyingHost (normalised);
    p.endChangeGesture();
}

// Interaction の規則で動くスライダー。キーボードフォーカスは受け取らない (キーはホストのもの)。
class ValueSlider : public juce::Slider
{
public:
    ValueSlider();
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;
    void parentHierarchyChanged() override;

    std::function<void()> onReset;                   // 既定値へ戻す (未設定なら、戻す操作は何もしない)
    std::function<void()> onDoubleClick;             // 設定すると、ダブルクリックの動作を置き換える
    std::optional<Interaction> interactionOverride;  // この部品だけ操作を変える

    const Interaction& interaction() const;

    // 数値の欄に入力された文字列を、そのまま (JUCE が前の空白と単位を取り除く前に) 解釈する (段階 6E-2)。
    // std::nullopt を返すと、今の値のまま (値もジェスチャーも通知も変わらない)。設定しなければ juce::Slider の既定
    // (valueFromTextFunction。bindParameterText が使う)。製品が自分の規則で、単位を含めた全体を検査するときに使う。
    std::function<std::optional<double> (const juce::String& text)> parseTypedText;
    double getValueFromText (const juce::String& text) override;

    // 右クリック (Mac の Control + クリックも) を製品が受け取る (シリーズ共通モジュレーション M4、PS-002 R19: 行き先のノブの
    // メニュー)。有効なスライダーの右クリックで最初に呼ばれ、true を返すと、その押下は製品のもの (標準のメニュー・ドラッグ・
    // 既定値のどれにもしない)。false か未設定なら、Interaction のとおり。メニューの中身と文面は製品のもの。
    std::function<bool (const juce::MouseEvent&)> onContextMenu;

private:
    bool swallowed = false; // この押下はメニューか既定値に使った (ドラッグにしない)
    juce::LookAndFeel* seenLookAndFeel = nullptr;
};

// 入力された文字列を、パラメーターの実値に直す。受け付けない入力なら std::nullopt (今の値を保ち、ジェスチャーも送らない)。
// 製品が自分の数値の規則を使うときに渡す (既存の 4 製品の規則は Kit の ValueText と違う: DECISIONS D-052 の K-8)。
using ValueParser = std::function<std::optional<float> (const juce::String& text, const juce::RangedAudioParameter& param)>;

// Kit の既定の規則 (cheebow/audio/ValueText.h): 文字列の全体が「数値 + このパラメーターの単位」。
// "-inf" は、下限を "-inf" と表示するパラメーターだけ。
std::optional<float> parseWithKitRules (const juce::String& text, const juce::RangedAudioParameter& param);

// スライダーの数値の欄を、パラメーターにつなぐ (ParamKnob / ParamSlider / Header の OUT が共通で使う):
//  - 表示はパラメーター自身の変換 (単位つき)。
//  - 入力は parser で検査する (空なら parseWithKitRules)。受け付けない入力では今の値を保つ (値もオートメーションの
//    ジェスチャーも変わらない)。受け付けた値は範囲に収める。
//  - 既定値へ戻す操作 (onReset)、アクセシビリティの名前、対称な範囲の bipolar 表示。
// slider と param は、この結線より長く生きること。
void bindParameterText (ValueSlider& slider, juce::RangedAudioParameter& param, ValueParser parser = {});

// ノブの直径 (px)。L = マクロや画面の主役、M = 主な値、S = 補助の値。S より小さくしない。
namespace knobSize
{
inline constexpr int XL = 92, L = 64, M = 46, S = 34;
inline constexpr int textHeight = 31; // 上の名前 (15) + 下の値 (16)
} // namespace knobSize

// 回転ノブ。名前が上、編集できる値が下。
class Knob : public juce::Component
{
public:
    explicit Knob (const juce::String& caption = {});
    void paint (juce::Graphics&) override;
    void resized() override;
    void setCaption (const juce::String& text);
    const juce::String& getCaption() const noexcept { return captionText; }
    // ノブの直径から、名前と値を含む全体の大きさを決める。
    void setDialSize (int diameter) { setSize (juce::jmax (diameter + 16, 64), diameter + dialMargin + knobSize::textHeight + (large ? 9 : 0)); }
    static constexpr int dialMargin = 8; // LookAndFeel が円の周りに空ける分 (4 px ずつ)

    ValueSlider slider;
    bool large = false; // 名前と値を大きく (主役のノブ)

private:
    juce::String captionText;
};

// ホストのパラメーターに結び付いたノブ。値の表示と入力はパラメーター自身の変換を使う (単位つき)。
class ParamKnob final : public Knob
{
public:
    ParamKnob (juce::AudioProcessorValueTreeState& apvts, const juce::String& paramId, const juce::String& caption, ValueParser parser = {});

private:
    juce::RangedAudioParameter* param = nullptr;
    std::unique_ptr<juce::SliderParameterAttachment> attachment;
};

// ホストのパラメーターに結び付いた横スライダー。名前が上、右に編集できる値。
class ParamSlider final : public juce::Component
{
public:
    ParamSlider (juce::AudioProcessorValueTreeState& apvts, const juce::String& paramId, const juce::String& caption, ValueParser parser = {});
    void paint (juce::Graphics&) override;
    void resized() override;

    ValueSlider slider;
    static constexpr int preferredHeight = 40;

private:
    juce::String captionText;
    juce::RangedAudioParameter* param = nullptr;
    std::unique_ptr<juce::SliderParameterAttachment> attachment;
};

// ホストの選択パラメーターに結び付いたコンボボックス。名前が上。
class ParamChoice final : public juce::Component
{
public:
    ParamChoice (juce::AudioProcessorValueTreeState& apvts, const juce::String& paramId, const juce::String& caption);
    void paint (juce::Graphics&) override;
    void resized() override;

    juce::ComboBox combo;
    static constexpr int preferredHeight = 44;

private:
    juce::String captionText;
    std::unique_ptr<juce::ComboBoxParameterAttachment> attachment;
};

// ホストの bool パラメーターに結び付いたトグル。高さ 50 px 以上はロッカースイッチ、低ければピルスイッチ。
class ParamToggle final : public juce::ToggleButton
{
public:
    ParamToggle (juce::AudioProcessorValueTreeState& apvts, const juce::String& paramId, const juce::String& text);

private:
    std::unique_ptr<juce::ButtonParameterAttachment> attachment;
};

// パラメーターの種類に合う部品を作る (選択 -> ParamChoice、bool -> ParamToggle、ほか -> ParamKnob)。
std::unique_ptr<juce::Component> makeControl (juce::AudioProcessorValueTreeState& apvts, const juce::String& paramId, const juce::String& caption,
                                              ValueParser parser = {});

// 名前と値を表示するだけの部品 (操作できない)。計測値や状態の表示に使う。
class ValueReadout final : public juce::Component
{
public:
    explicit ValueReadout (const juce::String& caption = {}, const juce::String& value = {});
    void paint (juce::Graphics&) override;
    void setValueText (const juce::String& text);
    void setCaption (const juce::String& text);
    enum class Tone { normal, good, warn, bad };
    void setTone (Tone t);

private:
    juce::String captionText, valueText;
    Tone tone = Tone::normal;
};

// ラベルの書式。色はテーマから渡す (例: themeOf (*this).textSecondary)。クリックは下の部品へ通す。
void styleLabel (juce::Label& label, float size, juce::Colour colour, juce::Justification justification = juce::Justification::centredLeft);

// 部品を横 1 列に等間隔で並べる。maxWidth より広げない。
void layoutRow (juce::Rectangle<int> row, const std::vector<juce::Component*>& items, int maxWidth, int pad = 4);
} // namespace cheebow::audio::ui
