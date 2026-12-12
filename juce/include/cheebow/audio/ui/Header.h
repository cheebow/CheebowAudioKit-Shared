// SPDX-License-Identifier: AGPL-3.0-or-later
// 共通ヘッダー: ロゴ + 製品名 (+ DEV の印。押すと About)、プリセットの前後・名前・保存、製品が足す部品の場所、
// 出力 (OUT) のスライダーと細いステレオメーター。製品名と色はテーマから読む。
// プリセットの動作は持たない: 操作をコールバックで知らせ、名前と変更の印を外から設定する
// (plugin::PresetManager とつなぐ例は docs/archive/phase2/PHASE2_REPORT.md)。
// どの部分も省ける (Options、attachOutput を呼ばない、setExtraComponent を呼ばない)。
//
// 由来: SONOVEIL Source/UI/Common/Header.{h,cpp}。その元は FMLUME Source/UI/Common/Header.{h,cpp} (docs/REUSE_LOG.md)。
#pragma once

#include "cheebow/audio/ui/Meter.h"
#include "cheebow/audio/ui/Widgets.h"

namespace cheebow::audio::ui
{
// シリーズのロゴの台 (角の丸いタイル)。製品のロゴは、この上に描く。
void drawLogoTile (juce::Graphics& g, juce::Rectangle<float> area, const Theme& theme);

class Header final : public juce::Component
{
public:
    struct Options
    {
        bool devBuild = false;    // 製品名の横に DEV の印を出す (開発版を製品版と見間違えないように)
        bool showPresets = true;  // 前後のボタンとプリセット名
        bool showSave = true;     // Save ボタン
        // 狭い幅 (1100 px 未満) では、製品名を出さずにロゴだけにする (FMLUME・SONOVEIL のヘッダー)。
        // false なら、プリセット名の幅が足りるかぎり製品名を出す。
        bool compactLogoOnly = false;
        // ロゴと製品名の場所の幅 (px)。0 なら製品名の幅から決める。製品名を固定の幅に置く製品 (FMLUME) が使う (段階 6E-2)。
        int logoAreaWidth = 0;
        // ヘッダーの印は DEV だけ (devBuild)。試用版 (Trial) と正式版は印を出さず、同じ配置になる (D-121。試用版の画面を
        // そのままサイトやユーザーガイドに使える)。ビルドの種別・版・コミットは About の画面に出る。
    };
    Header();
    explicit Header (Options options);

    ~Header() override;
    void paint (juce::Graphics&) override;
    void resized() override;
    void lookAndFeelChanged() override;
    void parentHierarchyChanged() override;

    // ---- プリセット ----
    void setPresetName (const juce::String& name);
    void setDirty (bool isDirty);                 // 名前のあとに " *"
    void setSaveEnabled (bool enabled) { save.setEnabled (enabled); }
    void setPresetMenuOpen (bool open);           // 名前の枠を強調する (ブラウザーやメニューを開いている間)
    std::function<void (int)> onStep;             // -1 / +1
    std::function<void()> onNameClicked;          // プリセット名 (アクセシブルなボタン「Preset: <名前>」) を押した
    std::function<void()> onSave;

    // ---- ロゴ ---- 未設定なら、タイルに製品名の頭文字を描く。
    std::function<void (juce::Graphics&, juce::Rectangle<float>, const Theme&)> drawLogo;
    // ---- 製品名 ---- 設定すると、製品名 (と DEV の印) を製品が描く。area はロゴの右 (8 px 空けた残り) で、幅が 60 px を
    // 超えるときだけ呼ぶ。未設定なら、テーマのグラデーションで製品名を描く (段階 6E-2)。
    std::function<void (juce::Graphics&, juce::Rectangle<int> area, const Theme&, bool devBuild)> drawWordmark;

    // ---- About ---- 設定すると、ロゴと製品名がボタンになる (ポインターが乗ると明るくなり、ツールチップ「About <製品名>」が出る)。
    // 押したときに呼ばれる。製品は、ここから About の画面 (ui/About.h の AboutLauncher) を出す (Kit D-119)。
    void setOnLogoClicked (std::function<void()> callback);
    juce::Button& logoButton() noexcept { return logoButton_; }

    // ---- 製品が足す部品 (例: SIMPLE / ADVANCED の切替) ---- 所有しない。nullptr で外す。
    // compactWidth: 狭い幅 (1100 px 未満) のときの幅。0 なら width と同じ。
    void setExtraComponent (juce::Component* component, int width, int compactWidth = 0);

    // ---- 出力 ---- OUT のスライダーをパラメーターに結び付け、メーターを出す。呼ばなければ出ない。
    void attachOutput (juce::AudioProcessorValueTreeState& apvts, const juce::String& outputGainParamId, ValueParser parser = {});
    // 前回からのピーク (リニア、0..1 超も可)。30 Hz 程度のタイマーから呼ぶ。落ち方と色の帯は setMeterScale。
    void setMeter (float peakL, float peakR);
    void setMeterScale (const MeterScale& scale);
    // OUT のスライダーとメーターを有効 / 無効にする (無効なら OUT の名前とメーターも薄く描く)。
    void setOutputEnabled (bool enabled);
    ValueSlider* outputSlider() noexcept { return out.get(); }

    // テスト用: 各部の位置
    juce::Rectangle<int> presetNameBounds() const noexcept { return nameArea; }
    juce::Rectangle<int> logoBounds() const noexcept { return logoArea; }
    juce::Button& presetNameButton() noexcept { return nameButton; }

    static constexpr int height = 54;

private:
    // プリセット名の場所を覆う、透明なボタン (描くのはヘッダー)。アクセシビリティでボタンとして見え、名前を読み上げる。
    class NameButton final : public juce::Button
    {
    public:
        explicit NameButton (Header& h) : juce::Button ("Preset"), header (h) {}
        void paintButton (juce::Graphics&, bool, bool) override {}
        void buttonStateChanged() override { header.repaint (header.nameArea); }

    private:
        Header& header;
    };

    // ロゴと製品名の場所を覆う、透明なボタン (描くのはヘッダー)。onLogoClicked を設定したときだけ出る。
    class LogoButton final : public juce::Button
    {
    public:
        explicit LogoButton (Header& h) : juce::Button ("About"), header (h) {}
        void paintButton (juce::Graphics&, bool, bool) override {}
        void buttonStateChanged() override { header.repaint (header.logoArea.expanded (6, 4)); }

    private:
        Header& header;
    };

    Options opts;
    NameButton nameButton { *this };
    LogoButton logoButton_ { *this };
    std::function<void()> onLogoClicked;
    juce::TextButton prev { "<" }, next { ">" }, save { "Save" };
    std::unique_ptr<ValueSlider> out;
    std::unique_ptr<juce::SliderParameterAttachment> outAttachment;
    juce::Component::SafePointer<juce::Component> extra;
    int extraWidth = 0, extraCompactWidth = 0;
    juce::String presetName { "Init" };
    bool dirty = false, menuOpen = false;
    float peak[2] {};
    MeterScale meterScale;
    juce::Rectangle<int> logoArea, nameArea, outLabelArea, meterArea;
};
} // namespace cheebow::audio::ui
