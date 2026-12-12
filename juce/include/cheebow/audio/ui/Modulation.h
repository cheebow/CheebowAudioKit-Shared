// SPDX-License-Identifier: AGPL-3.0-or-later
// モジュレーションの画面の共通部品 (シリーズ共通モジュレーション M4。PS-002 R18〜R20・R31):
//   - ModRingGeometry / drawModRange / drawModHandle / drawLiveDot   ノブの外周のリング、量の端のつまみ、今の値の点
//   - ModHandleLayer   リングの上のつまみ (ルートごと)。上下のドラッグでそのルートの Amount だけを変える
//   - LiveValueClock / LiveDotHold   今の値の点を出すか (オーディオが動いていて、値が動いているときだけ)
//   - DropHint / drawDropHint / DropHintSet / ModSourceDrag   ソースのドラッグ & ドロップ: 置ける・置けない、その理由
//   - ModFocus / visibleHandles   ソースのフォーカス (画面だけの状態): 選んだソースのルートだけを編集の対象にする (M4.5-B)
//   - ModHandleLayer の件数の印 / ModRoutePopup   複数のルートがあるノブの件数と、ノブごとの編集のポップアップ (M4.5-B)
// ルートのデータ、評価、Undo、文面は製品のもの (ここは数と関数で受け取るだけ)。音声スレッドには触れない。
//
// 由来: FMLUME (ModelKnob、AdvancedPage)、POLYBRISK (ParamKnob、ModHost)、SONOVEIL (HostKnob、SeriesLookAndFeel) の
// M1〜M3 と追加の改善 (Kit D-116・D-117)。3 製品で同じ形になった部分だけを持つ。
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include "Theme.h"

#include <cmath>
#include <functional>
#include <optional>
#include <vector>

namespace cheebow::audio::ui
{
// ---- 寸法と操作の量 (PS-002 R20・R31) ---------------------------------------------------------------------------
namespace modRing
{
inline constexpr float handleDiameter = 9.0f;      // つまみ (輪) の直径
inline constexpr float handleStroke = 1.6f;
inline constexpr float handleHitRadius = 7.0f;     // つまみの中心からこの距離までが、つまみの当たり
inline constexpr float liveDotDiameter = 4.4f;     // 今の値の点 (塗る)。縁は 1 px 外側に背景色
inline constexpr float pixelsPerUnit = 200.0f;     // 上へ 200 px で Amount +1.0 (+100 %)
inline constexpr float fineFactor = 0.2f;          // Shift: 1/5 の速さ
inline constexpr float amountStep = 0.001f;        // 0.1 % 刻み
inline constexpr juce::uint32 audioFreshMs = 500;  // この時間の中に音声の処理があれば「オーディオが動いている」
inline constexpr juce::uint32 liveHoldMs = 300;    // 値が動かなくなっても、点をこの時間は残す (ゼロを横切るときの点滅を防ぐ)
inline constexpr float liveMovedThreshold = 0.002f; // 値がノブの値からこれ以上ずれていれば「動いている」(正規化)
inline constexpr float badgeDiameter = 14.0f;      // 複数のルートがあるノブの、件数の印
inline constexpr float focusDimAlpha = 0.28f;      // ソースを選んでいる間の、ほかのソースのリングの濃さ
inline constexpr float focusThickness = 1.5f;      // ソースを選んでいる間の、そのソースのリングの太さの倍率
} // namespace modRing

// ---- リングの幾何と描画 ---------------------------------------------------------------------------------------------
// ノブの弧のすぐ外の円。proportion はノブの回転範囲の中の位置 (0..1。範囲の外は端に止める)。
struct ModRingGeometry
{
    juce::Point<float> centre;
    float radius = 0.0f, start = 0.0f, end = 0.0f; // 角度は JUCE のロータリーと同じ (12 時が 0、時計回り)

    float angleAt (float proportion) const noexcept { return start + juce::jlimit (0.0f, 1.0f, proportion) * (end - start); }
    juce::Point<float> pointAt (float proportion) const noexcept { return centre.getPointOnCircumference (radius, angleAt (proportion)); }

