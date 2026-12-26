// SPDX-License-Identifier: AGPL-3.0-or-later
// SafeFile / FileStamp / RegularFileReader / FolderLock の Windows の実装 (M11.1-3b、D-158)。
// 契約は docs/WINDOWS_FILE_CONTRACT.md、公開の説明は cheebow/audio/SafeFile.h と FolderLock.h。POSIX の実装は SafeFile.cpp
// (どの OS でも同じ部分: toString (Status / Stage)、contentHash、FileStamp::matches、fileNameIsUsableOnWindows もそこにある)。
// 失敗の注入口は CHEEBOW_AUDIO_FILE_FAULTS=1 のときだけコンパイルされる (testing/core/include/cheebow/testing/FileFaults.h)。
//
// 方式 (どれも、失敗したら既存のファイルは元のまま):
//   パス       UTF-8 -> UTF-16 (不正な UTF-8 は断る)。要素ごとに名前を検査してから、絶対パスにして "\\?\" を付ける
//              (長いパス。検査の後なので、予約の名前や終わりのピリオドを Windows が黙って別の名前に読み替えない)。
//   一時ファイル CreateFileW (CREATE_NEW)。消すのは、開いたハンドルで識別 (ボリュームの通し番号と 128 ビットの ID) を確かめたものだけ。
//              削除は名前ではなくハンドルに対して行う (確かめてから消すまでの間に名前が差し替えられても、他人のファイルを消さない)。
//   公開       一時ファイルを開き、識別を確かめ、そのハンドルの名前を変える (FileRenameInfoEx、POSIX の意味論。使えなければ
//              FileRenameInfo)。コピー、MOVEFILE_COPY_ALLOWED、ReplaceFile、先に消してから移す方式は使わない。
//              読み取り専用の属性を無視する指定 (FILE_RENAME_IGNORE_READONLY_ATTRIBUTE) は付けない。
//   共有違反   名前の変更と削除は、共有違反の間だけ、同じ操作を合計 0.5 秒まで試し直す (回数の上限あり。方式は変えない)。
//   ロック     LockFileEx (排他、待たない) を 2 ms ごとに試す。鍵ファイルは先頭の 1 バイト。publishReplacing の対象は、ファイルの
//              終わりよりずっと先の 1 バイト (強制のロックが、ほかのソフトの読み書きを止めないように)。
//
// <windows.h> は、このファイルだけが読み込む (公開のヘッダーには出さない)。
#if defined(_WIN32)

// 失敗の注入のフックは、製品のビルドでは定数を返す関数になる。それを条件に使う箇所への「条件式が定数」の警告は要らない
#if defined(_MSC_VER)
 #pragma warning(disable : 4127)
#endif

#include "cheebow/audio/FolderLock.h"
#include "cheebow/audio/SafeFile.h"

#ifndef WIN32_LEAN_AND_MEAN
 #define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
 #define NOMINMAX
#endif
#include <windows.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <random>
#include <thread>
#include <utility>
#include <vector>

#if CHEEBOW_AUDIO_FILE_FAULTS
 #include <cheebow/testing/FileFaults.h>
#endif

