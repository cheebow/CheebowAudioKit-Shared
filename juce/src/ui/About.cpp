// SPDX-License-Identifier: AGPL-3.0-or-later
// About の画面 (ui/About.h。Kit D-119)。
#include "cheebow/audio/ui/About.h"

#include "cheebow/audio/ui/Focus.h"
#include "cheebow/audio/ui/Header.h"

#include <cmath>
#include <limits>

namespace cheebow::audio::ui
{
namespace
{
constexpr int cardWidth = 480;
constexpr int pad = 18;
constexpr int headHeight = 60;
constexpr int infoHeight = 84;     // 4 行
constexpr int rowHeight = 30;
constexpr int noticeTitle = 20;
constexpr int noticeRow = 17;
constexpr int statusHeight = 38;   // 2 行
constexpr int statusLine = 20;     // 確認のない画面 (Press Preview など): コピーの知らせの 1 行だけ
constexpr int notesMaxLines = 6;   // エディションの説明の行数の上限 (それより長い文は製品の側で短くする)
constexpr float notesFontSize = 13.0f;

juce::String kindTag (BuildKind kind)
{
    return kind == BuildKind::release ? juce::String() : buildKindName (kind).toUpperCase();
}

// Check for Updates を出すか: Press Preview と、確認を切った製品は出さない (Demo で ID がなければ、押すと「情報なし」と答える)
bool offersUpdateCheck (const ProductInfo& info)
{
    return info.updateCheckEnabled && info.edition != Edition::pressPreview;
}

// エディションの説明を出すか (Demo と Press Preview だけ。Full とエディションのない製品は出さない)
bool showsEditionNotes (const ProductInfo& info)
{
    return (info.edition == Edition::demo || info.edition == Edition::pressPreview) && info.editionNotes.trim().isNotEmpty();
}

juce::TextLayout notesLayout (const juce::String& text, const Theme& tok, float width)
{
    juce::AttributedString a;
    a.append (text.trim(), tok.font (notesFontSize, false), tok.text);
    a.setLineSpacing (2.0f);
    a.setWordWrap (juce::AttributedString::byWord);
    juce::TextLayout layout;
    layout.createLayout (a, juce::jmax (1.0f, width));
    return layout;
}
} // namespace

AboutPanel::AboutPanel (ProductInfo i, LogoPainter drawLogo, FetchFunction fetch)
    : info (std::move (i)), logo (std::move (drawLogo)), checker (info, std::move (fetch))
{
    allowKeyboardFocus (*this);   // 出ている間は Escape を受ける (フォーカスの見張りが受け皿へ移さない)
    openUrl = [] (const juce::String& url) { return openLink (url); };
    copyText = [] (const juce::String& text) { juce::SystemClipboard::copyTextToClipboard (text); };
    result.kind = info.kind;
    result.currentVersion = info.version;
    setWantsKeyboardFocus (true);
    setTitle ("About " + info.name);
    setInterceptsMouseClicks (true, true);

    for (auto* b : { &close, &check, &copy, &site, &guide, &get, &notes, &buy })
    {
        b->setWantsKeyboardFocus (false);
        addAndMakeVisible (b);
    }
    close.setTooltip ("Close (Esc)");
    check.setTooltip ("Ask cheebow.info for the latest released version. Nothing about you or your sounds is sent.");
    copy.setTooltip ("Copy the version details, to paste into a question or a bug report");
    site.setTooltip (info.productUrl);
    guide.setTooltip (info.guideUrl);
    site.setVisible (isAllowedLink (info.productUrl));
    guide.setVisible (isAllowedLink (info.guideUrl));
    get.setVisible (false);
    notes.setVisible (false);
    check.setVisible (offersUpdateCheck (info));
    // 購入の案内は、更新の案内 (Get It) と分けた、リンクの行のボタン (Demo で、開いてよい URL のときだけ)
    buy.setVisible (showsPurchase (info));
    buy.setTooltip (info.purchaseUrl);

    close.onClick = [this] { requestClose(); };
    check.onClick = [this] { checkNow(); };
    copy.onClick = [this] {
        if (copyText) copyText (versionInfoText (info));
        copied = true;
        repaint (statusArea);
    };
    site.onClick = [this] { if (openUrl) openUrl (info.productUrl); };
    guide.onClick = [this] { if (openUrl) openUrl (info.guideUrl); };
    get.onClick = [this] { if (openUrl && result.downloadUrl.isNotEmpty()) openUrl (result.downloadUrl); };
    notes.onClick = [this] { if (openUrl && result.releaseNotesUrl.isNotEmpty()) openUrl (result.releaseNotesUrl); };
    buy.onClick = [this] { if (openUrl && showsPurchase (info)) openUrl (info.purchaseUrl); };
}

float AboutPanel::editionNotesHeightFor (int width) const { return editionNotesHeightFor (width, std::numeric_limits<float>::max()); }

float AboutPanel::editionNotesHeightFor (int width, float limit) const
{
    if (! showsEditionNotes (info)) return 0.0f;
    const auto& tok = themeOf (*this);
    const auto layout = notesLayout (info.editionNotes, tok, static_cast<float> (width));
    // 行の単位で、上限の行数と高さに入るだけ (小さいエディターでは行を減らして、ボタンと結果の欄を欠けさせない)
    float height = 0.0f;
    for (int i = 0; i < juce::jmin (layout.getNumLines(), notesMaxLines); ++i)
    {
        const auto& line = layout.getLine (i);
        const float next = height + line.ascent + line.descent + line.leading + 2.0f;
        if (std::ceil (next) > limit) break;
        height = next;
    }
    return std::ceil (height);
}

AboutPanel::~AboutPanel() = default;

juce::String AboutPanel::versionLine() const
{
    juce::String line = "Version " + info.version;
    if (info.kind != BuildKind::release)
    {
        line << "  " << buildKindName (info.kind) << " build";
        if (info.commit.isNotEmpty()) line << "  " << info.commit;
    }
    return line;
}

juce::String AboutPanel::runtimeLine() const
{
    juce::String line = info.format + juce::String::fromUTF8 (" \xc2\xb7 ") + architectureName();
    const auto system = SystemInfo::current();
    if (const auto os = osText (system.platform, system.osVersion); os.isNotEmpty()) line << juce::String::fromUTF8 (" \xc2\xb7 ") << os;
    return line;
}

void AboutPanel::requestClose()
{
    if (onClose == nullptr) return;
    const auto callback = onClose;   // 呼んだ先がこの部品を壊しても、実行中の関数は残る
    callback();
}

void AboutPanel::checkNow()
{
    if (! offersUpdateCheck (info) || checker.isChecking()) return;   // Press Preview・確認を切った製品は通信しない
    if (! updateCheckAllowed (info))
    {
        // Demo で更新の確認の ID がない: 製品版の情報で代えず、通信もしない
        UpdateResult missing = result;
        missing.state = UpdateState::productMissing;
        missing.detail = "no update id for this edition";
        setResult (missing);
        return;
    }
    copied = false;
    UpdateResult checking = result;
    checking.state = UpdateState::checking;
    setResult (checking);
    juce::Component::SafePointer<AboutPanel> safe (this);
    checker.check ([safe] (const UpdateResult& r) {
        if (safe != nullptr) safe->setResult (r);
    });
}

void AboutPanel::setResult (const UpdateResult& r)
{
    result = r;
    check.setEnabled (r.state != UpdateState::checking && offersUpdateCheck (info));
    const bool offer = r.state == UpdateState::updateAvailable || r.state == UpdateState::releaseOfThisVersion
                       || r.state == UpdateState::unsupportedSystem;
    get.setVisible (offer && r.downloadUrl.isNotEmpty());
    notes.setVisible (offer && r.releaseNotesUrl.isNotEmpty());
    get.setTooltip (r.downloadUrl);
    notes.setTooltip (r.releaseNotesUrl);
    resized();
    repaint();
}

void AboutPanel::parentHierarchyChanged() { parentSizeChanged(); }

void AboutPanel::parentSizeChanged()
{
    if (auto* p = getParentComponent()) setBounds (p->getLocalBounds());
}

void AboutPanel::resized()
{
    const auto area = getLocalBounds().reduced (10);
    const int width = juce::jmin (cardWidth, area.getWidth());
    const int notices = static_cast<int> (info.thirdParty.size());
    // リンクの行は、出すリンクがあるときだけ (どちらもない製品で、空いた行を残さない。M5.1)
    const bool anyLink = site.isVisible() || guide.isVisible() || buy.isVisible();
    const int linksHeight = anyLink ? 6 + rowHeight + 10 : 8;
    // 確認の行と結果の 2 行は、確認を出すときだけ (出さないときは、コピーの知らせの 1 行)
    const bool offers = check.isVisible();
    const int updateBlock = offers ? 12 + rowHeight + 4 + statusHeight : 6 + statusLine;
    const int baseHeight = pad + headHeight + 8 + infoHeight + linksHeight + updateBlock + 4 + rowHeight + pad;
    // エディションの説明 (折り返した高さ。上限の行数と、残りの高さに入る行まで)
    // (第三者のライブラリーの見出しは残す: 一覧の行は高さが足りなければ減るが、見出しと「残りは製品のページ」は出す)
    const int noticeMinimum = notices > 0 ? noticeTitle + 4 : 0;
    const int notesHeight = static_cast<int> (editionNotesHeightFor (width - 2 * pad, static_cast<float> (area.getHeight() - baseHeight - noticeMinimum - 8)));
    const int notesBlock = notesHeight > 0 ? 8 + notesHeight : 0;
    const int fixedHeight = baseHeight + notesBlock;
    // ライブラリーの一覧は 2 列。高さが足りなければ、入るだけ出す (残りは製品のページ)
    const int rowsWanted = (notices + 1) / 2;
    const int spare = area.getHeight() - fixedHeight - (notices > 0 ? noticeTitle + 4 : 0);
    const int rows = notices > 0 ? juce::jlimit (0, rowsWanted, spare / noticeRow) : 0;
    noticesShown = juce::jmin (notices, rows * 2);
    const int noticeHeight = notices > 0 ? noticeTitle + rows * noticeRow + 4 : 0;
    const int height = juce::jmin (area.getHeight(), fixedHeight + noticeHeight);
    card = area.withSizeKeepingCentre (width, height);

    auto r = card.reduced (pad);
    headArea = r.removeFromTop (headHeight);
    r.removeFromTop (8);
    infoArea = r.removeFromTop (infoHeight);
    notesArea = {};
    if (notesHeight > 0)
    {
        r.removeFromTop (8);
        notesArea = r.removeFromTop (notesHeight);
    }
    if (anyLink)
    {
        r.removeFromTop (6);
        auto links = r.removeFromTop (rowHeight);
        for (auto* b : { &site, &guide })   // 出すものだけを左から詰める
            if (b->isVisible()) { b->setBounds (links.removeFromLeft (118)); links.removeFromLeft (8); }
        if (buy.isVisible()) buy.setBounds (links.removeFromLeft (juce::jmin (150, links.getWidth())));
        r.removeFromTop (10);
    }
    else
        r.removeFromTop (linksHeight);
    noticeArea = r.removeFromTop (noticeHeight);
    if (offers)
    {
        r.removeFromTop (12);
        auto update = r.removeFromTop (rowHeight);
        check.setBounds (update.removeFromLeft (150));
        update.removeFromLeft (8);
        if (get.isVisible()) { get.setBounds (update.removeFromLeft (72)); update.removeFromLeft (6); }
        if (notes.isVisible()) notes.setBounds (update.removeFromLeft (112));
        r.removeFromTop (4);
        statusArea = r.removeFromTop (statusHeight);
    }
    else
    {
        check.setBounds ({});
        r.removeFromTop (6);
        statusArea = r.removeFromTop (statusLine);
    }
    auto bottom = card.reduced (pad).removeFromBottom (rowHeight);
    close.setBounds (bottom.removeFromRight (84));
    copy.setBounds (bottom.removeFromLeft (150));
}

void AboutPanel::paint (juce::Graphics& g)
{
    const auto& tok = themeOf (*this);
    g.fillAll (juce::Colours::black.withAlpha (0.6f));
    const auto box = card.toFloat();
    g.setColour (tok.panel);
    g.fillRoundedRectangle (box, tok.controlRadius + 4.0f);
    g.setColour (tok.outline);
    g.drawRoundedRectangle (box.reduced (0.5f), tok.controlRadius + 4.0f, 1.0f);

    // ロゴ、製品名、シリーズ名
    auto head = headArea;
    const auto mark = head.removeFromLeft (headHeight).toFloat().reduced (2.0f);
    if (logo != nullptr)
    {
        logo (g, mark, tok);
    }
    else
    {
        drawLogoTile (g, mark, tok);
        g.setGradientFill (juce::ColourGradient (tok.accentGradientStart, mark.getX(), mark.getY(), tok.accentPartner, mark.getRight(), mark.getBottom(), false));
        g.setFont (tok.font (mark.getHeight() * 0.6f, true));
        g.drawText (info.name.substring (0, 1).toUpperCase(), mark, juce::Justification::centred);
    }
    head.removeFromLeft (14);
    const auto nameFont = tok.font (26.0f, true);
    const auto nameRow = head.removeFromTop (36);
    const auto nameWidth = static_cast<float> (juce::GlyphArrangement::getStringWidthInt (nameFont, info.name));
    g.setGradientFill (juce::ColourGradient (tok.accentGradientStart, static_cast<float> (nameRow.getX()), 0.0f, tok.accentPartner,
                                             static_cast<float> (nameRow.getX()) + nameWidth, 0.0f, false));
    g.setFont (nameFont);
    g.drawText (info.name, nameRow, juce::Justification::centredLeft);
    float tagX = static_cast<float> (nameRow.getX()) + nameWidth + 10.0f;
    const auto tagFont = tok.font (11.0f, true);
    auto drawTag = [&] (const juce::String& tag, juce::Colour fill, juce::Colour ink) {
        const float w = static_cast<float> (juce::GlyphArrangement::getStringWidthInt (tagFont, tag)) + 14.0f;
        const juce::Rectangle<float> badge (tagX, static_cast<float> (nameRow.getCentreY()) - 9.0f, w, 18.0f);
        g.setColour (fill);
        g.fillRoundedRectangle (badge, 4.0f);
        g.setColour (ink);
        g.setFont (tagFont);
        g.drawText (tag, badge, juce::Justification::centred);
        tagX += w + 6.0f;
    };
    // 試用版・開発版の印 (正式版と見間違えない)
    if (const auto tag = kindTag (info.kind); tag.isNotEmpty()) drawTag (tag, tok.devTag, juce::Colours::white);
    // エディションの印 (Demo・Press Preview。ビルドの種別の印とは別の色: 製品のアクセントとその上の文字の色)
    if (const auto tag = editionBadge (info.edition); tag.isNotEmpty()) drawTag (tag, tok.accent, tok.onAccent);
    g.setColour (tok.textSecondary);
    g.setFont (tok.font (13.0f, false));
    g.drawText ("CHEEBOW Audio Plugins", head, juce::Justification::topLeft);

    // 版、実行の形、ライセンス、Copyright
    auto lines = infoArea;
    g.setColour (tok.text);
    g.setFont (tok.font (14.5f, true));
    g.drawText (versionLine(), lines.removeFromTop (22), juce::Justification::centredLeft);
    g.setColour (tok.textSecondary);
    g.setFont (tok.font (13.0f, false));
    g.drawText (runtimeLine(), lines.removeFromTop (20), juce::Justification::centredLeft);
    g.drawText ("License: " + info.license, lines.removeFromTop (20), juce::Justification::centredLeft);
    g.drawText (info.copyright, lines.removeFromTop (20), juce::Justification::centredLeft);

    // エディションの説明 (製品が渡した文。折り返し、上限の行数まで)
    if (! notesArea.isEmpty())
    {
        g.saveState();
        g.reduceClipRegion (notesArea);
        notesLayout (info.editionNotes, tok, static_cast<float> (notesArea.getWidth())).draw (g, notesArea.toFloat());
        g.restoreState();
    }

    // 使っているライブラリー
    if (! noticeArea.isEmpty())
    {
        auto list = noticeArea;
        g.setColour (tok.textSecondary);
        g.setFont (tok.font (11.5f, true));
        const int hidden = static_cast<int> (info.thirdParty.size()) - noticesShown;
        g.drawText (hidden > 0 ? "THIRD-PARTY SOFTWARE (" + juce::String (hidden) + " more on the product site)" : juce::String ("THIRD-PARTY SOFTWARE"),
                    list.removeFromTop (noticeTitle), juce::Justification::centredLeft);
        g.setFont (tok.font (12.0f, false));
        const int column = list.getWidth() / 2;
        for (int i = 0; i < noticesShown; ++i)
        {
            const auto& n = info.thirdParty[static_cast<size_t> (i)];
            const juce::Rectangle<int> cell (list.getX() + (i % 2) * column, list.getY() + (i / 2) * noticeRow, column - 8, noticeRow);
            g.drawText (n.name + juce::String::fromUTF8 (" \xe2\x80\x94 ") + n.license, cell, juce::Justification::centredLeft, true);
        }
    }

    // アップデートの確認の結果 (失敗は警告の色。「最新」と区別する)
    g.setColour (tok.outline);
    g.fillRect (card.getX() + pad, (check.isVisible() ? check.getY() : statusArea.getY()) - 7, card.getWidth() - 2 * pad, 1);
    const bool problem = result.state == UpdateState::networkError || result.state == UpdateState::invalidData
                         || result.state == UpdateState::productMissing || result.state == UpdateState::unsupportedSystem;
    const bool news = result.state == UpdateState::updateAvailable || result.state == UpdateState::releaseOfThisVersion;
    g.setColour (problem ? tok.meterHigh : (news ? tok.accent : tok.textSecondary));
    g.setFont (tok.font (13.0f, news));
    const auto idle = check.isVisible() ? juce::String ("Updates are checked only when you press the button.") : juce::String();
    const auto status = copied && result.state == UpdateState::notChecked ? juce::String ("Version info copied.")
                        : (result.state == UpdateState::notChecked ? idle : result.message());
    g.drawFittedText (status, statusArea, juce::Justification::topLeft, check.isVisible() ? 2 : 1, 0.9f);
}

bool AboutPanel::keyPressed (const juce::KeyPress& key)
{
    if (key == juce::KeyPress::escapeKey)
    {
        requestClose();
        return true;
    }
    return false;  // Escape のほかのキーは、これまでどおりホストのもの (再生・停止など)
}

void AboutPanel::mouseDown (const juce::MouseEvent& e)
{
    if (! card.contains (e.getPosition())) requestClose();
}

AboutButton::AboutButton (const juce::String& productName) : juce::Button ("About " + productName)
{
    setWantsKeyboardFocus (false);
    setMouseCursor (juce::MouseCursor::PointingHandCursor);
    setTooltip ("About " + productName);
    setTitle ("About " + productName);
}

void AboutButton::paintButton (juce::Graphics& g, bool highlighted, bool down)
{
    if (! highlighted && ! down) return;
    const auto& tok = themeOf (*this);
    g.setColour (tok.text.withAlpha (down ? 0.12f : 0.07f));
    g.fillRoundedRectangle (getLocalBounds().toFloat(), tok.controlRadius);
}

AboutPanel* AboutLauncher::show (juce::Component& parent, ProductInfo info, AboutPanel::LogoPainter drawLogo, FetchFunction fetch)
{
    if (panel != nullptr) return panel.get();
    panel = std::make_unique<AboutPanel> (std::move (info), std::move (drawLogo), std::move (fetch));
    juce::WeakReference<AboutLauncher> weak (this);
    panel->onClose = [weak] { if (weak != nullptr) weak->close(); };
    parent.addAndMakeVisible (*panel);
    panel->setBounds (parent.getLocalBounds());
    panel->toFront (false);
    if (panel->isShowing()) panel->grabKeyboardFocus();
    return panel.get();
}

void AboutLauncher::close() { panel.reset(); }
} // namespace cheebow::audio::ui
