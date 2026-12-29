// SPDX-License-Identifier: AGPL-3.0-or-later
// 製品の情報 (ProductInfo) と、手動のアップデートの確認 (シリーズ共通。Kit D-119)。
//
// - ProductInfo: About の画面と確認が使う、製品とビルドの情報。版・ビルドの種別・コミットは、製品の CMake が作る
//   ヘッダー (cheebow_product_build_info。CheebowBuildInfo.h) から入れる (手で二重に書かない)。
// - 確認は、利用者が About の「Check for Updates」を押したときだけ行う。起動のとき・エディターを開いたときには通信しない。
// - 送るのは HTTPS の GET だけ (製品の ID も、利用者・ライセンス・プリセット・音の情報も送らない。URL は全製品で同じ)。
// - 通信は UpdateChecker の持つスレッドで行う (メッセージスレッドもオーディオスレッドも待たせない)。結果はメッセージスレッドで
//   渡す。UpdateChecker を壊すと、通信を取りやめてスレッドの終わりを待ち、その後はコールバックを呼ばない。
// - 受け取った JSON は、大きさ・形・値を確かめてから使う。通信や内容の失敗を「最新」と表示しない (UpdateState で区別する)。
// - リンクは https で、決めたホストのものだけを開く (isAllowedLink)。
//
// versions.json の形 (schemaVersion 1。scripts/cheebow_versions.py が作る。docs/ABOUT_AND_UPDATES.md):
//   { "schemaVersion": 1, "generated": "2026-12-12",
//     "products": { "<id>": { "name": "…", "version": "0.1.2", "releaseDate": "2026-12-08", "minimumMacOS": "12.0",
//                             "architectures": ["arm64", "x86_64"], "productUrl": "https://…", "downloadUrl": "https://…",
//                             "releaseNotesUrl": "https://…" } } }
// 製品の項目の直下の値 (version・minimumMacOS・architectures・リンク) は、macOS の版の情報。macOS でない環境 (Windows など) は、
// 直下の値を使わない: 製品の項目の "platforms" の中の、自分の環境の項目だけを読む (M11.1-7a、D-165。形は docs/ABOUT_AND_UPDATES.md):
//   "platforms": { "windows": { "version": "…", "releaseDate": "…", "minimumOS": "10.0.19045", "architectures": ["x86_64"],
//                               "downloadUrl": "https://…", "releaseNotesUrl": "https://…" } }
// 自分の環境の項目がなければ「この環境の情報がない」(productMissing) で、Mac の版の案内も、macOS の最低の版の判定もしない。
#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include <atomic>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <vector>

namespace cheebow::audio::ui
{
enum class BuildKind { release, trial, dev };

// "Release" / "Trial" / "Dev" (大文字と小文字は区別しない)。ほかの文字列は Dev (正式版と見間違えない側)。
BuildKind buildKindFromString (const juce::String& text);
juce::String buildKindName (BuildKind kind);

// 販売のエディション (有料の製品。Kit D-144)。ビルドの種別 (BuildKind: 開発・試用・正式) とは別のもの:
// Trial は「開発者の手元用のビルド」、Demo は「販売する製品の体験版」。エディションのない製品 (無料の製品) は none で、表示は今までどおり。
enum class Edition { none, full, demo, pressPreview };

// "Full" / "Demo" / "PressPreview" (ビルドの設定の値。大文字と小文字は区別しない)。ほかの文字列は値なし (呼ぶ側が決める。
// Full と見なさない: 体験版・報道向けを製品版と見間違えない)。
std::optional<Edition> editionFromString (const juce::String& text);
juce::String editionName (Edition edition);    // "Full" / "Demo" / "PressPreview"。none は空
juce::String editionBadge (Edition edition);   // About の印: Demo は "DEMO"、Press Preview は "PRESS PREVIEW"。Full と none は空

struct ThirdPartyNotice
{
    juce::String name;      // 例: "JUCE 8"
    juce::String license;   // 例: "AGPL-3.0"
};

struct ProductInfo
{
    juce::String id;                 // versions.json の製品の ID (小文字。例: "polybrisk")
    juce::String name;               // 表示する製品名
    juce::String version;            // 例: "0.2.0" (CMake の project(VERSION))
    BuildKind kind = BuildKind::dev;
    juce::String commit;             // ビルドを特定する情報 (例: "35ded02"、"35ded02-dirty")。分からなければ空
    juce::String format;             // "VST3" / "AU" / "Standalone" など (formatName)
    juce::String license;            // 例: "AGPL-3.0-or-later"
    juce::String copyright;          // 例: "© 2026 CHEEBOW"
    juce::String productUrl;         // 製品のページ
    juce::String guideUrl;           // ユーザーガイド (なければ空)
    std::vector<ThirdPartyNotice> thirdParty;
    juce::String versionsUrl { "https://cheebow.info/AudioPlugins/versions.json" };