    // スライダーの LookAndFeel の配置 (getSliderLayout) から: 円の領域を inset だけ縮め、半径に outset を足す。
    // sliderOrigin = スライダーの左上の、描く側の部品の座標 (スライダー自身の座標なら {0, 0})。
    static ModRingGeometry around (const juce::Slider& slider, juce::Point<int> sliderOrigin, float outset, float inset = 4.0f);
    // drawRotarySlider の引数 (x, y, w, h と角度) から。LookAndFeel の中で描く製品用。
    static ModRingGeometry fromRotary (juce::Rectangle<float> area, float startAngle, float endAngle, float outset, float inset = 4.0f);
};

// 変調の範囲の弧 (from..to。短すぎるときも見えるよう 0.02 rad は描く)。
void drawModRange (juce::Graphics&, const ModRingGeometry&, float fromProportion, float toProportion, juce::Colour, float thickness);
// つまみ: 背景色で塗った輪。active (マウスが乗っている・ドラッグ中) は中を塗る。
void drawModHandle (juce::Graphics&, juce::Point<float> centre, bool active, juce::Colour ring, juce::Colour activeFill, juce::Colour background);
// 今の値の点: 小さく塗った点に、背景色の縁 (弧とつまみの上でも見える)。
void drawLiveDot (juce::Graphics&, juce::Point<float> centre, juce::Colour dot, juce::Colour background);
// ソースをこのノブの上に持ってきた (置ける): 回転範囲の全体の弧 (colour は不透明度を含めて製品が渡す。3 製品は accent の 55 %)。
void drawDropRing (juce::Graphics&, const ModRingGeometry&, juce::Colour colour, float thickness = 3.0f);

// ---- 今の値の点を出すか (PS-002 R20) ---------------------------------------------------------------------------------
// 画面のタイマーが、音声スレッドの処理の回数 (atomic で書かれた数) と今の時刻を渡す。最初の観察は数を覚えるだけ
// (エディターを開く前に数えた回数を「いま動いている」と数えない)。
class LiveValueClock
{
public:
    void observe (juce::uint32 audioBlocks, juce::uint32 nowMs) noexcept;
    bool audioRunning() const noexcept { return changedAt != 0 && now - changedAt < modRing::audioFreshMs; }
    juce::uint32 nowMs() const noexcept { return now; }

private:
    juce::uint32 seen = 0, changedAt = 0, now = 0;
    bool seenOnce = false;
};

// 1 つの点 (ノブ) の保持。moving = 音が鳴っている、または値がノブの値からずれている。戻り値 = 点を出すか。
class LiveDotHold
{
public:
    bool update (const LiveValueClock& clock, bool moving) noexcept { return update (clock.audioRunning(), moving, clock.nowMs()); }
    // 製品が「オーディオが動いているか」を自分で決めるとき (例: 今の値が読めるのは処理が新しいときだけ)。
    bool update (bool audioRunning, bool moving, juce::uint32 nowMs) noexcept;
    static bool isMoving (bool noteSounds, float offsetFromKnob) noexcept { return noteSounds || std::abs (offsetFromKnob) >= modRing::liveMovedThreshold; }

private:
    juce::uint32 movedAt = 0;
};

// ---- リングの上のつまみ (PS-002 R31) ---------------------------------------------------------------------------------
struct ModHandle
{
    int route = -1;      // 製品のルートの番号 (位置)
    float amount = 0.0f; // そのルートの Amount (-1..1)
    // つまみの位置 = ノブの値 + amount * scale (正規化)。Amount 100 % がノブの全範囲でない行き先 (Pan など) は 1 より小さくする。
    // ドラッグは量で動く (200 px = 100 %): scale が何でも、1 回のドラッグで -100〜+100 % に届く (M5.1)。
    float scale = 1.0f;
    float position() const noexcept { return amount * scale; }
    bool operator== (const ModHandle& o) const noexcept { return route == o.route && juce::exactlyEqual (amount, o.amount) && juce::exactlyEqual (scale, o.scale); }
};

// ---- ソースのフォーカス (PS-002 R32。M4.5-B) -------------------------------------------------------------------------
// 画面だけの状態 (プリセットにも DAW の状態にも保存しない)。エディターが 1 つ持ち、ソースの帯とノブが見る。
//   All (選んでいない): 範囲は全部のルート。つまみは、ルートが 1 つのノブだけ (複数なら件数の印。重ねて出さない)。
//   ソースを選んだ: そのソースのルートのあるノブとリング・つまみを強く、ほかのリングを薄く。つまみはそのソースのルートだけ。
// 解除: All のボタン、同じソースをもう一度、Escape (製品が clear を呼ぶ)。
class ModFocus
{
public:
    bool active() const noexcept { return key.isNotEmpty(); }
    const juce::String& source() const noexcept { return key; }
    bool isSource (const juce::String& sourceKey) const noexcept { return active() && key == sourceKey; }
    void set (const juce::String& sourceKey);       // 空 = All
    void toggle (const juce::String& sourceKey);    // 同じソースなら解除
    void clear() { set ({}); }
    std::function<void()> onChange;                 // 変わったとき (描き直し、ボタンの状態)

