// SPDX-License-Identifier: AGPL-3.0-or-later
// 製品の 2 つ以上が同じものを持つ小さな部品 (段階 6D の調査。docs/COMMONIZATION_6D_UI_FOUNDATION_REPORT.md §2):
//  - SegmentedControl: 横に並んだ、1 つだけを選ぶボタン (SIMPLE / ADVANCED、ページの切替)。4 製品にある
//  - PerformanceWheel: 画面鍵盤の横のピッチベンド・モジュレーションのホイール。FMLUME・POLYBRISK・SONOVEIL にある
//  - StatusLine: 一定の時間で消える、知らせの 1 行。FMLUME・SONOVEIL・FXtend にある
//  - TextClearButton: 検索欄の右端の、丸い × ボタン (文字があるときだけ出る)。FMLUME・POLYBRISK・SONOVEIL のブラウザーにある
// どれもパラメーターに直接はつながない (結果をコールバックで知らせる)。キーボードフォーカスは受け取らない (キーはホストのもの)。
// メッセージスレッドで使う。
#pragma once

#include "cheebow/audio/ui/Theme.h"

#include <optional>

namespace cheebow::audio::ui
{
// 1 つだけを選ぶボタンの列。ボタンは隣とつながった形 (外側の角だけ丸い)。
class SegmentedControl final : public juce::Component
{
public:
    explicit SegmentedControl (const juce::StringArray& labels = {});
    void setLabels (const juce::StringArray& labels);
    // index を選ぶ。範囲の外は無視。sendNotification なら onChange を呼ぶ。
    void setSelectedIndex (int index, juce::NotificationType notification = juce::dontSendNotification);
    int getSelectedIndex() const noexcept { return selected; }
    int size() const noexcept { return static_cast<int> (buttons.size()); }
    juce::TextButton& button (int index) { return *buttons[static_cast<std::size_t> (index)]; }
    std::function<void (int)> onChange; // 利用者が選んだとき (選び直しでは呼ばない)
    std::function<void (int)> onPress;  // 利用者が押したとき (選び直しを含む。onChange の後)。例: 押したら開いているブラウザーを閉じる
    // ボタンの幅: 0 なら等分、正なら各ボタンの字の幅 + この余白 (FXtend のページの切替のように字の長さで変える)
    int widthPadding = 0;
    // ボタンの幅の比 (例: { 90, 108 })。空でなければ widthPadding より優先し、全体の幅をこの比で分ける (端数は最後のボタン)。
    std::vector<float> widthProportions;
    // 内側の角も丸く描くか (既定 false: 隣とつながった辺の角は丸めない)。true でも、辺はつながったまま
    // (文字の余白は JUCE のつながった形のもの)。FMLUME・SONOVEIL・POLYBRISK の SIMPLE / ADVANCED の見た目。
    void setRoundedInnerCorners (bool rounded);
    void resized() override;

private:
    void applyEdges();
    std::vector<std::unique_ptr<juce::TextButton>> buttons;
    int selected = -1;
    bool roundedInnerCorners = false;
};

// ピッチベンド (中央が 0、離すと戻る、-1..1) とモジュレーション (置いた所に残る、0..1) のホイール。
// 相対ドラッグ (溝の高さ - 18 px で全範囲)、ダブルクリックで 0。onChange は利用者の操作による変化だけ。
// 由来: SONOVEIL Source/UI/Common/Widgets.cpp の PerformanceWheel (元は FMLUME / POLYBRISK)。
class PerformanceWheel final : public juce::Component, public juce::SettableTooltipClient
{
public:
    enum class Kind { pitchBend, modulation };
    PerformanceWheel (Kind kind, const juce::String& label);
    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;
    // 外から来た値 (MIDI 入力など) を表示する。onChange は呼ばない。ドラッグ中は無視する。
    void setDisplayValue (float value);
    float getValue() const noexcept { return value; }
    // 塗りとつまみの線の色。設定しなければ、ピッチベンドは theme.accent、モジュレーションは theme.accentPartner。
    // POLYBRISK はモジュレーションを cyan で描く (段階 6E-3)。
    void setAccentColour (juce::Colour colour);
    std::function<void (float)> onChange;
    static constexpr int labelHeight = 14;

private:
    juce::Rectangle<float> track() const;
    void setValue (float newValue, bool notify);
    Kind kind;
    juce::String label;
    float value = 0.0f, valueAtDown = 0.0f;
    bool dragging = false;
    std::optional<juce::Colour> accentColour;
};

// 知らせの 1 行。show で出し、時間が来たら idle の文に戻す。誤りは赤 (theme.bad)、ふつうは textSecondary、
// info は本文の色 (theme.text。idle の文と区別したい知らせ)。
class StatusLine final : public juce::Component, private juce::Timer
{
public:
    enum class Tone { normal, good, error, info };
    explicit StatusLine (juce::String idleText = {});
    void setIdleText (const juce::String& text);
    // durationMs が 0 以下なら、次の show か clear まで残す。
    void show (const juce::String& text, Tone tone = Tone::normal, int durationMs = 5000);
    void clear();
    const juce::String& getText() const noexcept { return text; }
    Tone getTone() const noexcept { return tone; }
    // テスト用: 今の時刻 (ms) で、時間が来ていれば戻す。タイマーもこれを呼ぶ。
    void expireIfDue (juce::uint32 nowMs);
    void paint (juce::Graphics&) override;

