// SPDX-License-Identifier: AGPL-3.0-or-later
// 製品の情報と、手動のアップデートの確認 (ui/UpdateCheck.h。Kit D-119)。
// <windows.h> は、このファイルだけが読み込む (公開のヘッダーには出さない)。OS の版を取るためだけに使う。
#if defined (_WIN32)
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #ifndef WIN32_LEAN_AND_MEAN
  #define WIN32_LEAN_AND_MEAN
 #endif
 #include <windows.h>
#endif

#include "cheebow/audio/ui/UpdateCheck.h"

#include <cheebow/audio/JsonSafety.h>

#if JUCE_MAC
 #include <sys/sysctl.h>
#endif

namespace cheebow::audio::ui
{
namespace
{
bool allDigits (const juce::String& s)
{
    if (s.isEmpty()) return false;
    for (auto c : s)
        if (c < '0' || c > '9') return false;
    return true;
}

bool isIdentifier (const juce::String& s)
{
    if (s.isEmpty()) return false;
    for (auto c : s)
        if (! ((c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '-')) return false;
    return true;
}

#if JUCE_MAC
juce::String sysctlString (const char* name)
{
    char buffer[64] {};
    size_t size = sizeof (buffer) - 1;
    if (::sysctlbyname (name, buffer, &size, nullptr, 0) != 0) return {};
    return juce::String::fromUTF8 (buffer);
}

bool runningUnderRosetta()
{
    int translated = 0;
    size_t size = sizeof (translated);
    return ::sysctlbyname ("sysctl.proc_translated", &translated, &size, nullptr, 0) == 0 && translated == 1;
}
#endif

#if JUCE_WINDOWS
// Windows の版 (メジャー.マイナー.ビルド。例: "10.0.22631")。ntdll の RtlGetVersion は、ホストの互換性の設定 (マニフェスト) に
// 左右されない (GetVersionEx は、ホストによって古い版を返す)。取れなければ空 (最低の版の判定をしない)。
juce::String windowsVersion()
{
    using RtlGetVersionFunction = LONG (WINAPI*) (OSVERSIONINFOW*);
    const auto ntdll = ::GetModuleHandleW (L"ntdll.dll");
    if (ntdll == nullptr) return {};
    const auto function = reinterpret_cast<RtlGetVersionFunction> (reinterpret_cast<void*> (::GetProcAddress (ntdll, "RtlGetVersion")));
    if (function == nullptr) return {};
    OSVERSIONINFOW version {};
    version.dwOSVersionInfoSize = sizeof (version);
    if (function (&version) != 0) return {};
    return juce::String (static_cast<int> (version.dwMajorVersion)) + "." + juce::String (static_cast<int> (version.dwMinorVersion))
           + "." + juce::String (static_cast<int> (version.dwBuildNumber));
}
#endif

// 実行中のプロセスのアーキテクチャー (ビルドのときに決まる)。JUCE のマクロを使う: MSVC の _M_X64・_M_ARM64 も、
// Clang・GCC の __x86_64__・__arm64__・__aarch64__ も、JUCE (juce_TargetPlatform.h) が見ている。
juce::String processArchitecture()
{
   #if JUCE_ARM
    const bool arm = true;
   #else
    const bool arm = false;
   #endif
   #if JUCE_INTEL
    const bool intel = true;
   #else
    const bool intel = false;
   #endif
   #if JUCE_64BIT
    const bool is64Bit = true;
   #else
    const bool is64Bit = false;
   #endif
    return architectureFor (arm, intel, is64Bit);
}

juce::String platformName()
{
   #if JUCE_MAC
    return "macOS";
   #elif JUCE_WINDOWS
    return "Windows";
   #elif JUCE_IOS
    return "iOS";
   #elif JUCE_LINUX
    return "Linux";
   #else
    return "unknown";
   #endif
}

bool isMac (const juce::String& platform) { return platform.isEmpty() || platform == "macOS"; }

bool isDate (const juce::String& s)
{
    if (s.length() != 10 || s[4] != '-' || s[7] != '-') return false;
    return allDigits (s.substring (0, 4)) && allDigits (s.substring (5, 7)) && allDigits (s.substring (8, 10));
}

// JSON の値が文字列で、短く、制御文字がないときだけ返す。
juce::String textOf (const juce::var& v, int maxLength = 300)
{
    if (! v.isString()) return {};
    const auto s = v.toString();
    if (s.length() > maxLength) return {};
    for (auto c : s)
        if (c < 0x20 || c == 0x7f) return {};
    return s;
}

UpdateResult failed (UpdateResult r, UpdateState state, const juce::String& detail)
{
    r.state = state;
    r.detail = detail;
    return r;
}
} // namespace

BuildKind buildKindFromString (const juce::String& text)
{
    if (text.equalsIgnoreCase ("Release")) return BuildKind::release;
    if (text.equalsIgnoreCase ("Trial")) return BuildKind::trial;
    return BuildKind::dev;
}

juce::String buildKindName (BuildKind kind)
{
    switch (kind)
    {
        case BuildKind::release: return "Release";
        case BuildKind::trial:   return "Trial";
        case BuildKind::dev:     break;
    }
    return "Dev";
}

juce::String formatName (juce::AudioProcessor::WrapperType type)
{
    switch (type)
    {
        case juce::AudioProcessor::wrapperType_VST3:       return "VST3";
        case juce::AudioProcessor::wrapperType_AudioUnit:  return "AU";
        case juce::AudioProcessor::wrapperType_AudioUnitv3: return "AUv3";
        case juce::AudioProcessor::wrapperType_Standalone: return "Standalone";
        case juce::AudioProcessor::wrapperType_VST:        return "VST";
        case juce::AudioProcessor::wrapperType_AAX:        return "AAX";
        case juce::AudioProcessor::wrapperType_LV2:        return "LV2";
        case juce::AudioProcessor::wrapperType_Unity:      return "Unity";
        case juce::AudioProcessor::wrapperType_Undefined:  break;
    }
    return "Plug-in";
}

juce::String architectureFor (bool arm, bool intel, bool is64Bit)
{
    if (arm) return is64Bit ? "arm64" : "arm";
    if (intel) return is64Bit ? "x86_64" : "x86";
    return "unknown";
}

juce::String osText (const juce::String& platform, const juce::String& osVersion)
{
    if (osVersion.isEmpty()) return {};
    if (platform == "Windows")
    {
        if (const auto v = parseVersion (osVersion); v.has_value() && v->numbers.size() >= 3 && v->numbers[0] == 10 && v->numbers[1] == 0)
            return juce::String (v->numbers[2] >= 22000 ? "Windows 11 (" : "Windows 10 (") + osVersion + ")";
    }
    return (isMac (platform) ? juce::String ("macOS") : platform) + " " + osVersion;
}

juce::String architectureName()
{
    auto name = processArchitecture();
   #if JUCE_MAC
    if (name == "x86_64" && runningUnderRosetta()) name << " (Rosetta 2)";
   #endif
    return name;
}

std::optional<Edition> editionFromString (const juce::String& text)
{
    const auto t = text.trim();
    if (t.equalsIgnoreCase ("Full")) return Edition::full;
    if (t.equalsIgnoreCase ("Demo")) return Edition::demo;
    if (t.equalsIgnoreCase ("PressPreview")) return Edition::pressPreview;
    return std::nullopt;
}

juce::String editionName (Edition edition)
{
    switch (edition)
    {
        case Edition::full:         return "Full";
        case Edition::demo:         return "Demo";
        case Edition::pressPreview: return "PressPreview";
        case Edition::none:         break;
    }
    return {};
}

juce::String editionBadge (Edition edition)
{
    if (edition == Edition::demo) return "DEMO";
    if (edition == Edition::pressPreview) return "PRESS PREVIEW";
    return {};   // 製品版とエディションのない製品は印を出さない
}

juce::String updateIdOf (const ProductInfo& info)
{
    if (! info.updateCheckEnabled || info.edition == Edition::pressPreview) return {};
    const auto own = info.updateId.trim();
    if (info.edition == Edition::demo)
        return own.isNotEmpty() && own != info.id ? own : juce::String();   // 製品版の ID には決して戻さない
    return own.isNotEmpty() ? own : info.id;
}

bool updateCheckAllowed (const ProductInfo& info) { return updateIdOf (info).isNotEmpty(); }

bool showsPurchase (const ProductInfo& info) { return info.edition == Edition::demo && isAllowedLink (info.purchaseUrl); }

juce::String versionInfoText (const ProductInfo& info)
{
    const auto system = SystemInfo::current();
    juce::String text;
    text << info.name << " " << info.version << " (" << buildKindName (info.kind);
    if (info.commit.isNotEmpty()) text << ", " << info.commit;
    text << ")\n";
    if (info.edition != Edition::none)   // エディションのない製品の文は、今までと同じ
    {
        text << "Edition: " << editionName (info.edition) << "\n";
        if (info.edition == Edition::pressPreview && info.editionValidUntil.isNotEmpty())
            text << "Valid through: " << info.editionValidUntil << "\n";
    }
    text << info.format << ", " << architectureName() << "\n"
         << (system.osVersion.isNotEmpty() ? osText (system.platform, system.osVersion) : system.platform + " unknown") << "\n";
    return text;
}

std::optional<VersionNumber> parseVersion (const juce::String& text)
{
    auto rest = text.trim();
    if (rest.isEmpty() || rest.length() > 64) return std::nullopt;
    if (const int plus = rest.indexOfChar ('+'); plus >= 0)
    {
        const auto build = juce::StringArray::fromTokens (rest.substring (plus + 1), ".", {});
        if (build.isEmpty()) return std::nullopt;
        for (const auto& part : build)
            if (! isIdentifier (part)) return std::nullopt;
        rest = rest.substring (0, plus);
    }
    VersionNumber v;
    if (const int dash = rest.indexOfChar ('-'); dash >= 0)
    {
        v.prerelease = juce::StringArray::fromTokens (rest.substring (dash + 1), ".", {});
        if (v.prerelease.isEmpty()) return std::nullopt;
        for (const auto& part : v.prerelease)
            if (! isIdentifier (part)) return std::nullopt;
        rest = rest.substring (0, dash);
    }
    const auto parts = juce::StringArray::fromTokens (rest, ".", {});
    if (parts.size() < 1 || parts.size() > 4) return std::nullopt;
    for (const auto& part : parts)
    {
        if (! allDigits (part) || part.length() > 6) return std::nullopt;
        v.numbers.push_back (part.getIntValue());
    }
    return v;
}

int compareVersions (const VersionNumber& a, const VersionNumber& b)
{
    const auto count = juce::jmax (a.numbers.size(), b.numbers.size());
    for (size_t i = 0; i < count; ++i)
    {
        const int x = i < a.numbers.size() ? a.numbers[i] : 0;
        const int y = i < b.numbers.size() ? b.numbers[i] : 0;
        if (x != y) return x < y ? -1 : 1;
    }
    if (a.prerelease.isEmpty() || b.prerelease.isEmpty())
        return a.prerelease.isEmpty() == b.prerelease.isEmpty() ? 0 : (a.prerelease.isEmpty() ? 1 : -1);
    for (int i = 0; i < juce::jmax (a.prerelease.size(), b.prerelease.size()); ++i)
    {
        if (i >= a.prerelease.size()) return -1;   // 短い方が古い (1.0.0-beta < 1.0.0-beta.1)
        if (i >= b.prerelease.size()) return 1;
        const auto& x = a.prerelease[i];
        const auto& y = b.prerelease[i];
        const bool xn = allDigits (x), yn = allDigits (y);
        if (xn && yn)
        {
            const auto xv = x.getLargeIntValue(), yv = y.getLargeIntValue();
            if (xv != yv) return xv < yv ? -1 : 1;
        }
        else if (xn != yn)
        {
            return xn ? -1 : 1;   // 数字だけの識別子は、文字を含むものより古い
        }
        else if (const int c = x.compare (y); c != 0)
        {
            return c < 0 ? -1 : 1;
        }
    }
    return 0;
}

SystemInfo SystemInfo::current()
{
    SystemInfo s;
    s.architecture = processArchitecture();
    s.platform = platformName();
   #if JUCE_MAC
    s.osVersion = sysctlString ("kern.osproductversion");
   #elif JUCE_WINDOWS
    s.osVersion = windowsVersion();
   #endif
    return s;
}

juce::StringArray defaultLinkHosts() { return { "cheebow.info", "github.com", "booth.pm" }; }

bool isAllowedLink (const juce::String& url, const juce::StringArray& hosts)
{
    if (url.length() > 400 || ! url.startsWith ("https://")) return false;
    for (auto c : url)
        if (c <= 0x20 || c >= 0x7f || c == '\\' || c == '"' || c == '<' || c == '>' || c == '`') return false;
    const auto afterScheme = url.substring (8);
    auto authority = afterScheme.upToFirstOccurrenceOf ("/", false, false)
                         .upToFirstOccurrenceOf ("?", false, false).upToFirstOccurrenceOf ("#", false, false);
    if (authority.isEmpty() || authority.containsChar ('@') || authority.containsChar (':')) return false;   // 資格情報とポートは受けない
    authority = authority.toLowerCase();
    for (auto c : authority)
        if (! ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '.' || c == '-')) return false;
    for (const auto& host : hosts)
        if (authority == host || authority.endsWith ("." + host)) return true;
    return false;
}

bool openLink (const juce::String& url)
{
    if (! isAllowedLink (url)) return false;
    return juce::URL (url).launchInDefaultBrowser();
}

juce::String UpdateResult::message() const
{
    switch (state)
    {
        case UpdateState::notChecked: return "Not checked yet.";
        case UpdateState::checking:   return "Checking...";
        case UpdateState::upToDate:   return "You have the latest version (" + currentVersion + ").";
        case UpdateState::updateAvailable:
            return "Version " + latestVersion + " is available. You have " + currentVersion + "."
                   + (releaseDate.isNotEmpty() ? " Released " + releaseDate + "." : juce::String());
        case UpdateState::newerThanRelease:
            return "This " + buildKindName (kind).toLowerCase() + " build (" + currentVersion + ") is newer than the latest release ("
                   + latestVersion + ").";
        case UpdateState::releaseOfThisVersion:
            return "The official release of " + latestVersion + " is available. This is a " + buildKindName (kind).toLowerCase() + " build.";
        case UpdateState::unsupportedSystem:
            if (isMac (platform))   // macOS の文面は今までと同じ
                return "Version " + latestVersion + " is available, but it does not support this Mac"
                       + (minimumMacOS.isNotEmpty() ? " (it needs macOS " + minimumMacOS + " or later)." : juce::String ("."));
            {
                // 理由を言い分ける: CPU が理由のときに、満たしている OS の版を理由として出さない (M11.1-7b)。
                // 理由のわからない結果 (手で作ったもの) は、今までどおり最低の OS の版を出す。
                const bool showMinimum = minimumOS.isNotEmpty() && (osTooOld || ! architectureUnsupported);
                juce::StringArray reasons;
                if (showMinimum) reasons.add ("it needs " + osText (platform, minimumOS) + " or later");
                if (architectureUnsupported) reasons.add ("there is no " + (architecture.isNotEmpty() ? architecture : juce::String ("matching")) + " version");
                return "Version " + latestVersion + " is available, but it does not support this " + (platform == "Windows" ? "PC" : "system")
                       + (reasons.isEmpty() ? juce::String (".") : " (" + reasons.joinIntoString (", and ") + ").");
            }
        case UpdateState::networkError: return "Could not check for updates. Check the internet connection and try again.";
        case UpdateState::invalidData:  return "The version information could not be read. Try again later.";
        case UpdateState::productMissing:
            return isMac (platform) ? juce::String ("No version information is published for this product.")
                                    : "No version information is published for this product on " + platform + ".";
    }
    return {};
}

UpdateResult evaluateVersions (const juce::String& jsonText, const ProductInfo& info, const SystemInfo& system)
{
    UpdateResult r;
    r.kind = info.kind;
    r.currentVersion = info.version;
    const bool mac = isMac (system.platform);
    r.platform = mac ? juce::String ("macOS") : system.platform;
    const auto current = parseVersion (info.version);
    if (! current.has_value()) return failed (r, UpdateState::invalidData, "this build has no valid version");

    const auto utf8 = jsonText.toStdString();
    if (utf8.empty() || static_cast<int> (utf8.size()) > maxVersionsBytes) return failed (r, UpdateState::invalidData, "empty or too large");
    if (jsonHasUnsafeNumber (utf8)) return failed (r, UpdateState::invalidData, "unsafe number");
    juce::var root;
    if (juce::JSON::parse (jsonText, root).failed() || root.getDynamicObject() == nullptr) return failed (r, UpdateState::invalidData, "not a JSON object");
    const auto schema = root["schemaVersion"];
    if (! (schema.isInt() || schema.isInt64()) || static_cast<int> (schema) != 1) return failed (r, UpdateState::invalidData, "unknown schemaVersion");
    const auto products = root["products"];
    if (products.getDynamicObject() == nullptr) return failed (r, UpdateState::invalidData, "no products");
    // 製品の ID は更新の確認の ID (Demo は製品版と別。無ければ、ほかの製品・エディションの情報で代えない)
    const auto id = updateIdOf (info);
    if (id.isEmpty()) return failed (r, UpdateState::productMissing, "no update id for this edition");
    if (! products.hasProperty (juce::Identifier (id))) return failed (r, UpdateState::productMissing, "no entry for " + id);
    const auto product = products[juce::Identifier (id)];
    if (product.getDynamicObject() == nullptr) return failed (r, UpdateState::invalidData, "the product entry is not an object");
    // 製品の項目の直下は macOS の版の情報。ほかの環境は "platforms" の自分の項目だけを読み、なければ「情報がない」にする
    // (Mac の版・Mac のダウンロード・macOS の最低の版を、ほかの環境に当てない)。macOS は "platforms" を読まない (今までと同じ結果)。
    auto entry = product;
    if (! mac)
    {
        const auto key = system.platform.toLowerCase();
        const auto platforms = product["platforms"];
        if (platforms.isVoid() || ! isIdentifier (key)) return failed (r, UpdateState::productMissing, "no entry for " + system.platform);
        if (platforms.getDynamicObject() == nullptr) return failed (r, UpdateState::invalidData, "platforms is not an object");
        if (! platforms.hasProperty (juce::Identifier (key))) return failed (r, UpdateState::productMissing, "no entry for " + system.platform);
        entry = platforms[juce::Identifier (key)];
        if (entry.getDynamicObject() == nullptr) return failed (r, UpdateState::invalidData, "the platform entry is not an object");
    }

    const auto latestText = textOf (entry["version"], 64);
    const auto latest = parseVersion (latestText);
    if (! latest.has_value() || ! latest->prerelease.isEmpty()) return failed (r, UpdateState::invalidData, "no valid release version");
    r.latestVersion = latestText.trim();

    if (const auto date = textOf (entry["releaseDate"], 10); isDate (date)) r.releaseDate = date;
    else if (! entry["releaseDate"].isVoid()) return failed (r, UpdateState::invalidData, "bad releaseDate");

    std::optional<VersionNumber> minimum;
    const char* const minimumKey = mac ? "minimumMacOS" : "minimumOS";   // macOS の最低の版は、macOS にだけ当てる
    if (! entry[minimumKey].isVoid())
    {
        const auto text = textOf (entry[minimumKey], 16);
        minimum = parseVersion (text);
        if (! minimum.has_value() || ! minimum->prerelease.isEmpty()) return failed (r, UpdateState::invalidData, juce::String ("bad ") + minimumKey);
        r.minimumOS = text;
        if (mac) r.minimumMacOS = text;
    }
    juce::StringArray architectures;
    if (! entry["architectures"].isVoid())
    {
        const auto* list = entry["architectures"].getArray();
        if (list == nullptr || list->size() > 8) return failed (r, UpdateState::invalidData, "bad architectures");
        for (const auto& a : *list)
        {
            const auto name = textOf (a, 16);
            if (name.isEmpty()) return failed (r, UpdateState::invalidData, "bad architectures");
            architectures.add (name);
        }
    }
    // リンクは、開いてよいと確かめたものだけを残す (そうでないものは捨てる。結果は変えない)
    for (auto [key, target] : { std::pair { "downloadUrl", &r.downloadUrl }, std::pair { "releaseNotesUrl", &r.releaseNotesUrl } })
        if (const auto url = textOf (entry[key], 400); isAllowedLink (url)) *target = url;
    if (r.downloadUrl.isEmpty())
        for (const auto& source : { entry, product })   // 環境の項目になければ、製品のページ (環境の版が公開されているときだけ、ここへ来る)
            if (const auto url = textOf (source["productUrl"], 400); r.downloadUrl.isEmpty() && isAllowedLink (url)) r.downloadUrl = url;

    const int order = compareVersions (*latest, *current);
    if (order < 0)
    {
        r.state = UpdateState::newerThanRelease;
        return r;
    }
    if (order == 0)
    {
        r.state = info.kind == BuildKind::release ? UpdateState::upToDate : UpdateState::releaseOfThisVersion;
        return r;
    }
    if (minimum.has_value())
        if (const auto os = parseVersion (system.osVersion); os.has_value() && compareVersions (*os, *minimum) < 0) r.osTooOld = true;
    // アーキテクチャーが決められない ("unknown"・空) ときは、対応していないと決めつけない
    const bool knownArchitecture = system.architecture.isNotEmpty() && system.architecture != "unknown";
    if (! architectures.isEmpty() && knownArchitecture && ! architectures.contains (system.architecture))
    {
        r.architectureUnsupported = true;
        r.architecture = system.architecture;
    }
    r.state = (r.osTooOld || r.architectureUnsupported) ? UpdateState::unsupportedSystem : UpdateState::updateAvailable;
    return r;
}

// ---- 通信 --------------------------------------------------------------------
void FetchCancel::setAbort (std::function<void()> abort)
{
    const std::lock_guard lock (mutex);
    abortNow = std::move (abort);
}

void FetchCancel::cancel()
{
    flag.store (true);
    const std::lock_guard lock (mutex);
    if (abortNow) abortNow();
}

FetchResponse fetchHttps (const juce::String& url, int timeoutMs, int maxBytes, FetchCancel& cancel)
{
    FetchResponse response;
    if (! url.startsWith ("https://"))
    {
        response.error = "not an https URL";
        return response;
    }
    juce::WebInputStream stream (juce::URL (url), false);
    stream.withConnectionTimeout (timeoutMs)
          .withNumRedirectsToFollow (0)
          .withExtraHeaders ("Accept: application/json\r\nUser-Agent: CheebowAudioPlugins\r\n");
    cancel.setAbort ([&stream] { stream.cancel(); });
    struct Clear
    {
        FetchCancel& c;
        ~Clear() { c.setAbort ({}); }
    } clear { cancel };

    if (cancel.cancelled() || ! stream.connect (nullptr))
    {
        response.error = "could not connect";
        return response;
    }
    if (stream.getStatusCode() != 200)
    {
        response.error = "HTTP status " + juce::String (stream.getStatusCode());
        return response;
    }
    const auto deadline = juce::Time::getMillisecondCounter() + static_cast<juce::uint32> (juce::jmax (1000, timeoutMs));
    juce::MemoryBlock data;
    char buffer[8192];
    while (! stream.isExhausted())
    {
        if (cancel.cancelled() || juce::Time::getMillisecondCounter() > deadline)
        {
            response.error = "timed out";
            return response;
        }
        const int n = stream.read (buffer, static_cast<int> (sizeof (buffer)));
        if (n < 0 || stream.isError())
        {
            response.error = "read error";
            return response;
        }
        if (n == 0) break;
        data.append (buffer, static_cast<size_t> (n));
        if (static_cast<int> (data.getSize()) > maxBytes)
        {
            response.error = "too large";
            return response;
        }
    }
    if (! juce::CharPointer_UTF8::isValidString (static_cast<const char*> (data.getData()), static_cast<int> (data.getSize())))
    {
        response.error = "not UTF-8";
        return response;
    }
    response.body = juce::String::fromUTF8 (static_cast<const char*> (data.getData()), static_cast<int> (data.getSize()));
    response.ok = true;
    return response;
}

class UpdateChecker::Worker final : public juce::Thread
{
public:
    Worker (UpdateChecker& o, std::function<void (const UpdateResult&)> d)
        : juce::Thread ("Cheebow update check"), info (o.info), fetch (o.fetch), system (o.system), timeout (o.timeoutMs),
          alive (o.alive), done (std::move (d)) {}