    // リングの濃さと太さ: All なら 1。ソースを選んでいれば、そのソースのルートは 1 (太く)、ほかは薄く。
    float ringAlpha (const juce::String& routeSource) const noexcept { return ! active() || key == routeSource ? 1.0f : modRing::focusDimAlpha; }
    float ringThickness (const juce::String& routeSource) const noexcept { return isSource (routeSource) ? modRing::focusThickness : 1.0f; }

private:
    juce::String key;
};

// ノブの 1 つのルート (有効なもの)。source は製品のソースの鍵 (ModFocus と同じ)。
struct ModKnobRoute
{
    int route = -1;
    juce::String source;
    float amount = 0.0f;
    float scale = 1.0f;   // ModHandle::scale へ渡る
};
// 出すつまみ: All ではルートが 1 つのときだけ、ソースを選んでいればそのソースのルートだけ
// (同じソースが同じノブに 2 つあれば 2 つ。重なったら ModHandleLayer の順送りで選ぶ)。
std::vector<ModHandle> visibleHandles (const std::vector<ModKnobRoute>& routes, const ModFocus& focus);

// ノブの上に重ねる透明な層。つまみの上でだけマウスを受ける (ほかの場所は、下のスライダーが受ける)。
// 層の大きさは持ち主 (ノブ) と同じにする (resized で setBounds (getLocalBounds()))。座標は持ち主のもの。
// つまみを描くのは持ち主 (paintOverChildren で paintHandles を呼ぶ。リングと点の間の順序を持ち主が決める)。
//
// 重なったつまみ: 同じ場所・近い場所に複数あれば、押したときは上に描いたもの (選んだもの) を取る。動かさずにクリックすると、
// 次のつまみを選ぶ (上に描き、ツールチップが「2 / 3」のように示す)。右クリックのメニュー (R19) でも、どのルートも変えられる。
class ModHandleLayer final : public juce::Component, public juce::TooltipClient
{
public:
    struct Callbacks
    {
        std::function<ModRingGeometry()> geometry;          // 持ち主の座標のリング
        std::function<float()> storedProportion;            // ノブの値 (回転範囲の中の位置 0..1)
        std::function<bool()> enabled;                      // つまみを出すか (編集できる画面、スライダーが有効)。未設定なら true
        std::function<void (int route)> beginDrag;          // 押した (Undo をまとめる製品は、ここで始める)
        std::function<void (int route, float amount)> setAmount; // ドラッグ中 (0.1 % 刻み、-1..1)
        std::function<void (int route, float amount)> endDrag; // 離した: 最後の量 (動かさずに離しても呼ぶ。変わっていなければ製品は何も足さない)
        std::function<juce::String (int route)> describe;   // ツールチップ (「Route 3: LFO 1 > Cutoff +25 %」)
        std::function<void()> showMenu;                     // つまみの上の右クリック: ノブのメニュー (R19)
        std::function<void()> showRoutes;                   // 件数の印を押した: ノブごとの編集のポップアップ (ModRoutePopup)
    };

    ModHandleLayer();
    Callbacks callbacks;

    // 表示するつまみ (変わったときだけ持ち主を描き直す)。空なら層は隠れる (ドラッグ中を除く)。
    void setHandles (std::vector<ModHandle> handles);
    const std::vector<ModHandle>& getHandles() const noexcept { return handles; }

    // 件数の印: ノブの (有効・無効を合わせた) ルートが 2 つ以上のとき、その数を出す。押すと callbacks.showRoutes。
    // 場所はリングの右上のすぐ外 (1 時半。値の表示に重ならない)。0・1 なら出さない。
    void setRouteCount (int count);
    int routeCount() const noexcept { return count; }
    bool badgeShown() const;
    juce::Point<float> badgeCentre() const;                        // 持ち主の座標
    bool badgeAt (juce::Point<float> posInOwner) const;