    // 書式 (既定は Kit の見た目)。製品の既存の行 (juce::Label) に合わせるときに変える。
    float fontSize = 12.0f;
    juce::BorderSize<int> textInsets;          // 字を置く範囲の内側の余白 (juce::Label の既定は 1, 5, 1, 5)
    float minimumHorizontalScale = 0.8f;       // 収まらないときに横に縮める下限 (0 なら JUCE の既定)

private:
    void timerCallback() override { expireIfDue (juce::Time::getMillisecondCounter()); }
    juce::String idle, text;
    Tone tone = Tone::normal;
    juce::uint32 expiresAt = 0;
    bool expires = false;
};

// 1 行の入力欄 (検索欄) の右端の、丸い × ボタン。欄に文字があるときだけ見え、押すと文字を消す。
// 作るだけでよい: 欄の子になり、大きさと文字の変化を追う。見えている間は、文字が下にもぐらないように欄の右の余白を広げる。
//   juce::TextEditor search;
//   kit::TextClearButton clearSearch { search };   // search の後に宣言する (先に壊れる)
// - 消したことは、入力と同じ経路 (TextEditor の onTextChange とリスナー) で伝わる。製品は検索の処理を足さなくてよい。
//   絞り込みや選択には触れない。
// - キーボードフォーカスを受け取らず、動かさない: 入力中なら続けて打て、入力していなければキーはホストのまま。
//   Esc・Return など、欄のキーの動作も変えない。
// - 押せる範囲は、欄の高さいっぱいで、幅は hitWidth() (指でも押せるよう、見える円より広い)。
// - 色はテーマから: ふだんは控えめな灰色、マウスが乗ると製品の accent。
// - setText (..., dontSendNotification) で文字を変えたときは、知らせが来ないので refresh() を呼ぶ。
class TextClearButton final : public juce::Button, private juce::TextEditor::Listener, private juce::ComponentListener
{
public:
    explicit TextClearButton (juce::TextEditor& editorToClear, const juce::String& description = "Clear search");
    ~TextClearButton() override;
    void refresh(); // 位置と、見えるかどうかを、欄の今の状態に合わせる
    static int hitWidth (int editorHeight) noexcept { return juce::jmax (36, editorHeight); }
    void paintButton (juce::Graphics&, bool highlighted, bool down) override;

private:
    void clicked() override;
    void textEditorTextChanged (juce::TextEditor&) override { refresh(); }
    void componentMovedOrResized (juce::Component&, bool moved, bool resized) override;
    juce::Component::SafePointer<juce::TextEditor> editor;
    juce::BorderSize<int> plainBorder; // ボタンが見えないときの、欄の余白
};
} // namespace cheebow::audio::ui