    // ---- エディション (任意。有料の製品だけが入れる。入れなければ今までと同じ表示・コピー・確認) ----
    Edition edition = Edition::none;
    juce::String editionNotes;      // About に出す説明 (Demo の制限、Press Preview の期限など。製品が英語で書く。Full では出さない)
    juce::String editionValidUntil; // Press Preview の使用期限の表示 (例: "2027-03-31 23:59 JST")。Copy Version Info に入る。判定は製品の責務
    juce::String purchaseUrl;       // 購入の案内 (Demo だけ。許可したホストの https のときだけボタンを出す。決まっていなければ空)
    bool updateCheckEnabled = true; // false: Check for Updates を出さず、通信しない (Press Preview は、この値によらず確認しない)
    juce::String updateId;          // versions.json で使う製品の ID (空なら id)。Demo は製品版と別の ID が必須 (例: "<slug>-demo")
};

// 更新の確認に使う versions.json の製品の ID。確認しないとき・決められないときは空:
//   Press Preview、updateCheckEnabled が false、Demo で updateId が空か id と同じ (製品版の情報を体験版の更新にしない)。
juce::String updateIdOf (const ProductInfo& info);
bool updateCheckAllowed (const ProductInfo& info);   // updateIdOf が空でない
// 購入の案内を出すか (Demo で、purchaseUrl が開いてよいリンクのとき)。
bool showsPurchase (const ProductInfo& info);

// 実行中のプラグインの形式の名前。
juce::String formatName (juce::AudioProcessor::WrapperType type);
// 実行中の CPU アーキテクチャ: "arm64"、"x86_64"、Rosetta 2 で動いていれば "x86_64 (Rosetta 2)"。
// 機械の CPU ではなく、このプラグインが動いているプロセスのもの (ビルドのときに決まる。macOS・Windows・ほかの環境で同じ)。
juce::String architectureName();
// アーキテクチャーの名前を、JUCE の JUCE_ARM・JUCE_INTEL・JUCE_64BIT の値から決める (MSVC の _M_X64・_M_ARM64 も JUCE が見る)。
// "arm64" / "x86_64" / "arm" / "x86"。どちらでもなければ "unknown" (テストが直接呼ぶ)。
juce::String architectureFor (bool arm, bool intel, bool is64Bit);
// 表示用の OS の名前と版: "macOS 14.5"、"Windows 11 (10.0.22631)"、"Windows 10 (10.0.19045)"。版が空なら空。
// Windows 11 は、版の数字が 10.0 のままなので、ビルド番号 (22000 以上) で見分ける。
juce::String osText (const juce::String& platform, const juce::String& osVersion);
// 問い合わせ・不具合の報告に貼る文 (製品、版、種別、コミット、形式、アーキテクチャー、OS。エディションのある製品は
// "Edition: <名前>" と、Press Preview の期限)。個人の情報・パス・資格情報は入れない。
juce::String versionInfoText (const ProductInfo& info);

// ---- 版の比較 ----------------------------------------------------------------
// 数字の構成要素 (1〜4 個、点で区切る) と、あればプレリリース ("-beta.1")。"+…" のビルドの情報は比較に使わない。
struct VersionNumber
{
    std::vector<int> numbers;
    juce::StringArray prerelease;   // 空 = 正式な版
};
std::optional<VersionNumber> parseVersion (const juce::String& text);
// a < b なら負、同じなら 0、a > b なら正。足りない数字は 0 (1.2 == 1.2.0)。プレリリースは、同じ数字の正式な版より古い。
int compareVersions (const VersionNumber& a, const VersionNumber& b);

// ---- 確認の結果 --------------------------------------------------------------
enum class UpdateState
{
    notChecked,            // 未確認
    checking,              // 確認中
    upToDate,              // 最新の正式版を使っている
    updateAvailable,       // 新しい版がある
    newerThanRelease,      // 公開されている正式版より新しい (開発中の版・試用版)
    releaseOfThisVersion,  // 試用版・開発版と同じ版の数字の正式版が出ている
    unsupportedSystem,     // 新しい版はあるが、この環境 (OS の版・アーキテクチャー) に対応しない
    networkError,          // 通信できなかった (時間切れを含む)
    invalidData,           // 受け取った情報が正しくない
    productMissing         // この製品の情報がない (macOS でない環境では、その環境の情報がないときも)
};

struct UpdateResult
{
    UpdateState state = UpdateState::notChecked;
    BuildKind kind = BuildKind::dev;             // 使っているビルドの種別 (文面に使う)
    juce::String currentVersion, latestVersion, releaseDate, minimumMacOS;
    juce::String downloadUrl, releaseNotesUrl;   // 開いてよいと確かめたものだけ (そうでなければ空)
    juce::String detail;                         // 失敗の理由 (表示と記録用の短い英語)
    juce::String platform, minimumOS;            // 判定した環境 ("macOS"、"Windows" など) と、その環境の最低の OS の版 (minimumMacOS は macOS のときだけ)
    // unsupportedSystem の理由 (M11.1-7b): OS の版が足りない / このプロセスのアーキテクチャーの版がない。architecture は、判定に使った値。
    // macOS でない環境の文面は、これで理由を言い分ける (CPU が理由のときに、OS の版を理由にしない)。macOS の文面は今までと同じ。
    bool osTooOld = false, architectureUnsupported = false;
    juce::String architecture;
    juce::String message() const;                // 画面に出す 1〜2 行の英語
};

struct SystemInfo
{
    juce::String osVersion;      // 例: "14.5" (macOS の版の数字)、"10.0.22631" (Windows。メジャー.マイナー.ビルド)。取れなければ空
    juce::String architecture;   // 実行中のプロセスの "arm64" / "x86_64" (Rosetta 2 で動いていれば "x86_64")。"unknown" と空は判定に使わない
    juce::String platform { "macOS" };   // "macOS" / "Windows" / "iOS" / "Linux" / "unknown"。書かなければ今までどおり macOS (current() は実際の値)
    static SystemInfo current();
};

// https で、ホストが hosts のどれか、またはそのサブドメインのときだけ true。資格情報 (user@) や制御文字のある URL は false。
juce::StringArray defaultLinkHosts();   // cheebow.info、github.com、booth.pm
bool isAllowedLink (const juce::String& url, const juce::StringArray& hosts = defaultLinkHosts());
// 確かめてから既定のブラウザーで開く。開かなかったら false。
bool openLink (const juce::String& url);

// 受け取った JSON の文字から、結果を決める (通信はしない。テストはここを直接呼ぶ)。
inline constexpr int maxVersionsBytes = 256 * 1024;
UpdateResult evaluateVersions (const juce::String& jsonText, const ProductInfo& info, const SystemInfo& system);

// ---- 通信 --------------------------------------------------------------------
struct FetchResponse
{
    bool ok = false;        // HTTP 200 で、本文を上限の中で読み切った
    juce::String body;
    juce::String error;     // ok でないときの理由
};

// 通信の取りやめ (UpdateChecker が壊れるとき)。fetch は cancelled() を見て早く戻る。
class FetchCancel
{
public:
    bool cancelled() const noexcept { return flag.load(); }
    void setAbort (std::function<void()> abort);   // 待っている通信を止める関数 (fetch が入れて、終わりに空にする)
    void cancel();

private:
    std::atomic<bool> flag { false };
    std::mutex mutex;
    std::function<void()> abortNow;
};

using FetchFunction = std::function<FetchResponse (const juce::String& url, int timeoutMs, int maxBytes, FetchCancel& cancel)>;
// 既定の取得: HTTPS だけ、リダイレクトをたどらない、時間切れ、大きさの上限。
FetchResponse fetchHttps (const juce::String& url, int timeoutMs, int maxBytes, FetchCancel& cancel);

class UpdateChecker final
{
public:
    explicit UpdateChecker (ProductInfo info, FetchFunction fetch = fetchHttps, SystemInfo system = SystemInfo::current());
    ~UpdateChecker();

    // 確認を始める。done はメッセージスレッドで 1 回呼ばれる (この UpdateChecker が壊れた後は呼ばれない)。
    // 確認中にもう一度呼んでも、新しい通信は始めない (false を返す)。
    bool check (std::function<void (const UpdateResult&)> done);
    bool isChecking() const noexcept;

    int timeoutMs = 8000;

private:
    class Worker;
    ProductInfo info;
    FetchFunction fetch;
    SystemInfo system;
    std::unique_ptr<Worker> worker;
    std::shared_ptr<std::atomic<bool>> alive;
};
} // namespace cheebow::audio::ui