    int handleAt (juce::Point<float> posInOwner) const;            // その場所のつまみ (重なれば選んだもの・上のもの)。なければ -1
    std::vector<int> handlesAt (juce::Point<float> posInOwner) const; // その場所の全部のつまみ (描く順)
    juce::Point<float> handlePoint (int route) const;
    int activeHandle() const noexcept { return dragRoute >= 0 ? dragRoute : hoverRoute; }
    bool isDragging() const noexcept { return dragRoute >= 0; }

    // 操作 (マウスの処理とテストが使う)。dy = 押した位置から下へ動いた量 (px)。
    void beginDrag (int route);
    void dragTo (float dy, bool fine);
    void endDrag();
    void pickNextAt (juce::Point<float> posInOwner); // 重なったつまみの次を選ぶ

    // 持ち主が描く。前のつまみから描き、選んだもの・操作中のものを最後に (上に) 描く。件数の印も描く (ring の色で塗り、数字は background)。
    void paintHandles (juce::Graphics&, juce::Colour ring, juce::Colour activeFill, juce::Colour background) const;

    bool hitTest (int x, int y) override;
    juce::MouseCursor getMouseCursor() override;
    juce::String getTooltip() override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;

private:
    bool shown() const;
    juce::Point<float> toOwner (juce::Point<float> p) const;
    std::vector<int> drawOrder() const;
    void repaintOwner();
    void setHover (int route);