namespace cheebow::audio::files
{
// ============================================================================ 注入口 (テストのビルドだけ)
namespace
{
#if CHEEBOW_AUDIO_FILE_FAULTS
testing::FileFaults& faults() { return testing::fileFaults(); }
DWORD injectedCreateError() { return static_cast<DWORD> (faults().createTemporaryError.load()); }
int injectedCollisions() { return faults().temporaryNameCollisions.load(); }
std::int64_t injectedWriteLimit() { return faults().failWriteAfterBytes.load(); }
int injectedMaxPerWrite() { return faults().maxBytesPerWrite.load(); }
bool injectedSyncFailure() { return faults().failSync.load(); }
bool injectedCloseFailure() { return faults().failClose.load(); }
bool injectedPublishFailure() { return faults().failPublish.load(); }
bool injectedNoExclusiveRename() { return faults().noExclusiveRename.load(); }
DWORD injectedLockError() { return static_cast<DWORD> (faults().lockError.load()); }
// 名前を与える操作の最初の N 回を、共有違反にする (1 回呼ぶごとに 1 つ減る)
bool injectedPublishSharingViolation()
{
    int left = faults().publishSharingViolations.load();
    while (left > 0)
        if (faults().publishSharingViolations.compare_exchange_weak (left, left - 1)) return true;
    return false;
}
void hookBeforeReservedMove() { if (faults().beforeReservedMove) faults().beforeReservedMove(); }
void hookBeforeReplace() { if (faults().beforeReplace) faults().beforeReplace(); }
void hookBeforeDiscard (const std::string& path) { if (faults().beforeDiscard) faults().beforeDiscard (path); }
#else
constexpr DWORD injectedCreateError() { return 0; }
constexpr std::int64_t injectedWriteLimit() { return -1; }
constexpr int injectedMaxPerWrite() { return 0; }
constexpr bool injectedSyncFailure() { return false; }
constexpr bool injectedCloseFailure() { return false; }
constexpr bool injectedPublishFailure() { return false; }
constexpr bool injectedNoExclusiveRename() { return false; }
constexpr DWORD injectedLockError() { return 0; }
constexpr bool injectedPublishSharingViolation() { return false; }
void hookBeforeReservedMove() {}
void hookBeforeReplace() {}
void hookBeforeDiscard (const std::string&) {}
#endif
} // namespace

#if CHEEBOW_AUDIO_FILE_FAULTS
namespace testing
{
FileFaults& fileFaults()
{
    static FileFaults instance;
    return instance;
}

void FileFaults::reset()
{
    createTemporaryError = 0;
    temporaryNameCollisions = 0;
    failWriteAfterBytes = -1;
    maxBytesPerWrite = 0;
    failSync = false;
    failClose = false;
    failPublish = false;
    noExclusiveRename = false;
    noHardLinks = false;
    failUnlinkAfterLink = false;
    lockError = 0;
    publishSharingViolations = 0;
    beforeReservedMove = nullptr;
    beforeReplace = nullptr;
    beforeDiscard = nullptr;
}
} // namespace testing
#endif

// ============================================================================ 共通の小道具
namespace
{
// SDK の版や _WIN32_WINNT の指定 (製品の側で決まる) に左右されないように、Windows 10 1607 以降の値をここに書く
constexpr int fileIdInfoClass = 18;          // FileIdInfo
constexpr int fileDispositionInfoExClass = 21; // FileDispositionInfoEx
constexpr int fileRenameInfoExClass = 22;      // FileRenameInfoEx
constexpr DWORD renameReplaceIfExists = 0x1;   // FILE_RENAME_FLAG_REPLACE_IF_EXISTS
constexpr DWORD renamePosixSemantics = 0x2;    // FILE_RENAME_FLAG_POSIX_SEMANTICS
constexpr DWORD dispositionDelete = 0x1;       // FILE_DISPOSITION_FLAG_DELETE
constexpr DWORD dispositionPosixSemantics = 0x2; // FILE_DISPOSITION_FLAG_POSIX_SEMANTICS
constexpr DWORD reparseTagNameSurrogate = 0x20000000; // IsReparseTagNameSurrogate: シンボリックリンク、ジャンクションなど
constexpr DWORD shareAll = FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE;

struct IdInfo // FILE_ID_INFO
{
    ULONGLONG volumeSerialNumber;
    BYTE fileId[16];
};

struct RenameInfo // FILE_RENAME_INFO (先頭は、FileRenameInfo では BOOLEAN ReplaceIfExists、FileRenameInfoEx では DWORD Flags)
{
    DWORD flags;
    HANDLE rootDirectory;
    DWORD fileNameLength;
    WCHAR fileName[1];
};

Result success() { return { Status::ok, Stage::none, 0, {} }; }

// 英語の説明があれば足す (日本語の Windows でも、製品の文面を英語にそろえる。なければ番号だけ)
Result make (Status status, Stage stage, DWORD error, std::string message)
{
    if (error != 0)
    {
        message += " (Windows error " + std::to_string (error);
        char text[256];
        const DWORD length = ::FormatMessageA (FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS | FORMAT_MESSAGE_MAX_WIDTH_MASK, nullptr, error,
                                               MAKELANGID (LANG_ENGLISH, SUBLANG_ENGLISH_US), text, static_cast<DWORD> (sizeof (text)), nullptr);
        if (length > 0)
        {
            std::string description (text, length);
            while (! description.empty() && (description.back() == ' ' || description.back() == '\r' || description.back() == '\n')) description.pop_back();
            if (! description.empty()) message += ": " + description;
        }
        message += ")";
    }
    return { status, stage, static_cast<int> (error), std::move (message) };
}

bool isSeparator (char c) noexcept { return c == '/' || c == '\\'; }

std::string nameOf (const std::string& path)
{
    const auto slash = path.find_last_of ("/\\");
    return slash == std::string::npos ? path : path.substr (slash + 1);
}

// path のフォルダーの部分を、最後の区切りを含めて返す (区切りがなければ空: 今のフォルダー)。名前を足せば、同じフォルダーのパスになる
std::string folderPrefixOf (const std::string& path)
{
    const auto slash = path.find_last_of ("/\\");
    return slash == std::string::npos ? std::string() : path.substr (0, slash + 1);
}

// 表示用のフォルダー
std::string folderOf (const std::string& path)
{
    const auto slash = path.find_last_of ("/\\");
    return slash == std::string::npos ? std::string (".") : (slash == 0 ? path.substr (0, 1) : path.substr (0, slash));
}

bool isNotFound (DWORD error) noexcept { return error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND; }
bool isAlreadyThere (DWORD error) noexcept { return error == ERROR_ALREADY_EXISTS || error == ERROR_FILE_EXISTS; }
// その操作を、このファイルシステムが持たない
bool isNotProvided (DWORD error) noexcept { return error == ERROR_NOT_SUPPORTED || error == ERROR_INVALID_FUNCTION; }

// ---------------------------------------------------------------------------- パス
struct NativePath
{
    std::wstring wide; // "\\?\" で始まる絶対パス
    DWORD error = 0;
    bool device = false; // 断った理由が、デバイスの名前 (NUL、CON など) や、デバイスの名前空間 ("\\.\")
    bool ok() const noexcept { return error == 0; }
};

// 予約の名前だけが理由で使えない要素か ("NUL"、"con.txt")
bool isDeviceName (std::string_view component)
{
    return ! fileNameIsUsableOnWindows (component) && fileNameIsUsableOnWindows ("x" + std::string (component));
}

// UTF-8 のパスを、W 系の API へ渡す形にする。何も開かない。
//   - 不正な UTF-8 は断る (置き換え文字にしない: 別の名前のファイルを扱わないため)。
//   - 各要素を fileNameIsUsableOnWindows で検査する ("." と ".." は、パスの中では使える)。予約の名前、使えない文字、
//     終わりの空白とピリオドは、Windows が黙って別の名前やデバイスに読み替えるので、ここで断る。
//   - 絶対パスにして "\\?\" (UNC は "\\?\UNC\") を付ける: 260 文字を超えるパスを扱える。
NativePath nativePath (const std::string& utf8)
{
    NativePath result;
    const auto refuse = [&result] (DWORD error, bool device = false) { result.error = error; result.device = device; return result; };
    if (utf8.empty() || utf8.find ('\0') != std::string::npos) return refuse (ERROR_INVALID_NAME);

    std::string_view rest = utf8;
    const auto startsWith = [&rest] (std::string_view prefix) { return rest.substr (0, prefix.size()) == prefix; };
    if (rest.size() >= 4 && isSeparator (rest[0]) && isSeparator (rest[1]) && rest[2] == '.' && isSeparator (rest[3]))
        return refuse (ERROR_INVALID_NAME, true); // デバイスの名前空間
    const bool verbatim = startsWith ("\\\\?\\");
    if (verbatim)
    {
        rest.remove_prefix (4);
        if (startsWith ("UNC\\")) rest.remove_prefix (4);
        else if (rest.size() >= 2 && rest[1] == ':') rest.remove_prefix (2);
    }
    else if (rest.size() >= 2 && rest[1] == ':' && ((rest[0] >= 'A' && rest[0] <= 'Z') || (rest[0] >= 'a' && rest[0] <= 'z')))
        rest.remove_prefix (2); // ドライブ
    while (! rest.empty())
    {
        std::size_t end = 0;
        while (end < rest.size() && ! isSeparator (rest[end])) ++end;
        const auto component = rest.substr (0, end);
        rest.remove_prefix (end < rest.size() ? end + 1 : end);
        if (component.empty()) continue;
        if (component == "." || component == "..")
        {
            if (verbatim) return refuse (ERROR_INVALID_NAME); // "\\?\" の中では解釈されない
            continue;
        }
        if (! fileNameIsUsableOnWindows (component)) return refuse (ERROR_INVALID_NAME, isDeviceName (component));
    }

    const int needed = ::MultiByteToWideChar (CP_UTF8, MB_ERR_INVALID_CHARS, utf8.data(), static_cast<int> (utf8.size()), nullptr, 0);
    if (needed <= 0) return refuse (ERROR_NO_UNICODE_TRANSLATION);
    std::wstring wide (static_cast<std::size_t> (needed), L'\0');
    if (::MultiByteToWideChar (CP_UTF8, MB_ERR_INVALID_CHARS, utf8.data(), static_cast<int> (utf8.size()), wide.data(), needed) != needed)
        return refuse (ERROR_NO_UNICODE_TRANSLATION);
    if (verbatim)
    {
        result.wide = std::move (wide);
        return result;
    }
    std::replace (wide.begin(), wide.end(), L'/', L'\\');
    std::wstring full (512, L'\0');
    for (;;)
    {
        const DWORD length = ::GetFullPathNameW (wide.c_str(), static_cast<DWORD> (full.size()), full.data(), nullptr);
        if (length == 0) return refuse (::GetLastError());
        if (length < full.size())
        {
            full.resize (length);
            break;
        }
        full.assign (static_cast<std::size_t> (length) + 1, L'\0');
    }
    if (full.rfind (L"\\\\.\\", 0) == 0) return refuse (ERROR_INVALID_NAME, true);
    if (full.rfind (L"\\\\?\\", 0) == 0) result.wide = std::move (full);
    else if (full.rfind (L"\\\\", 0) == 0) result.wide = L"\\\\?\\UNC\\" + full.substr (2);
    else result.wide = L"\\\\?\\" + full;
    return result;
}

// ---------------------------------------------------------------------------- ハンドル (RAII)
class Handle
{
public:
    Handle() = default;
    explicit Handle (HANDLE h) noexcept : handle (h) {}
    ~Handle() { reset(); }
    Handle (Handle&& other) noexcept : handle (other.release()) {}
    Handle& operator= (Handle&& other) noexcept
    {
        if (this != &other)
        {
            reset();
            handle = other.release();
        }
        return *this;
    }
    Handle (const Handle&) = delete;
    Handle& operator= (const Handle&) = delete;

