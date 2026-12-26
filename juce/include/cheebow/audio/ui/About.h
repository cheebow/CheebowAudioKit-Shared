// SPDX-License-Identifier: AGPL-3.0-or-later
// About の画面 (シリーズ共通。Kit D-119)。エディターの中に重ねて出す (別のウィンドウもモーダルも使わない: ホストのウィンドウの
// 管理に関わらない)。閉じるのは、閉じるボタン・Escape・カードの外のクリック。
//
// 出すもの: ロゴ、製品名、"CHEEBOW Audio Plugins"、版、ビルドの種別 (Release は印なし、Trial / Dev は印とコミット)、プラグインの形式、
// CPU アーキテクチャー、ライセンス、Copyright、製品のページとユーザーガイドへのリンク、使っているライブラリーのライセンス、
// Check for Updates (ui/UpdateCheck.h。押したときだけ通信する)、Copy Version Info。
// エディションのある製品 (ProductInfo::edition。有料の製品): Demo と Press Preview は製品名の横に印 (DEMO / PRESS PREVIEW) と、製品が渡した
// 説明 (editionNotes)。Full は印も説明もなし。Press Preview は Check for Updates を出さない。購入の案内は Demo で purchaseUrl があるときだけ
// (更新の案内 Get It とは別のボタン)。エディションのない製品は今までと同じ。
//
// 使い方 (エディター):
//   kit::AboutLauncher about;                                   // メンバー
//   header.onLogoClicked = [this] { about.show (*this, productInfo(), header.drawLogo); };
//   // ProductInfo は、CMake の cheebow_product_build_info が作る CheebowBuildInfo.h から入れる (docs/ABOUT_AND_UPDATES.md)
#pragma once

#include "cheebow/audio/ui/Theme.h"
#include "cheebow/audio/ui/UpdateCheck.h"

namespace cheebow::audio::ui
{
class AboutPanel final : public juce::Component
{
public:
    using LogoPainter = std::function<void (juce::Graphics&, juce::Rectangle<float>, const Theme&)>;

    AboutPanel (ProductInfo info, LogoPainter drawLogo, FetchFunction fetch = fetchHttps);
    ~AboutPanel() override;

    std::function<void()> onClose;                       // 閉じる操作 (持ち主がこの部品を外す)
    std::function<bool (const juce::String&)> openUrl;   // 既定は openLink (テストが差し替える)
    std::function<void (const juce::String&)> copyText;  // 既定はクリップボード (テストが差し替える)

    void paint (juce::Graphics&) override;
    void resized() override;
    void parentSizeChanged() override;
    void parentHierarchyChanged() override;
    bool keyPressed (const juce::KeyPress&) override;
    void mouseDown (const juce::MouseEvent&) override;

    void checkNow();                                     // Check for Updates を押したのと同じ
    const UpdateResult& updateResult() const noexcept { return result; }
    const ProductInfo& productInfo() const noexcept { return info; }
    juce::String versionLine() const;                    // "Version 0.2.0" (+ 種別とコミット)
    juce::String runtimeLine() const;                    // "VST3 · arm64 · macOS 14.5"

    // テスト用
    juce::Rectangle<int> cardBounds() const noexcept { return card; }
    juce::TextButton& closeButton() noexcept { return close; }
    juce::TextButton& checkButton() noexcept { return check; }
    juce::TextButton& copyButton() noexcept { return copy; }
    juce::TextButton& siteButton() noexcept { return site; }
    juce::TextButton& guideButton() noexcept { return guide; }
    juce::TextButton& getButton() noexcept { return get; }
    juce::TextButton& notesButton() noexcept { return notes; }
    juce::TextButton& buyButton() noexcept { return buy; }
    juce::Rectangle<int> editionNotesBounds() const noexcept { return notesArea; }
    juce::Rectangle<int> statusBounds() const noexcept { return statusArea; }
    float editionNotesHeightFor (int width) const;       // 説明を折り返した高さ (行数の上限まで)
    float editionNotesHeightFor (int width, float limit) const;   // 高さの上限 limit に入る行まで
    int shownNotices() const noexcept { return noticesShown; }

private:
    void setResult (const UpdateResult& r);
    void requestClose();

    ProductInfo info;
    LogoPainter logo;
    UpdateChecker checker;
    UpdateResult result;
    juce::TextButton close { "Close" }, check { "Check for Updates" }, copy { "Copy Version Info" }, site { "Product Site" },
        guide { "User Guide" }, get { "Get It" }, notes { "Release Notes" }, buy { "Buy Full Version" };
    juce::Rectangle<int> card, headArea, infoArea, notesArea, noticeArea, statusArea;
    int noticesShown = 0;
    bool copied = false;
};

// 共通のヘッダー (ui/Header.h) を使わない製品用: ロゴと製品名の上に重ねる透明なボタン。ポインターが乗ると薄く明るくなり、
// ツールチップ「About <製品名>」が出る。共通のヘッダーを使う製品は Header::setOnLogoClicked を使う。
class AboutButton final : public juce::Button
{
public:
    explicit AboutButton (const juce::String& productName);
    void paintButton (juce::Graphics&, bool highlighted, bool down) override;
};

// エディターが持つ、About の出し入れ。出ている間は親の全体を覆い、親の大きさに付いていく。
class AboutLauncher final
{
public:
    AboutLauncher() = default;
    ~AboutLauncher() { masterReference.clear(); }
    // 出す (既に出ていれば何もしない)。parent はエディター。
    AboutPanel* show (juce::Component& parent, ProductInfo info, AboutPanel::LogoPainter drawLogo, FetchFunction fetch = fetchHttps);
    void close();
    bool isOpen() const noexcept { return panel != nullptr; }
    AboutPanel* get() const noexcept { return panel.get(); }

private:
    std::unique_ptr<AboutPanel> panel;
    JUCE_DECLARE_WEAK_REFERENCEABLE (AboutLauncher)
};
} // namespace cheebow::audio::ui