    void run() override
    {
        FetchResponse response;
        UpdateResult result;
        const bool allowed = updateCheckAllowed (info);   // 確認しないエディション・設定は通信しない (check も始めない。二重の守り)
        if (allowed && fetch) response = fetch (info.versionsUrl, timeout, maxVersionsBytes, cancel);
        else response.error = allowed ? "no fetch function" : "update checks are off for this edition";
        if (! allowed)
        {
            result.kind = info.kind;
            result.currentVersion = info.version;
            result.state = UpdateState::productMissing;
            result.detail = response.error;
        }
        else if (response.ok)
        {
            result = evaluateVersions (response.body, info, system);
        }
        else
        {
            result.kind = info.kind;
            result.currentVersion = info.version;
            result.state = UpdateState::networkError;
            result.detail = response.error;
        }
        finished.store (true);
        if (cancel.cancelled() || threadShouldExit()) return;
        // 結果はメッセージスレッドで渡す。持ち主が壊れていたら渡さない (alive は持ち主のデストラクターが false にする)
        juce::MessageManager::callAsync ([token = alive, callback = done, result] {
            if (token != nullptr && token->load() && callback) callback (result);
        });
    }

    FetchCancel cancel;
    std::atomic<bool> finished { false };

private:
    const ProductInfo info;
    const FetchFunction fetch;
    const SystemInfo system;
    const int timeout;
    const std::shared_ptr<std::atomic<bool>> alive;
    const std::function<void (const UpdateResult&)> done;
};

UpdateChecker::UpdateChecker (ProductInfo i, FetchFunction f, SystemInfo s)
    : info (std::move (i)), fetch (std::move (f)), system (std::move (s)), alive (std::make_shared<std::atomic<bool>> (true)) {}

UpdateChecker::~UpdateChecker()
{
    alive->store (false);
    if (worker != nullptr)
    {
        worker->cancel.cancel();
        worker->stopThread (timeoutMs + 3000);
    }
}

bool UpdateChecker::isChecking() const noexcept { return worker != nullptr && ! worker->finished.load(); }

bool UpdateChecker::check (std::function<void (const UpdateResult&)> done)
{
    if (! updateCheckAllowed (info)) return false;   // 確認しないエディション・設定は、通信を始めない (done も呼ばない)
    if (isChecking()) return false;
    if (worker != nullptr) worker->stopThread (1000);   // 前の確認は終わっている (結果を渡した後)
    worker = std::make_unique<Worker> (*this, std::move (done));
    worker->startThread();
    return true;
}
} // namespace cheebow::audio::ui