    bool usable() const;
    std::vector<ModHandle> handles;
    int count = 0;
    bool badgeHover = false, badgePressed = false;
    int hoverRoute = -1, dragRoute = -1, preferred = -1;
    float dragAmount = 0.0f, lastDy = 0.0f;
    bool moved = false;
    juce::Point<float> pressedAt;
};

// ---- ルートの編集のポップアップ (PS-002 R33・R34。M4.5-B、M5.1) --------------------------------------------------------
// 1 つのノブの全部のルート (ソースのフォーカスに関係なく)、または 1 つのソースの全部のルート (今のタブに関係なく) を並べ、
// Amount・Polarity・On・削除・行き先への移動・Matrix への移動を行う。ノブの側とソースの側で、同じ部品・同じ操作にする
// (行の名前が、ノブの側ではソース、ソースの側では行き先になるだけ)。
// エディターの中に重ねて出す (別のウィンドウもモーダルも使わない)。閉じるのは Escape・外のクリック・閉じるボタン。
// 行は製品のルートの番号 (route) で持つ: 同じ Source と Destination の組が 2 つあっても、押した行のルートだけが変わる。
// 操作のたびに rows() を読み直す (削除で番号が詰まる製品でも、次の操作は新しい番号で行う)。
struct ModRouteRow
{
    int route = -1;            // 製品のルートの番号
    juce::String source;       // 行の名前: ノブの側の一覧ではソース、ソースの側の一覧では行き先
    float amount = 0.0f;       // -1..1
    bool on = true;
    bool hasPolarity = false;  // Polarity を持つ製品・ソースか
    bool bipolar = false;
    juce::Colour colour;       // ソースの色 (透明なら出さない)
    // --- M5.1 (どれも既定値なら、M4.5-B の行と同じ) ---
    juce::String detail;       // 名前の下の小さい字: 行き先のあるタブ・セクション。ノブのない行き先は "Matrix only" など
    juce::String polarityText; // 空でなければ、Polarity のボタンの字 (2 値でない製品: "Auto" など)。押すと cyclePolarity
    juce::String polarityTip;  // そのボタンのツールチップ (今の設定と、実際の動き)
    bool canGoTo = false;      // 行き先のノブへ移動できる (goTo)。ノブのない行き先・今は出ていない行き先は false
};

// ---- ソースのチップの件数の印 (PS-002 R34。M5.1) ----------------------------------------------------------------------
// そのソースから出ている Matrix のルートの数 (無効のルートも数える。固定のモジュレーションは数えない。今のタブに関係なく全部)。
// 0 なら出さない。印はチップの右上の中に描き、押せる場所 (hitArea) は印より広い (チップの右端の、チップの高さいっぱい)。
// チップの本体: クリック = フォーカス、ドラッグ = 割り当て。印: クリック = そのソースのルートの一覧。印の上で押してから動かしたら
// (isClick が false)、一覧は出さない (製品は、今までどおりドラッグを始めてよい)。
namespace modChipBadge
{
juce::Rectangle<float> bounds (juce::Rectangle<int> chip, int count);   // 描く場所 (count <= 0 なら空)
juce::Rectangle<int> hitArea (juce::Rectangle<int> chip, int count);    // 押せる場所 (count <= 0 なら空)
bool hit (juce::Rectangle<int> chip, int count, juce::Point<int> pos);
bool isClick (const juce::MouseEvent& mouseUp);                         // 動かさずに離した
juce::String text (int count);                                          // 99 を超えたら "99+"
// colour はソースの色 (ノブの件数の印と同じ塗り方)。hover・pressed は印の上にポインターがあるとき。
void paint (juce::Graphics&, juce::Rectangle<int> chip, int count, juce::Colour colour, const Theme&, bool hover, bool pressed = false);
} // namespace modChipBadge

// ---- 行き先への移動の後の、短い強調 (PS-002 R35。M5.1) ----------------------------------------------------------------
// 一覧から行き先へ移動したとき、そのノブを短い時間だけ枠で囲む (音色もパラメーターも変えない。画面だけ)。
// 対象の親に重ねる透明な部品 (マウスを受けない)。時間が来るか、対象がなくなるか、もう一度 flash を呼ぶと消える。
class ModJumpHighlight final : private juce::Timer
{
public:
    static constexpr int durationMs = 1400;
    ModJumpHighlight() = default;
    ~ModJumpHighlight() override;
    void flash (juce::Component& target, juce::Colour colour);
    void stop();
    bool isActive() const noexcept { return overlay != nullptr; }
    juce::Component* target() const noexcept { return aimed.getComponent(); }
    juce::Component* overlayForTests() const noexcept { return overlay.get(); }
    void advanceForTests (int ms);   // 時計を進める

private:
    class Overlay;
    void timerCallback() override;
    void step (int ms);
    std::unique_ptr<juce::Component> overlay;
    juce::Component::SafePointer<juce::Component> aimed;
    int elapsedMs = 0;
};

class ModRoutePopup final : public juce::Component, private juce::Timer
{
public:
    struct Callbacks
    {
        std::function<std::vector<ModRouteRow>()> rows;            // このノブの全部のルート (今の状態)
        std::function<void (int route)> beginAmount;               // Amount の操作の始まり (Undo をまとめる製品用)
        std::function<void (int route, float amount)> setAmount;   // 操作中
        std::function<void (int route, float amount)> endAmount;   // 操作の終わり (最後の量)
        std::function<void (int route, bool bipolar)> setBipolar;
        std::function<void (int route, bool on)> setOn;
        std::function<void (int route)> remove;
        std::function<void (int route)> showInMatrix;              // 未設定なら、ボタンを出さない
        // --- M5.1 ---
        std::function<void (int route)> cyclePolarity;             // polarityText のある行: 次の設定へ (Auto → Uni → Bi など)
        std::function<void (int route)> goTo;                      // canGoTo の行: 行き先のタブを開き、ノブを強調する (一覧は閉じる)
    };
    static constexpr int rowsPerPage = 8;
    static constexpr int rowHeight = 30;

    ModRoutePopup (juce::String title, juce::Rectangle<int> anchorInParent, Callbacks callbacks);
    ~ModRoutePopup() override;

    std::function<void()> onClose;
    void refresh();                                  // rows() を読み直す (行がなくなったら閉じる)
    void refreshSoon();                              // メッセージの次の回で読み直す (行のボタンの処理の中から)

    void paint (juce::Graphics&) override;
    void resized() override;
    void parentSizeChanged() override;
    void parentHierarchyChanged() override;
    bool keyPressed (const juce::KeyPress&) override;
    void mouseDown (const juce::MouseEvent&) override;

    // テスト用
    juce::Rectangle<int> cardBounds() const noexcept { return card; }
    int numRows() const noexcept { return static_cast<int> (shown.size()); }
    int numPages() const noexcept;
    int page() const noexcept { return pageIndex; }
    void setPage (int index);
    int routeOfRow (int row) const;
    juce::Slider* amountSlider (int row);
    juce::Button* polarityButton (int row);
    juce::Button* onButton (int row);
    juce::Button* removeButton (int row);
    juce::Button* matrixButton (int row);
    juce::Button* goButton (int row);
    juce::String detailOfRow (int row) const;
    juce::Button& closeButton() noexcept { return close; }

private:
    struct Row;
    void timerCallback() override;
    void rebuild();
    void requestClose();
    void place();