    bool valid() const noexcept { return handle != INVALID_HANDLE_VALUE && handle != nullptr; }
    HANDLE get() const noexcept { return handle; }
    HANDLE release() noexcept { return std::exchange (handle, INVALID_HANDLE_VALUE); }
    void reset() noexcept
    {
        if (valid()) ::CloseHandle (handle);
        handle = INVALID_HANDLE_VALUE;
    }

private:
    HANDLE handle = INVALID_HANDLE_VALUE;
};

// 公開のクラスの非公開のメンバー (detail::NativeFileHandle = std::intptr_t) との行き来。-1 は INVALID_HANDLE_VALUE
HANDLE asHandle (std::intptr_t value) noexcept { return reinterpret_cast<HANDLE> (value); }
std::intptr_t asNumber (HANDLE handle) noexcept { return reinterpret_cast<std::intptr_t> (handle); }

// ---------------------------------------------------------------------------- 識別と情報
struct Identity
{
    std::uint64_t volume = 0, low = 0, high = 0;
    bool known = false;
    bool sameAs (const Identity& other) const noexcept { return known && other.known && volume == other.volume && low == other.low && high == other.high; }
};

struct FileInfo
{
    bool ok = false;
    DWORD error = 0;
    Identity identity;
    DWORD attributes = 0, reparseTag = 0;
    bool directory = false;
    std::int64_t size = 0, modifiedSeconds = 0, modifiedNanoseconds = 0;
    bool isLink() const noexcept { return (attributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0 && (reparseTag & reparseTagNameSurrogate) != 0; }
    bool isReparsePoint() const noexcept { return (attributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0; }
};

// 開いたファイルそのものの情報。識別は FILE_ID_INFO (通し番号 64 ビット、ID 128 ビット)。取れないファイルシステムでは
// BY_HANDLE_FILE_INFORMATION (32 ビットと 64 ビット)。どちらも取れなければ、失敗 (識別できないものを、同じとも違うとも言わない)。
FileInfo infoOf (HANDLE handle) noexcept
{
    FileInfo info;
    FILE_BASIC_INFO basic {};
    FILE_STANDARD_INFO standard {};
    if (! ::GetFileInformationByHandleEx (handle, FileBasicInfo, &basic, sizeof (basic))
        || ! ::GetFileInformationByHandleEx (handle, FileStandardInfo, &standard, sizeof (standard)))
    {
        info.error = ::GetLastError();
        return info;
    }
    info.attributes = basic.FileAttributes;
    info.directory = standard.Directory != FALSE;
    info.size = static_cast<std::int64_t> (standard.EndOfFile.QuadPart);
    // FILETIME: 1601-01-01 からの 100 ns。秒 (1970-01-01 から) とナノ秒に分ける
    const std::int64_t ticks = static_cast<std::int64_t> (basic.LastWriteTime.QuadPart);
    info.modifiedSeconds = ticks / 10000000 - 11644473600LL;
    info.modifiedNanoseconds = (ticks % 10000000) * 100;
    if ((info.attributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0)
    {
        FILE_ATTRIBUTE_TAG_INFO tag {};
        if (! ::GetFileInformationByHandleEx (handle, FileAttributeTagInfo, &tag, sizeof (tag)))
        {
            info.error = ::GetLastError();
            return info;
        }
        info.reparseTag = tag.ReparseTag;
    }
    IdInfo id {};
    if (::GetFileInformationByHandleEx (handle, static_cast<FILE_INFO_BY_HANDLE_CLASS> (fileIdInfoClass), &id, sizeof (id)))
    {
        info.identity.volume = id.volumeSerialNumber;
        std::memcpy (&info.identity.low, id.fileId, 8);
        std::memcpy (&info.identity.high, id.fileId + 8, 8);
        info.identity.known = true;
    }
    else
    {
        BY_HANDLE_FILE_INFORMATION old {};
        if (! ::GetFileInformationByHandle (handle, &old))
        {
            info.error = ::GetLastError();
            return info;
        }
        info.identity.volume = old.dwVolumeSerialNumber;
        info.identity.low = (static_cast<std::uint64_t> (old.nFileIndexHigh) << 32) | old.nFileIndexLow;
        info.identity.known = true;
    }
    info.ok = true;
    return info;
}

FileStamp stampOf (const FileInfo& info) noexcept
{
    FileStamp s;
    s.exists = true;
    s.device = info.identity.volume;
    s.inode = info.identity.low;
    s.identityHigh = info.identity.high;
    s.size = info.size;
    s.modifiedSeconds = info.modifiedSeconds;
    s.modifiedNanoseconds = info.modifiedNanoseconds;
    return s;
}

Identity identityOf (const FileStamp& stamp) noexcept { return { stamp.device, stamp.inode, stamp.identityHigh, stamp.exists && ! stamp.unreadable }; }

FileStamp unreadableStamp (bool exists) noexcept
{
    FileStamp s;
    s.exists = exists;
    s.unreadable = true;
    return s;
}

// 情報を見るためだけに開く (データは読まない。ほかのソフトの共有の指定とぶつからない)。followLinks でなければ、
// リンクそのものを開く。フォルダーも開ける。
Handle openForInfo (const std::wstring& path, bool followLinks) noexcept
{
    return Handle (::CreateFileW (path.c_str(), FILE_READ_ATTRIBUTES, shareAll, nullptr, OPEN_EXISTING,
                                  FILE_FLAG_BACKUP_SEMANTICS | (followLinks ? 0u : FILE_FLAG_OPEN_REPARSE_POINT), nullptr));
}

// 名前が今指しているもの (リンクはたどらない)
FileInfo infoOfName (const std::wstring& path) noexcept
{
    const Handle named = openForInfo (path, false);
    if (! named.valid())
    {
        FileInfo info;
        info.error = ::GetLastError();
        return info;
    }
    return infoOf (named.get());
}

// ---------------------------------------------------------------------------- 試し直し (上限つき)
// ほかのソフト (ウイルス対策、同期、索引) がファイルを短い間だけ開いているときの失敗。同じ操作を繰り返すだけで、方式は変えない
bool isSharingProblem (DWORD error) noexcept { return error == ERROR_SHARING_VIOLATION || error == ERROR_LOCK_VIOLATION; }

// operation: 0 (成功) か GetLastError() の値を返す。again (error) が true の間、合計 0.5 秒・6 回まで試し直す
template <typename Operation, typename Again>
DWORD withRetries (Operation&& operation, Again&& again)
{
    static constexpr int delays[] = { 10, 20, 40, 80, 160, 190 }; // ms。合計 500
    DWORD error = operation();
    for (const int delay : delays)
    {
        if (error == 0 || ! again (error)) break;
        std::this_thread::sleep_for (std::chrono::milliseconds (delay));
        error = operation();
    }
    return error;
}

// ---------------------------------------------------------------------------- 名前の変更と削除 (ハンドルに対して)
// 開いたファイル (DELETE の権利つき) の名前を destination にする。1 回の操作。replace でなければ、destination に何かあれば失敗する
// (ERROR_ALREADY_EXISTS)。replace でも、読み取り専用のファイルとフォルダーは置き換えない (ERROR_ACCESS_DENIED)。
DWORD renameOnce (HANDLE file, const std::wstring& destination, bool replace)
{
    if (injectedPublishSharingViolation()) return ERROR_SHARING_VIOLATION;
    const std::size_t nameBytes = destination.size() * sizeof (WCHAR);
    std::vector<unsigned char> buffer (sizeof (RenameInfo) + nameBytes + sizeof (WCHAR), 0);
    auto* info = reinterpret_cast<RenameInfo*> (buffer.data());
    info->rootDirectory = nullptr;
    info->fileNameLength = static_cast<DWORD> (nameBytes);
    std::memcpy (info->fileName, destination.c_str(), nameBytes + sizeof (WCHAR));
    // 1. POSIX の意味論: 置き換えられるファイルが (削除の共有つきで) 開かれていても、名前は 1 回で新しいファイルを指す
    info->flags = renamePosixSemantics | (replace ? renameReplaceIfExists : 0u);
    if (::SetFileInformationByHandle (file, static_cast<FILE_INFO_BY_HANDLE_CLASS> (fileRenameInfoExClass), info, static_cast<DWORD> (buffer.size()))) return 0;
    DWORD error = ::GetLastError();
    if (! isNotProvided (error) && error != ERROR_INVALID_PARAMETER) return error;
    // 2. その指定を持たないファイルシステム: 従来の名前の変更 (同じく 1 回の操作。先頭は BOOLEAN ReplaceIfExists)
    info->flags = replace ? 1u : 0u;
    if (::SetFileInformationByHandle (file, FileRenameInfo, info, static_cast<DWORD> (buffer.size()))) return 0;
    return ::GetLastError();
}

// 置き換えの失敗が、待てば直るものか。読み取り専用のファイルとフォルダーは、待っても置き換えない
bool renameMayRecover (DWORD error, const std::wstring& destination) noexcept
{
    if (isSharingProblem (error)) return true;
    if (error != ERROR_ACCESS_DENIED) return false;
    const DWORD attributes = ::GetFileAttributesW (destination.c_str());
    if (attributes == INVALID_FILE_ATTRIBUTES) return true; // 消されている途中など
    return (attributes & (FILE_ATTRIBUTE_READONLY | FILE_ATTRIBUTE_DIRECTORY)) == 0;
}

DWORD renameWithRetries (HANDLE file, const std::wstring& destination, bool replace)
{
    return withRetries ([&] { return renameOnce (file, destination, replace); },
                        [&] (DWORD error) { return replace ? renameMayRecover (error, destination) : isSharingProblem (error); });
}

// 開いたファイル (DELETE の権利つき) を消す。名前ではなく、開いたファイルそのものが対象。読み取り専用のファイルは消さない
DWORD deleteOnce (HANDLE file) noexcept
{
    struct { DWORD flags; } extended { dispositionDelete | dispositionPosixSemantics };
    if (::SetFileInformationByHandle (file, static_cast<FILE_INFO_BY_HANDLE_CLASS> (fileDispositionInfoExClass), &extended, sizeof (extended))) return 0;
    const DWORD error = ::GetLastError();
    if (! isNotProvided (error) && error != ERROR_INVALID_PARAMETER) return error;
    FILE_DISPOSITION_INFO plain {};
    plain.DeleteFile = TRUE;
    if (::SetFileInformationByHandle (file, FileDispositionInfo, &plain, sizeof (plain))) return 0;
    return ::GetLastError();
}

DWORD deleteWithRetries (HANDLE file)
{
    return withRetries ([&] { return deleteOnce (file); }, [] (DWORD error) { return isSharingProblem (error); });
}

// 名前を変える・消すために開く (データは読まない)。expected を渡せば、開いたものがそのファイルであることを確かめる
// (名前が別のファイルを指していたら、開かなかったことにする: ERROR_FILE_NOT_FOUND)。リンクはたどらない。
Handle openToMove (const std::wstring& path, const Identity* expected, DWORD& error)
{
    HANDLE raw = INVALID_HANDLE_VALUE;
    error = withRetries (
        [&] {
            raw = ::CreateFileW (path.c_str(), DELETE | FILE_READ_ATTRIBUTES | SYNCHRONIZE, shareAll, nullptr, OPEN_EXISTING,
                                 FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
            return raw != INVALID_HANDLE_VALUE ? DWORD { 0 } : ::GetLastError();
        },
        [] (DWORD e) { return isSharingProblem (e); });
    Handle file (raw);
    if (! file.valid()) return file;
    if (expected != nullptr)
    {
        const auto info = infoOf (file.get());
        if (! info.ok || ! info.identity.sameAs (*expected))
        {
            error = info.ok ? ERROR_FILE_NOT_FOUND : info.error;
            file.reset();
        }
    }
    return file;
}

// ---------------------------------------------------------------------------- ロック
std::string randomHex()
{
    static std::mutex m;
    static std::mt19937_64 rng { std::random_device {}() ^ static_cast<std::uint64_t> (std::chrono::steady_clock::now().time_since_epoch().count())
                                 ^ (static_cast<std::uint64_t> (::GetCurrentProcessId()) << 32) };
    const std::lock_guard<std::mutex> lock (m);
    char buf[24];
    std::snprintf (buf, sizeof (buf), "%016llx", static_cast<unsigned long long> (rng()));
    return buf;
}

bool lockIsUnsupported (DWORD error) noexcept { return isNotProvided (error); }
bool lockIsBusy (DWORD error) noexcept { return error == ERROR_LOCK_VIOLATION || error == ERROR_IO_PENDING; }

Status lockStatusFor (DWORD error) noexcept
{
    if (lockIsBusy (error)) return Status::lockTimeout;
    if (lockIsUnsupported (error)) return Status::lockUnsupported;
    if (error == ERROR_NOT_ENOUGH_MEMORY || error == ERROR_OUTOFMEMORY || error == ERROR_NO_SYSTEM_RESOURCES || error == ERROR_NOT_ENOUGH_QUOTA)
        return Status::lockUnavailable;
    return Status::ioError;
}

// ロックする 1 バイトの位置。
//   start  鍵ファイル: 先頭。鍵ファイルは誰も読み書きしないので、強制のロックでも害がない。
//   beyond 置き換える対象: ファイルの終わりよりずっと先 (2^63 - 2)。LockFileEx は、終わりを超えた範囲をロックできる。
//          ほかのソフトがその位置を読み書きすることはないので、対象の読み書き・切り詰め・削除を止めない (flock と同じ働き:
//          同じ位置をロックする協調する書き手だけを締め出す)。
enum class LockRange { start, beyond };

OVERLAPPED rangeOf (LockRange range) noexcept
{
    OVERLAPPED position {};
    if (range == LockRange::beyond)
    {
        position.Offset = 0xfffffffeu;
        position.OffsetHigh = 0x7fffffffu;
    }
    return position;
}

// 排他のロックを、最大 waitMilliseconds 待って取る。0 か、取れなかった理由 (ERROR_LOCK_VIOLATION = 待っても取れない) を返す。
DWORD lockExclusively (HANDLE handle, int waitMilliseconds, LockRange range)
{
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds (waitMilliseconds > 0 ? waitMilliseconds : 0);
    for (;;)
    {
        DWORD error = injectedLockError();
        if (error == 0)
        {
            OVERLAPPED position = rangeOf (range);
            if (::LockFileEx (handle, LOCKFILE_EXCLUSIVE_LOCK | LOCKFILE_FAIL_IMMEDIATELY, 0, 1, 0, &position)) return 0;
            error = ::GetLastError();
        }
        if (! lockIsBusy (error) || std::chrono::steady_clock::now() >= deadline) return error;
        std::this_thread::sleep_for (std::chrono::milliseconds (2));
    }
}

// 閉じれば OS が外すが、外れるまでの時間は保証されていない。持ち主が自分で外してから閉じる
void unlock (HANDLE handle, LockRange range) noexcept
{
    OVERLAPPED position = rangeOf (range);
    ::UnlockFileEx (handle, 0, 1, 0, &position);
}

Result changedResult (const std::string& path, const char* what)
{
    return make (Status::targetChanged, Stage::check, 0,
                 nameOf (path) + " was changed, replaced or removed by something else in the meantime, so it was not " + what);
}
} // namespace

// ============================================================================ FileStamp
FileStamp FileStamp::of (const std::string& path, StampContent content)
{
    if (content == StampContent::compare)
    {
        std::string ignored;
        return readFile (path, ignored);
    }
    const auto native = nativePath (path);
    if (! native.ok()) return unreadableStamp (true);
    const auto info = infoOfName (native.wide);
    if (! info.ok) return isNotFound (info.error) ? FileStamp {} : unreadableStamp (true);
    return stampOf (info);
}

FileStamp readFile (const std::string& path, std::string& bytes)
{
    FileStamp stamp;
    switch (readRegularFile (path, noReadLimit, LinkPolicy::refuse, bytes, &stamp))
    {
        case ReadStatus::ok:      break;
        case ReadStatus::missing: return FileStamp {};
        case ReadStatus::notRegularFile:
        case ReadStatus::tooLarge:
        case ReadStatus::changed:
        case ReadStatus::ioError: return unreadableStamp (true);
    }
    // 名前がまだこのファイルを指している
    const auto native = nativePath (path);
    const auto named = native.ok() ? infoOfName (native.wide) : FileInfo {};
    if (! named.ok || ! named.identity.sameAs (identityOf (stamp)))
    {
        bytes.clear();
        return unreadableStamp (true);
    }
    return stamp;
}

// ============================================================================ RegularFileReader
const char* toString (ReadStatus s) noexcept
{
    switch (s)
    {
        case ReadStatus::ok:             return "ok";
        case ReadStatus::missing:        return "missing";
        case ReadStatus::notRegularFile: return "notRegularFile";
        case ReadStatus::tooLarge:       return "tooLarge";
        case ReadStatus::changed:        return "changed";
        case ReadStatus::ioError:        return "ioError";
    }
    return "?";
}

RegularFileReader::RegularFileReader (const std::string& path, std::int64_t maxBytes, LinkPolicy links) : limit (maxBytes)
{
    const auto native = nativePath (path);
    if (! native.ok())
    {
        state = native.device ? ReadStatus::notRegularFile : ReadStatus::ioError; // デバイスの名前は、開かずに断る
        return;
    }
    // 読み取りは、ほかのソフトの読み書き・名前の変更・削除を止めない共有で開く。フォルダーも開けるようにして (種類を調べて断る)、
    // refuse ではリンクそのものを開く
    const DWORD common = FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_SEQUENTIAL_SCAN;
    Handle file (::CreateFileW (native.wide.c_str(), GENERIC_READ, shareAll, nullptr, OPEN_EXISTING,
                                common | (links == LinkPolicy::refuse ? FILE_FLAG_OPEN_REPARSE_POINT : 0u), nullptr));
    if (! file.valid())
    {
        state = isNotFound (::GetLastError()) ? ReadStatus::missing : ReadStatus::ioError;
        return;
    }
    if (::GetFileType (file.get()) != FILE_TYPE_DISK)
    {
        state = ReadStatus::notRegularFile; // パイプ、デバイス
        return;
    }
    auto info = infoOf (file.get());
    if (info.ok && links == LinkPolicy::refuse && info.isReparsePoint())
    {
        if (info.isLink())
        {
            state = ReadStatus::notRegularFile; // シンボリックリンク、ジャンクション
            return;
        }
        // リンクではないリパースポイント (重複排除、クラウドのファイルなど): 中身は、その仕組みを通して読む。
        // 開き直したものが同じファイルであることを確かめる。開けなければ (対応する仕組みがない)、読めない
        Handle through (::CreateFileW (native.wide.c_str(), GENERIC_READ, shareAll, nullptr, OPEN_EXISTING, common, nullptr));
        const auto reopened = through.valid() ? infoOf (through.get()) : FileInfo {};
        if (! reopened.ok || ! reopened.identity.sameAs (info.identity)) return; // ioError
        file = std::move (through);
        info = reopened;
    }
    if (! info.ok) state = ReadStatus::ioError;
    else if (info.directory) state = ReadStatus::notRegularFile;
    else if (limit >= 0 && info.size > limit) state = ReadStatus::tooLarge;
    else
    {
        opened = stampOf (info);
        state = ReadStatus::ok;
        handle = asNumber (file.release());
    }
}

RegularFileReader::~RegularFileReader()
{
    if (handle != -1) ::CloseHandle (asHandle (handle));
}

std::int64_t RegularFileReader::read (void* destination, std::int64_t maxCount)
{
    if (state != ReadStatus::ok || maxCount < 0) return -1;
    // 上限の 1 バイト先までは読む: 開いた後に伸びて上限を超えたことを見つけるため
    if (limit >= 0 && maxCount > limit + 1 - total) maxCount = limit + 1 - total;
    if (maxCount == 0) return 0;
    const DWORD wanted = static_cast<DWORD> (std::min<std::int64_t> (maxCount, 1 << 30));
    DWORD got = 0;
    if (! ::ReadFile (asHandle (handle), destination, wanted, &got, nullptr))
    {
        state = ReadStatus::ioError;
        return -1;
    }
    total += static_cast<std::int64_t> (got);
    if (limit >= 0 && total > limit)
    {
        state = ReadStatus::tooLarge;
        return -1;
    }
    return static_cast<std::int64_t> (got);
}

ReadStatus RegularFileReader::finish()
{
    if (state != ReadStatus::ok) return state;
    const auto after = infoOf (asHandle (handle));
    if (! after.ok) return state = ReadStatus::ioError;
    if (! opened.matches (stampOf (after)) || total != opened.size) return state = ReadStatus::changed;
    return state;
}

ReadStatus readRegularFile (const std::string& path, std::int64_t maxBytes, LinkPolicy links, std::string& bytes, FileStamp* stamp)
{
    bytes.clear();
    RegularFileReader reader (path, maxBytes, links);
    if (reader.status() == ReadStatus::ok)
    {
        // 大きさは開いたときに分かっている。確保はその分だけ。先取りは 16 MiB まで (残りは読みながら伸びる)
        bytes.reserve (static_cast<std::size_t> (std::min<std::int64_t> (reader.size(), 16 * 1024 * 1024)));
        char buffer[65536];
        for (;;)
        {
            const auto n = reader.read (buffer, static_cast<std::int64_t> (sizeof (buffer)));
            if (n <= 0) break;
            // 開いた後に伸び続けるファイルを、上限なしで読み続けない
            if (static_cast<std::int64_t> (bytes.size()) + n > reader.size()) { bytes.clear(); return ReadStatus::changed; }
            bytes.append (buffer, static_cast<std::size_t> (n));
        }
    }
    const auto result = reader.finish();
    if (result != ReadStatus::ok)
    {
        bytes.clear();
        return result;
    }
    if (stamp != nullptr)
    {
        *stamp = reader.stamp();
        stamp->hasContentHash = true;
        stamp->contentHash = contentHash (bytes);
    }
    return ReadStatus::ok;
}

// ============================================================================ SafeFileWriter
SafeFileWriter::SafeFileWriter (std::string targetToUse, WriterOptions options) : target (std::move (targetToUse))
{
    // 対象の名前を先に検査する (予約の名前、使えない文字、不正な UTF-8 など): 公開できない名前のために、一時ファイルを作らない
    if (const auto native = nativePath (target); ! native.ok())
    {
        fail (Stage::createTemporary, native.error);
        return;
    }
    const std::string prefix = folderPrefixOf (target);
    DWORD lastError = 0;
    HANDLE created = INVALID_HANDLE_VALUE;
    // CREATE_NEW: 使われている名前 (ほかの書き手のもの、何でも) は開かず、切り詰めず、消さない
    for (int attempt = 0; attempt < 16 && created == INVALID_HANDLE_VALUE; ++attempt)
    {
       #if CHEEBOW_AUDIO_FILE_FAULTS
        const std::string name = prefix
                               + (attempt < injectedCollisions() ? std::string (testing::FileFaults::collisionName)
                                                                 : options.temporaryPrefix + randomHex() + ".tmp");
       #else
        const std::string name = prefix + options.temporaryPrefix + randomHex() + ".tmp";
       #endif
        if (const DWORD injected = injectedCreateError(); injected != 0)
        {
            lastError = injected;
            break;
        }
        const auto native = nativePath (name);
        if (! native.ok())
        {
            lastError = native.error; // temporaryPrefix が名前に使えない
            break;
        }
        // 共有: 読み取りと削除 (名前の変更) だけを許す。ほかの書き手は、この一時ファイルに書けない。
        // FILE_FLAG_DELETE_ON_CLOSE は使わない (公開した後に消えてはならない)
        created = ::CreateFileW (native.wide.c_str(), GENERIC_WRITE | DELETE | FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr,
                                 CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (created != INVALID_HANDLE_VALUE)
        {
            temporary = name;
            const auto info = infoOf (created);
            if (! info.ok)
            {
                // 識別できない一時ファイルは、後で自分のものと確かめられない: 今、ハンドルで消して、失敗にする
                lastError = info.error != 0 ? info.error : ERROR_GEN_FAILURE;
                deleteOnce (created);
                ::CloseHandle (created);
                created = INVALID_HANDLE_VALUE;
                temporary.clear();
                break;
            }
            temporaryDevice = info.identity.volume;
            temporaryInode = info.identity.low;
            temporaryIdentityHigh = info.identity.high;
            break;
        }
        lastError = ::GetLastError();
        if (! isAlreadyThere (lastError)) break;
    }
    if (created == INVALID_HANDLE_VALUE) fail (Stage::createTemporary, static_cast<int> (lastError));
    else handle = asNumber (created);
}

SafeFileWriter::~SafeFileWriter()
{
    discardTemporary(); // 開いていれば、開いているファイルそのものを消す
    if (handle != -1) ::CloseHandle (asHandle (handle));
}

void SafeFileWriter::fail (Stage stage, int error) noexcept
{
    if (failed) return; // 最初の失敗を報告する
    failed = true;
    failedStage = stage;
    failedError = error;
}

// 自分の一時ファイルだけを消す。名前ではなく、ファイルそのものを対象にする:
//   開いている間  開いているハンドルに、削除を指示する。名前が差し替えられていても、消えるのは自分のファイル。
//   閉じたあと    名前で開き、開いたものが自分のファイル (通し番号と 128 ビットの ID) のときだけ、そのハンドルで消す。
void SafeFileWriter::discardTemporary() noexcept
{
    if (temporary.empty() || published) return;
    try
    {
        hookBeforeDiscard (temporary);
        if (handle != -1) deleteWithRetries (asHandle (handle));
        else if (const auto native = nativePath (temporary); native.ok())
        {
            const Identity mine { temporaryDevice, temporaryInode, temporaryIdentityHigh, true };
            DWORD error = 0;
            const Handle file = openToMove (native.wide, &mine, error);
            if (file.valid()) deleteWithRetries (file.get());
        }
    }
    catch (...) {} // 確保の失敗など: 一時ファイルが残る (ほかのものは消さない)
    temporary.clear();
}

bool SafeFileWriter::write (const void* data, std::size_t numBytes)
{
    if (failed || finished || handle == -1)
    {
        fail (Stage::write, ERROR_INVALID_HANDLE);
        return false;
    }
    const char* bytes = static_cast<const char*> (data);
    std::size_t done = 0;
    while (done < numBytes)
    {
        std::size_t chunk = std::min<std::size_t> (numBytes - done, std::size_t { 1 } << 30); // WriteFile は DWORD まで: 分けて書く
        if (const int most = injectedMaxPerWrite(); most > 0 && chunk > static_cast<std::size_t> (most)) chunk = static_cast<std::size_t> (most);
        if (const auto writeLimit = injectedWriteLimit(); writeLimit >= 0)
        {
            if (bytesWritten >= writeLimit)
            {
                fail (Stage::write, ERROR_DISK_FULL);
                return false;
            }
            if (static_cast<std::int64_t> (chunk) > writeLimit - bytesWritten) chunk = static_cast<std::size_t> (writeLimit - bytesWritten);
        }
        DWORD written = 0;
        if (! ::WriteFile (asHandle (handle), bytes + done, static_cast<DWORD> (chunk), &written, nullptr) || written == 0)
        {
            const DWORD error = ::GetLastError();
            fail (Stage::write, static_cast<int> (error != 0 ? error : ERROR_WRITE_FAULT));
            return false;
        }
        done += written; // 部分書き込みは続きを書く
        bytesWritten += static_cast<std::int64_t> (written);
    }
    return true;
}

bool SafeFileWriter::seek (std::int64_t position)
{
    if (failed || finished || handle == -1 || position < 0)
    {
        fail (Stage::write, failed || finished || handle == -1 ? ERROR_INVALID_HANDLE : ERROR_INVALID_PARAMETER);
        return false;
    }
    LARGE_INTEGER where;
    where.QuadPart = position;
    if (! ::SetFilePointerEx (asHandle (handle), where, nullptr, FILE_BEGIN))
    {
        const DWORD error = ::GetLastError();
        fail (Stage::write, static_cast<int> (error != 0 ? error : ERROR_SEEK));
        return false;
    }
    return true;
}

Result SafeFileWriter::finish()
{
    if (! finished)
    {
        finished = true;
        if (handle != -1)
        {
            const HANDLE file = asHandle (handle);
            // FlushFileBuffers は、報告される失敗 (満杯のディスクなど) のために呼ぶ。電源断への約束ではない
            if (! failed)
            {
                if (injectedSyncFailure()) fail (Stage::sync, ERROR_IO_DEVICE);
                else if (! ::FlushFileBuffers (file)) fail (Stage::sync, static_cast<int> (::GetLastError()));
            }
            // 閉じる直前の識別 (後片付けと公開の照合に使う。FAT では書いたあとに変わり得る)
            if (const auto written = infoOf (file); written.ok)
            {
                temporaryDevice = written.identity.volume;
                temporaryInode = written.identity.low;
                temporaryIdentityHigh = written.identity.high;
            }
            if (failed) discardTemporary(); // 開いている間に、ハンドルで消す
            const bool closed = ::CloseHandle (file) != FALSE;
            const DWORD closeError = closed ? 0 : ::GetLastError();
            handle = -1;
            if (! closed) fail (Stage::close, static_cast<int> (closeError != 0 ? closeError : ERROR_INVALID_HANDLE));
            else if (injectedCloseFailure()) fail (Stage::close, ERROR_IO_DEVICE);
        }
        if (failed) discardTemporary();
    }
    if (! failed) return success();
    const auto error = static_cast<DWORD> (failedError);
    switch (failedStage)
    {
        case Stage::createTemporary:
            return make (Status::ioError, failedStage, error, "the temporary file could not be created in " + folderOf (target));
        case Stage::sync:
        case Stage::close:
            return make (Status::ioError, failedStage, error, "the file could not be written to the disk (is the disk full?): " + target);
        case Stage::none:
        case Stage::write:
        case Stage::publish:
        case Stage::check:
        case Stage::lock:
        case Stage::remove:
        case Stage::lockFolder:
        case Stage::lockFile:
            break;
    }
    return make (Status::ioError, failedStage, error, "the file could not be written (is the disk full?): " + target);
}

Result SafeFileWriter::notReady() const
{
    if (failed) return const_cast<SafeFileWriter*> (this)->finish();
    if (published) return make (Status::ioError, Stage::publish, 0, "the file was already published: " + target);
    return make (Status::ioError, Stage::publish, 0, "finish() must succeed before the file is published: " + target);
}

namespace
{
// moveFileAsNew の本体。owned を渡せば、from が今もそのファイルであることを確かめてから移す (書き手の一時ファイル)
Result moveAsNew (const std::string& from, const std::string& to, NewFileGuarantee guarantee, const Identity* owned)
{
    const auto exists = [&to] { return make (Status::targetExists, Stage::publish, ERROR_FILE_EXISTS, "a file with this name already exists: " + to); };
    const auto cannot = [&to] (DWORD error) { return make (Status::ioError, Stage::publish, error, "the file could not be saved to " + to); };
    if (injectedPublishFailure()) return cannot (ERROR_IO_DEVICE);
    const auto source = nativePath (from), destination = nativePath (to);
    if (! source.ok()) return cannot (source.error);
    if (! destination.ok()) return cannot (destination.error);
    DWORD openError = 0;
    Handle file = openToMove (source.wide, owned, openError);
    if (! file.valid()) return cannot (openError);

    // 1. 置き換えない名前の変更: 1 回の操作で、何も上書きしない
    if (! injectedNoExclusiveRename())
    {
        const DWORD error = renameWithRetries (file.get(), destination.wide, false);
        if (error == 0) return success();
        if (isAlreadyThere (error)) return exists();
        if (! isNotProvided (error)) return cannot (error);
    }

    // POSIX の 2 段目 (ハードリンクを作って、古い名前を外す) は、Windows では使わない (M11.1-3b の追加確認、D-159):
    // - 要らない: 置き換えない名前の変更は、名前の変更そのもの (FileRenameInfo、ReplaceIfExists = FALSE) で、名前を変えられる
    //   ファイルシステムなら使える。ハードリンクは NTFS など一部にしかなく、「名前の変更はできないがハードリンクは作れる」
    //   ファイルシステムは、知られていない。
    // - 同じ安全さにできない: CreateHardLinkW は、元のファイルを名前で指す (確かめたハンドルを渡せない)。確かめた後に名前が
    //   別のファイルに差し替えられると、そのファイルが新しい名前で現れる。
    // 名前の変更ができなければ、下の「置き換えない名前の変更がない」の扱い: 保存できないことを返す。
    // (注入口 noHardLinks・failUnlinkAfterLink は、Windows では何も変えない)

    // 2. 置き換えない名前の変更がない
    if (guarantee == NewFileGuarantee::atomic)
        return make (Status::unsupported, Stage::publish, ERROR_NOT_SUPPORTED,
                     "this disk cannot create a file in one step without the risk of replacing another; nothing was saved: " + to);
    // 名前を確保する方式がほかの書き手を締め出せるのは、書き手が FolderLock を持つから (K-3)
    if (! thisThreadHoldsFolderLockOver (to))
        return make (Status::unsupported, Stage::publish, ERROR_NOT_SUPPORTED,
                     "this disk cannot create a file in one step, and the reserved-name method needs this thread to hold the lock "
                     "of a folder that contains the file; nothing was saved: " + to);

    // 名前を自分の空のファイルで確保し (使われていれば失敗する)、その上へ移す
    const Handle placeholder (::CreateFileW (destination.wide.c_str(), GENERIC_READ | GENERIC_WRITE | DELETE, shareAll, nullptr, CREATE_NEW,
                                             FILE_ATTRIBUTE_NORMAL, nullptr));
    if (! placeholder.valid())
    {
        const DWORD error = ::GetLastError();
        return isAlreadyThere (error) ? exists() : cannot (error);
    }
    const auto stillOurs = [&placeholder, &destination] {
        const auto ours = infoOf (placeholder.get());
        const auto named = infoOfName (destination.wide);
        return ours.ok && named.ok && ours.identity.sameAs (named.identity) && ! named.directory && ! named.isReparsePoint() && named.size == 0
            && ours.size == 0;
    };
    const DWORD lockError = lockExclusively (placeholder.get(), 0, LockRange::start);
    bool moved = false;
    DWORD moveError = 0;
    if (lockError == 0 || lockIsUnsupported (lockError))
    {
        hookBeforeReservedMove();
        // できるだけ遅く確かめる。名前がほかのものになっていたら、それは置き換えてよいものではない
        if (stillOurs())
        {
            moveError = renameWithRetries (file.get(), destination.wide, true);
            moved = moveError == 0;
        }
    }
    if (moved) return success();
    const bool ours = stillOurs();
    if (ours) deleteOnce (placeholder.get()); // 確保した名前を返す (まだ自分の空のファイルのときだけ。ハンドルで消す)
    if (! ours)
    {
        // 名前がほかのものになった (差し替え、書き込み): targetExists。確保した名前が消されて、今は何もない: 書けなかった
        const auto now = infoOfName (destination.wide);
        if (! now.ok && isNotFound (now.error)) return cannot (ERROR_FILE_NOT_FOUND);
        return exists();
    }
    return cannot (moveError != 0 ? moveError : lockError);
}
} // namespace

Result SafeFileWriter::publishAsNew (NewFileGuarantee guarantee)
{
    if (! finished || failed || published) return notReady();
    const Identity mine { temporaryDevice, temporaryInode, temporaryIdentityHigh, true };
    auto result = moveAsNew (temporary, target, guarantee, &mine);
    published = result.ok();
    return result;
}

Result SafeFileWriter::publishReplacing (const FileStamp& agreed, int lockWaitMilliseconds)
{
    if (! finished || failed || published) return notReady();
    if (! agreed.exists || agreed.unreadable) return changedResult (target, "replaced");
    const auto cannot = [this] (DWORD error) { return make (Status::ioError, Stage::publish, error, "the file could not be saved to " + target); };
    const auto destination = nativePath (target), source = nativePath (temporary);
    if (! destination.ok()) return cannot (destination.error);
    if (! source.ok()) return cannot (source.error);

    // ロックは置き換える対象のファイルに取る。同じファイルを置き換えようとするほかの書き手はここで待ち、
    // 待ち終わると、名前が別のファイル (この置換の結果) を指していることに気づく。
    // 共有は全部許す: ほかのソフトの読み書きと、この置き換え (名前の変更) を止めない。リンクはたどらない。
    // (フォルダーも開けるようにして、種類を調べて断る)
    const Handle existing (::CreateFileW (destination.wide.c_str(), GENERIC_READ, shareAll, nullptr, OPEN_EXISTING,
                                          FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_BACKUP_SEMANTICS, nullptr));
    const auto notOpened = [this] (DWORD error) {
        return make (Status::ioError, Stage::check, error, nameOf (target) + " could not be opened, so it was not replaced");
    };
    if (! existing.valid())
    {
        const DWORD error = ::GetLastError();
        if (isNotFound (error)) return changedResult (target, "replaced");
        return notOpened (error);
    }
    const auto before = infoOf (existing.get());
    if (! before.ok) return notOpened (before.error);
    if (before.isLink()) return changedResult (target, "replaced"); // リンクの先を置き換えない (シンボリックリンク、ジャンクション)
    if (before.directory) return notOpened (ERROR_DIRECTORY_NOT_SUPPORTED); // フォルダーは置き換えない
    if (const DWORD error = lockExclusively (existing.get(), lockWaitMilliseconds, LockRange::beyond); error != 0)
    {
        const auto status = lockStatusFor (error);
        return make (status, Stage::lock, error,
                     status == Status::lockUnsupported ? nameOf (target) + " is on a disk without file locks, so it cannot be replaced safely; nothing was changed"
                     : status == Status::lockTimeout   ? nameOf (target) + " is being replaced by someone else; nothing was changed"
                                                       : nameOf (target) + " could not be locked; nothing was changed");
    }
    Result result;
    hookBeforeReplace();
    {
        const auto locked = infoOf (existing.get());
        const auto named = infoOfName (destination.wide);
        FileStamp now;
        std::string ignored;
        const bool same = locked.ok && named.ok && locked.identity.sameAs (named.identity);
        if (same) now = agreed.hasContentHash ? readFile (target, ignored) : stampOf (named);
        if (! same || ! identityOf (now).sameAs (locked.identity) || ! agreed.matches (now))
            result = changedResult (target, "replaced");
        else if (injectedPublishFailure())
            result = cannot (ERROR_IO_DEVICE);
        else
        {
            const Identity mine { temporaryDevice, temporaryInode, temporaryIdentityHigh, true };
            DWORD error = 0;
            const Handle file = openToMove (source.wide, &mine, error);
            if (file.valid()) error = renameWithRetries (file.get(), destination.wide, true);
            if (error != 0) result = cannot (error);
            else
            {
                published = true;
                result = success();
            }
        }
    }
    unlock (existing.get(), LockRange::beyond); // 閉じる前に、自分で外す
    return result;
}

Result SafeFileWriter::publishOver()
{
    if (! finished || failed || published) return notReady();
    const auto cannot = [this] (DWORD error) { return make (Status::ioError, Stage::publish, error, "the file could not be saved to " + target); };
    // 名前の変更は 1 回の操作で、新しいファイルを置くか、古いファイルを残す
    if (injectedPublishFailure()) return cannot (ERROR_IO_DEVICE);
    const auto destination = nativePath (target), source = nativePath (temporary);
    if (! destination.ok()) return cannot (destination.error);
    if (! source.ok()) return cannot (source.error);
    // フォルダーは置き換えない。本物のフォルダーは名前の変更が断るが、ジャンクション (フォルダーへのリンク) は、POSIX の意味論の
    // 名前の変更が置き換えてしまう (実測、M11.1-3b): 先に調べて断る
    if (const DWORD attributes = ::GetFileAttributesW (destination.wide.c_str());
        attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_DIRECTORY) != 0)
        return cannot (ERROR_DIRECTORY_NOT_SUPPORTED);
    const Identity mine { temporaryDevice, temporaryInode, temporaryIdentityHigh, true };
    DWORD error = 0;
    const Handle file = openToMove (source.wide, &mine, error);
    if (file.valid()) error = renameWithRetries (file.get(), destination.wide, true);
    if (error != 0) return cannot (error);
    published = true;
    return success();
}

Result moveFileAsNew (const std::string& from, const std::string& to, NewFileGuarantee guarantee) { return moveAsNew (from, to, guarantee, nullptr); }

Result writeNewFile (const std::string& target, std::string_view bytes, NewFileGuarantee guarantee, const WriterOptions& options)
{
    SafeFileWriter writer (target, options);
    writer.write (bytes);
    if (auto done = writer.finish(); ! done.ok()) return done;
    return writer.publishAsNew (guarantee);
}

Result replaceFile (const std::string& target, std::string_view bytes, const FileStamp& agreed, int lockWaitMilliseconds, const WriterOptions& options)
{
    SafeFileWriter writer (target, options);
    writer.write (bytes);
    if (auto done = writer.finish(); ! done.ok()) return done;
    return writer.publishReplacing (agreed, lockWaitMilliseconds);
}

Result writeOver (const std::string& target, std::string_view bytes, const WriterOptions& options)
{
    SafeFileWriter writer (target, options);
    writer.write (bytes);
    if (auto done = writer.finish(); ! done.ok()) return done;
    return writer.publishOver();
}

Result removeIfUnchanged (const std::string& path, const FileStamp& agreed)
{
    if (! agreed.exists || agreed.unreadable) return changedResult (path, "deleted");
    std::string ignored;
    const auto now = agreed.hasContentHash ? readFile (path, ignored) : FileStamp::of (path);
    if (! agreed.matches (now)) return changedResult (path, "deleted");
    const auto cannot = [&path] (DWORD error) { return make (Status::ioError, Stage::remove, error, "the file could not be deleted: " + path); };
    const auto native = nativePath (path);
    if (! native.ok()) return cannot (native.error);
    // 照合したファイルそのものを消す: 名前で開き、開いたものが照合したファイルのときだけ、そのハンドルで消す
    const Identity checked = identityOf (now);
    DWORD error = 0;
    const Handle file = openToMove (native.wide, &checked, error);
    if (! file.valid()) return isNotFound (error) ? changedResult (path, "deleted") : cannot (error);
    // フォルダー (ジャンクションを含む) は消さない: 消すのはファイルと、ファイルへのリンクだけ
    if (const auto info = infoOf (file.get()); ! info.ok || info.directory) return cannot (info.ok ? DWORD { ERROR_DIRECTORY_NOT_SUPPORTED } : info.error);
    if (error = deleteWithRetries (file.get()); error != 0) return cannot (error);
    return success();
}

// ============================================================================ FolderLock
namespace
{
// このプロセスで持っているロック (持ち主のオブジェクト、鍵ファイル、取ったスレッド)。同じスレッドが同じロックを 2 回取ろうとしたら、
// 待たずに断る。記録は持ち主のオブジェクトで識別し、破棄のときはそのオブジェクトの記録だけを消す (K-1)。
struct HeldLock
{
    const FolderLock* owner;
    Identity lockFile;
    Identity folder; // ロックしたフォルダー (thisThreadHoldsFolderLockOver が使う)
    std::thread::id thread;
};
std::mutex& heldMutex() { static std::mutex m; return m; }
std::vector<HeldLock>& heldLocks() { static std::vector<HeldLock> v; return v; }
} // namespace

FolderLock::FolderLock (const std::string& folder, const std::string& lockFileName, int waitMilliseconds)
{
    const std::string nothing = "; nothing was changed";
    const auto missing = [&] (DWORD error) { return make (Status::ioError, Stage::lockFolder, error, "the folder " + folder + " does not exist" + nothing); };
    const auto folderPath = nativePath (folder);
    if (! folderPath.ok())
    {
        result = missing (folderPath.error);
        return;
    }
    FileInfo folderInfo;
    {
        const Handle opened = openForInfo (folderPath.wide, true); // リンクはたどる (stat と同じ)
        if (! opened.valid())
        {
            result = missing (::GetLastError());
            return;
        }
        folderInfo = infoOf (opened.get());
    }
    if (! folderInfo.ok || ! folderInfo.directory)
    {
        result = missing (folderInfo.ok ? DWORD { ERROR_DIRECTORY } : folderInfo.error);
        return;
    }
    const auto cannotOpen = [&] (DWORD error, const char* why) {
        return make (Status::ioError, Stage::lockFile, error, "the folder " + folder + " cannot be locked (the lock file cannot be " + why + ")" + nothing);
    };
    const auto path = nativePath (folder + (isSeparator (folder.back()) ? "" : "/") + lockFileName);
    if (! path.ok() || lockFileName.find_first_of ("/\\") != std::string::npos)
    {
        result = cannotOpen (path.ok() ? DWORD { ERROR_INVALID_NAME } : path.error, "opened");
        return;
    }
    // 鍵ファイル: なければ作る。消さない。リンクはたどらない。中身は読まないので、権利は GENERIC_READ だけ (ロックに要る)
    Handle file (::CreateFileW (path.wide.c_str(), GENERIC_READ, shareAll, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
    if (! file.valid())
    {
        DWORD error = ::GetLastError();
        // その名前がフォルダー: Windows は「アクセス拒否」を返す。フォルダーだと分かる値にする
        if (error == ERROR_ACCESS_DENIED)
            if (const DWORD attributes = ::GetFileAttributesW (path.wide.c_str()); attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_DIRECTORY) != 0)
                error = ERROR_DIRECTORY_NOT_SUPPORTED;
        result = cannotOpen (error, "opened");
        return;
    }
    const auto info = infoOf (file.get());
    if (! info.ok)
    {
        result = cannotOpen (info.error, "examined");
        return;
    }
    if (info.isReparsePoint() || info.directory)
    {
        result = cannotOpen (info.directory ? DWORD { ERROR_DIRECTORY_NOT_SUPPORTED } : DWORD { ERROR_REPARSE_POINT_ENCOUNTERED }, "opened");
        return;
    }
    {
        const std::lock_guard<std::mutex> g (heldMutex());
        for (const auto& h : heldLocks())
            if (h.lockFile.sameAs (info.identity) && h.thread == std::this_thread::get_id())
            {
                result = make (Status::lockRecursive, Stage::lock, ERROR_POSSIBLE_DEADLOCK, "this thread already holds the lock of " + folder + nothing);
                return;
            }
    }
    if (const DWORD error = lockExclusively (file.get(), waitMilliseconds, LockRange::start); error != 0)
    {
        const auto status = lockStatusFor (error);
        result = make (status, Stage::lock, error,
                       status == Status::lockTimeout       ? "the folder " + folder + " is busy (another instance is changing it)" + nothing
                       : status == Status::lockUnsupported ? "the folder " + folder + " is on a disk without file locks, so it cannot be changed safely" + nothing
                       : status == Status::lockUnavailable ? "the system has no file lock to spare at the moment" + nothing
                                                           : "the folder " + folder + " could not be locked" + nothing);
        return;
    }
    {
        const std::lock_guard<std::mutex> g (heldMutex());
        heldLocks().push_back ({ this, info.identity, folderInfo.identity, std::this_thread::get_id() });
    }
    device = info.identity.volume;
    inode = info.identity.low;
    handle = asNumber (file.release());
    result = success();
}

bool thisThreadHoldsFolderLockOver (const std::string& path)
{
    const auto me = std::this_thread::get_id();
    {
        const std::lock_guard<std::mutex> g (heldMutex());
        bool holdsAny = false;
        for (const auto& h : heldLocks()) holdsAny = holdsAny || h.thread == me;
        if (! holdsAny) return false;
    }
    // path のフォルダーを開いて (リンクと ".." を解いて)、実際のパスにし、そこから根までをたどる
    const auto prefix = folderPrefixOf (path);
    const auto folder = nativePath (prefix.empty() ? std::string (".") : prefix);
    if (! folder.ok()) return false;
    std::wstring dir (512, L'\0');
    {
        const Handle opened = openForInfo (folder.wide, true);
        if (! opened.valid()) return false;
        for (;;)
        {
            const DWORD length = ::GetFinalPathNameByHandleW (opened.get(), dir.data(), static_cast<DWORD> (dir.size()), FILE_NAME_NORMALIZED | VOLUME_NAME_DOS);
            if (length == 0) return false;
            if (length < dir.size())
            {
                dir.resize (length);
                break;
            }
            dir.assign (static_cast<std::size_t> (length) + 1, L'\0');
        }
    }
    for (int depth = 0; depth < 1024; ++depth)
    {
        const Handle opened = openForInfo (dir, true);
        if (opened.valid())
            if (const auto info = infoOf (opened.get()); info.ok)
            {
                const std::lock_guard<std::mutex> g (heldMutex());
                for (const auto& h : heldLocks())
                    if (h.thread == me && h.folder.sameAs (info.identity)) return true;
            }
        // 1 つ上へ。"\\?\C:\" (根) まで来たら終わり
        if (dir.size() <= 4 || dir.back() == L'\\') return false;
        const auto up = dir.find_last_of (L'\\');
        if (up == std::wstring::npos || up < 4) return false;
        dir.resize (up);
        if (dir.back() == L':') dir += L'\\'; // ドライブの根は "C:\"
    }
    return false;
}

FolderLock::~FolderLock()
{
    if (handle == -1) return;
    {
        const std::lock_guard<std::mutex> g (heldMutex());
        auto& v = heldLocks();
        for (auto it = v.begin(); it != v.end(); ++it)
            if (it->owner == this)
            {
                v.erase (it);
                break;
            }
    }
    unlock (asHandle (handle), LockRange::start); // 自分で外してから閉じる。鍵ファイルは残す
    ::CloseHandle (asHandle (handle));
}
} // namespace cheebow::audio::files

#endif // defined(_WIN32)