    juce::String title;
    juce::Rectangle<int> anchor, card;
    Callbacks callbacks;
    std::vector<ModRouteRow> all;     // 全部の行 (rows() の結果)
    std::vector<ModRouteRow> shown;   // 今のページの行
    juce::OwnedArray<Row> rows;
    juce::TextButton close { "Close" }, prev { "<" }, next { ">" };
    int pageIndex = 0;
    bool editing = false;             // Amount の操作中 (その間は読み直さない)
    bool wide = false, anyGo = false, anyPolarity = false, widePolarity = false;   // 列の構成 (rebuild が決める)
};

// エディターが持つ、ポップアップの出し入れ (1 つだけ)。
class ModRoutePopupLauncher final
{
public:
    ModRoutePopupLauncher() = default;
    ~ModRoutePopupLauncher() { masterReference.clear(); }
    // parent はエディター。anchorInParent はノブの場所 (parent の座標)。行がなければ出さない (nullptr)。
    ModRoutePopup* show (juce::Component& parent, juce::Rectangle<int> anchorInParent, const juce::String& title, ModRoutePopup::Callbacks callbacks);
    void close();
    void refresh() { if (popup != nullptr) popup->refresh(); }
    bool isOpen() const noexcept { return popup != nullptr; }
    ModRoutePopup* get() const noexcept { return popup.get(); }

private:
    std::unique_ptr<ModRoutePopup> popup;
    JUCE_DECLARE_WEAK_REFERENCEABLE (ModRoutePopupLauncher)
};

// ---- ソースのドラッグ & ドロップ (PS-002 R18) -------------------------------------------------------------------------
// ドラッグの中身は「製品の接頭辞 + ソースの鍵」の文字列 (製品ごとの接頭辞で、ほかの製品・部品のドラッグと混ざらない)。
namespace modSourceDrag
{
juce::var description (const juce::String& prefix, const juce::String& sourceKey);
std::optional<juce::String> sourceKey (const juce::var& description, const juce::String& prefix); // 違う中身なら nullopt
} // namespace modSourceDrag

// ドラッグ中のノブの印: accepts = 置くとルートができる (細い枠)、refuses = できない (暗く。重ねると理由)。
enum class DropHint { none, accepts, refuses };
struct DropHintStyle // 製品の見た目 (既定は FMLUME のもの)
{
    float acceptAlpha = 0.6f, acceptStroke = 1.2f, refuseAlpha = 0.6f, cornerRadius = 8.0f;
};
void drawDropHint (juce::Graphics&, juce::Rectangle<float> area, DropHint, juce::Colour accent, juce::Colour background, const DropHintStyle& = {});

// ドラッグ中の置ける・置けないの一覧。製品は、ドラッグしているソースが変わったときに、画面のノブごとの「置けない理由」
// (空 = 置ける) を set で渡し、終わったら clear。印を描く側は hintFor、状態の行は hovered / problemFor を使う。
class DropHintSet
{
public:
    struct Target
    {
        juce::Component::SafePointer<juce::Component> component;
        juce::String problem; // 空 = 置ける
    };
    void set (const juce::String& sourceKey, std::vector<Target> targets);
    void clear();
    bool active() const noexcept { return ! key.isEmpty(); }
    const juce::String& source() const noexcept { return key; }
    DropHint hintFor (const juce::Component&) const;
    std::optional<juce::String> problemFor (const juce::Component&) const; // 一覧にないなら nullopt
    // container の pos (container の座標) の下の一覧の部品 (子からたどる)。変わったら true を返し、hovered を更新する。
    bool updateHovered (juce::Component& container, juce::Point<int> pos);
    juce::Component* hovered() const noexcept { return hover.getComponent(); }
    const std::vector<Target>& targets() const noexcept { return list; }

private:
    const Target* find (const juce::Component&) const;
    juce::String key;
    std::vector<Target> list;
    juce::Component::SafePointer<juce::Component> hover;
};
} // namespace cheebow::audio::ui
