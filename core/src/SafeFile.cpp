// SPDX-License-Identifier: AGPL-3.0-or-later
// 由来: FMLUME Source/Presets/SafeFile.cpp、FXtend src/SafeFile.cpp (docs/REUSE_LOG.md)。
// 失敗の注入口は CHEEBOW_AUDIO_FILE_FAULTS=1 のときだけコンパイルされる (testing/core/include/cheebow/testing/FileFaults.h)。
//
// このファイルにあるもの: どの OS でも同じ部分 (名前の文字列、内容のハッシュ、FileStamp の比較、名前の検査)、POSIX の実装、
// POSIX でも Windows でもない環境の「保存しない」実装。Windows の実装は SafeFileWindows.cpp (M11.1-3b、D-158)。
#include "cheebow/audio/FolderLock.h"
#include "cheebow/audio/SafeFile.h"

#if defined(__APPLE__) || defined(__unix__)
 #define CHEEBOW_SAFEFILE_POSIX 1
#else
 #define CHEEBOW_SAFEFILE_POSIX 0
#endif

#if CHEEBOW_SAFEFILE_POSIX
 #include <algorithm>
#include <cerrno>
 #include <chrono>
 #include <cstdio>
 #include <cstring>
 #include <climits>
 #include <cstdlib>
 #include <fcntl.h>
 #include <mutex>
 #include <random>
 #include <sys/file.h>
 #include <sys/stat.h>
 #include <thread>
 #include <unistd.h>
 #include <vector>
 #if defined(__APPLE__)
  #include <stdio.h> // renamex_np
 #endif
#endif

#if CHEEBOW_AUDIO_FILE_FAULTS
 #include <cheebow/testing/FileFaults.h>
#endif

namespace cheebow::audio::files
{
const char* toString (Status s) noexcept
{
    switch (s)
    {
        case Status::ok: return "ok";
        case Status::targetExists: return "targetExists";
        case Status::targetChanged: return "targetChanged";
        case Status::lockTimeout: return "lockTimeout";
        case Status::lockUnsupported: return "lockUnsupported";
        case Status::lockUnavailable: return "lockUnavailable";
        case Status::lockRecursive: return "lockRecursive";
        case Status::unsupported: return "unsupported";
        case Status::ioError: return "ioError";
    }
    return "?";
}

const char* toString (Stage s) noexcept
{
    switch (s)
    {
        case Stage::none: return "none";
        case Stage::createTemporary: return "createTemporary";
        case Stage::write: return "write";
        case Stage::sync: return "sync";
        case Stage::close: return "close";
        case Stage::publish: return "publish";
        case Stage::check: return "check";
        case Stage::lock: return "lock";
        case Stage::lockFolder: return "lockFolder";
        case Stage::lockFile: return "lockFile";
        case Stage::remove: return "remove";
    }
    return "?";
}

std::uint64_t contentHash (std::string_view bytes) noexcept
{
    std::uint64_t h = 14695981039346656037ull; // FNV-1a 64
    for (const char c : bytes)
    {
        h ^= static_cast<unsigned char> (c);
        h *= 1099511628211ull;
    }
    return h;
}

bool FileStamp::matches (const FileStamp& now) const noexcept
{
    if (unreadable || now.unreadable || exists != now.exists) return false;
    if (! exists) return true;
    if (device != now.device || inode != now.inode || identityHigh != now.identityHigh || size != now.size
        || modifiedSeconds != now.modifiedSeconds || modifiedNanoseconds != now.modifiedNanoseconds)
        return false;
    return ! hasContentHash || (now.hasContentHash && contentHash == now.contentHash);
}

bool FileStamp::sameFileAs (const FileStamp& other) const noexcept
{
    return exists && other.exists && ! unreadable && ! other.unreadable && device == other.device && inode == other.inode
        && identityHigh == other.identityHigh;
}

namespace
{
// text が、大文字と小文字の違いを除いて upper (大文字で書いた ASCII) と同じか
bool isNameIgnoringCase (std::string_view text, std::string_view upper) noexcept
{
    if (text.size() != upper.size()) return false;
    for (std::size_t i = 0; i < text.size(); ++i)
    {
        const char c = text[i];
        const char u = c >= 'a' && c <= 'z' ? static_cast<char> (c - 'a' + 'A') : c;
        if (u != upper[i]) return false;
    }
    return true;
}
} // namespace

bool fileNameIsUsableOnWindows (std::string_view name) noexcept
{
    if (name.empty() || name == "." || name == "..") return false;
    if (name.back() == ' ' || name.back() == '.') return false;
    std::size_t units = 0; // UTF-16 にしたときの単位の数
    for (std::size_t i = 0; i < name.size();)
    {
        const auto c = static_cast<unsigned char> (name[i]);
        if (c < 0x20 || c == '<' || c == '>' || c == ':' || c == '"' || c == '/' || c == '\\' || c == '|' || c == '?' || c == '*') return false;
        std::size_t length = 1;
        if (c >= 0x80)
        {
            // UTF-8 として正しいこと (最短の形、サロゲートでない、U+10FFFF まで)
            length = c >= 0xf0 ? 4u : c >= 0xe0 ? 3u : c >= 0xc2 ? 2u : 0u;
            if (length == 0 || c > 0xf4 || i + length > name.size()) return false;
            for (std::size_t k = 1; k < length; ++k)
                if ((static_cast<unsigned char> (name[i + k]) & 0xc0) != 0x80) return false;
            const auto second = static_cast<unsigned char> (name[i + 1]);
            if ((c == 0xe0 && second < 0xa0) || (c == 0xed && second > 0x9f) || (c == 0xf0 && second < 0x90) || (c == 0xf4 && second > 0x8f))
                return false;
        }
        units += length == 4 ? 2u : 1u;
        i += length;
    }
    if (units > 255) return false;
    // 予約の名前: 最初のピリオドの前 (終わりの空白を除く) で決まる。拡張子がついても同じ
    auto base = name.substr (0, name.find ('.'));
    while (! base.empty() && base.back() == ' ') base.remove_suffix (1);
    for (const std::string_view reserved : { "CON", "PRN", "AUX", "NUL", "CONIN$", "CONOUT$" })
        if (isNameIgnoringCase (base, reserved)) return false;
    if (base.size() >= 4 && (isNameIgnoringCase (base.substr (0, 3), "COM") || isNameIgnoringCase (base.substr (0, 3), "LPT")))
    {
        const auto digits = base.substr (3);
        if (digits.size() == 1 && digits[0] >= '0' && digits[0] <= '9') return false;
        // 上つきの数字 ¹ ² ³ (U+00B9、U+00B2、U+00B3)
        if (digits == "\xc2\xb9" || digits == "\xc2\xb2" || digits == "\xc2\xb3") return false;
    }
    return true;
}

namespace
{
Result success() { return { Status::ok, Stage::none, 0, {} }; }

Result make (Status status, Stage stage, int error, std::string message)
{
#if CHEEBOW_SAFEFILE_POSIX
    if (error != 0) message += " (" + std::string (std::strerror (error)) + ")";
#endif
    return { status, stage, error, std::move (message) };
}

std::string nameOf (const std::string& path)
{
    const auto slash = path.find_last_of ('/');
    return slash == std::string::npos ? path : path.substr (slash + 1);
}
} // namespace

#if CHEEBOW_SAFEFILE_POSIX
// ============================================================================ 注入口 (テストのビルドだけ)
namespace
{
#if CHEEBOW_AUDIO_FILE_FAULTS
testing::FileFaults& faults() { return testing::fileFaults(); }
int injectedCreateError() { return faults().createTemporaryError.load(); }
int injectedCollisions() { return faults().temporaryNameCollisions.load(); }
std::int64_t injectedWriteLimit() { return faults().failWriteAfterBytes.load(); }
int injectedMaxPerWrite() { return faults().maxBytesPerWrite.load(); }
bool injectedSyncFailure() { return faults().failSync.load(); }
bool injectedCloseFailure() { return faults().failClose.load(); }
bool injectedPublishFailure() { return faults().failPublish.load(); }
bool injectedNoExclusiveRename() { return faults().noExclusiveRename.load(); }
bool injectedNoHardLinks() { return faults().noHardLinks.load(); }
bool injectedUnlinkAfterLinkFailure() { return faults().failUnlinkAfterLink.load(); }
int injectedLockError() { return faults().lockError.load(); }
void hookBeforeReservedMove() { if (faults().beforeReservedMove) faults().beforeReservedMove(); }
void hookBeforeReplace() { if (faults().beforeReplace) faults().beforeReplace(); }
void hookBeforeDiscard (const std::string& path) { if (faults().beforeDiscard) faults().beforeDiscard (path); }
#else
constexpr int injectedCreateError() { return 0; }
constexpr std::int64_t injectedWriteLimit() { return -1; }
constexpr int injectedMaxPerWrite() { return 0; }
constexpr bool injectedSyncFailure() { return false; }
constexpr bool injectedCloseFailure() { return false; }
constexpr bool injectedPublishFailure() { return false; }
constexpr bool injectedNoExclusiveRename() { return false; }
constexpr bool injectedNoHardLinks() { return false; }
constexpr bool injectedUnlinkAfterLinkFailure() { return false; }
constexpr int injectedLockError() { return 0; }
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
bool sameFile (const struct stat& a, const struct stat& b) noexcept { return a.st_dev == b.st_dev && a.st_ino == b.st_ino; }

FileStamp stampOf (const struct stat& info) noexcept
{
    FileStamp s;
    s.exists = true;
    s.device = static_cast<std::uint64_t> (info.st_dev);
    s.inode = static_cast<std::uint64_t> (info.st_ino);
    s.size = static_cast<std::int64_t> (info.st_size);
   #if defined(__APPLE__) || defined(__FreeBSD__)
    s.modifiedSeconds = static_cast<std::int64_t> (info.st_mtimespec.tv_sec);
    s.modifiedNanoseconds = static_cast<std::int64_t> (info.st_mtimespec.tv_nsec);
   #else
    s.modifiedSeconds = static_cast<std::int64_t> (info.st_mtim.tv_sec);
    s.modifiedNanoseconds = static_cast<std::int64_t> (info.st_mtim.tv_nsec);
   #endif
    return s;
}

FileStamp unreadableStamp (bool exists) noexcept
{
    FileStamp s;
    s.exists = exists;
    s.unreadable = true;
    return s;
}

std::string folderOf (const std::string& path)
{
    const auto slash = path.find_last_of ('/');
    return slash == std::string::npos ? std::string (".") : (slash == 0 ? std::string ("/") : path.substr (0, slash));
}

std::string randomHex()
{
    static std::mutex m;
    static std::mt19937_64 rng { std::random_device {}() ^ static_cast<std::uint64_t> (std::chrono::steady_clock::now().time_since_epoch().count())
                                 ^ (static_cast<std::uint64_t> (::getpid()) << 32) };
    const std::lock_guard<std::mutex> lock (m);
    char buf[24];
    std::snprintf (buf, sizeof (buf), "%016llx", static_cast<unsigned long long> (rng()));
    return buf;
}

bool lockIsUnsupported (int error) noexcept { return error == ENOTSUP || error == EOPNOTSUPP; }

Status lockStatusFor (int error) noexcept
{
    if (error == EWOULDBLOCK) return Status::lockTimeout;
    if (lockIsUnsupported (error)) return Status::lockUnsupported;
    if (error == ENOLCK) return Status::lockUnavailable;
    return Status::ioError;
}

// 排他の flock を、最大 waitMilliseconds 待って取る。0 か、取れなかった理由の errno (EWOULDBLOCK = 待っても取れない) を返す。
int lockExclusively (int handle, int waitMilliseconds)
{
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds (waitMilliseconds > 0 ? waitMilliseconds : 0);
    for (;;)
    {
        int error = injectedLockError();
        if (error == 0)
        {
            if (::flock (handle, LOCK_EX | LOCK_NB) == 0) return 0;
            error = errno;
        }
        if (error == EINTR) continue;
        if (error != EWOULDBLOCK || std::chrono::steady_clock::now() >= deadline) return error;
        std::this_thread::sleep_for (std::chrono::milliseconds (2));
    }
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
    struct stat info;
    if (::lstat (path.c_str(), &info) != 0) return errno == ENOENT || errno == ENOTDIR ? FileStamp {} : unreadableStamp (true);
    return stampOf (info);
}

FileStamp readFile (const std::string& path, std::string& bytes)
{
    FileStamp stamp;
    switch (readRegularFile (path, noReadLimit, LinkPolicy::refuse, bytes, &stamp))
    {
        case ReadStatus::ok:      break;
        case ReadStatus::missing: return FileStamp {};
        default:                  return unreadableStamp (true);
    }
    // 名前がまだこのファイルを指している
    struct stat named;
    if (::lstat (path.c_str(), &named) != 0 || static_cast<std::uint64_t> (named.st_dev) != stamp.device || static_cast<std::uint64_t> (named.st_ino) != stamp.inode)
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
    // O_NONBLOCK: FIFO は相手を待たずに開く (次の fstat で断る)。通常ファイルの読み取りは変わらない
    // O_NOCTTY: 端末のデバイスを開いても、制御端末にしない
    const int flags = O_RDONLY | O_NONBLOCK | O_NOCTTY | O_CLOEXEC | (links == LinkPolicy::refuse ? O_NOFOLLOW : 0);
    do { handle = ::open (path.c_str(), flags); } while (handle < 0 && errno == EINTR);
    if (handle < 0)
    {
        // ELOOP: refuse のときの、名前がシンボリックリンク。ENXIO / EOPNOTSUPP: 開けない種類 (ソケットなど)
        state = errno == ENOENT || errno == ENOTDIR ? ReadStatus::missing
              : errno == ELOOP || errno == ENXIO || errno == EOPNOTSUPP ? ReadStatus::notRegularFile : ReadStatus::ioError;
        return;
    }
    struct stat info;
    if (::fstat (handle, &info) != 0) state = ReadStatus::ioError;
    else if (! S_ISREG (info.st_mode)) state = ReadStatus::notRegularFile;
    else if (limit >= 0 && static_cast<std::int64_t> (info.st_size) > limit) state = ReadStatus::tooLarge;
    else
    {
        opened = stampOf (info);
        state = ReadStatus::ok;
        return;
    }
    ::close (handle);
    handle = -1;
}

RegularFileReader::~RegularFileReader()
{
    if (handle >= 0) ::close (handle);
}

std::int64_t RegularFileReader::read (void* destination, std::int64_t maxCount)
{
    if (state != ReadStatus::ok || maxCount < 0) return -1;
    // 上限の 1 バイト先までは読む: 開いた後に伸びて上限を超えたことを見つけるため
    if (limit >= 0 && maxCount > limit + 1 - total) maxCount = limit + 1 - total;
    if (maxCount == 0) return 0;
    for (;;)
    {
        const auto n = ::read (handle, destination, static_cast<std::size_t> (maxCount));
        if (n < 0 && errno == EINTR) continue;
        if (n < 0) { state = ReadStatus::ioError; return -1; }
        total += static_cast<std::int64_t> (n);
        if (limit >= 0 && total > limit) { state = ReadStatus::tooLarge; return -1; }
        return static_cast<std::int64_t> (n);
    }
}

ReadStatus RegularFileReader::finish()
{
    if (state != ReadStatus::ok) return state;
    struct stat after;
    if (::fstat (handle, &after) != 0) return state = ReadStatus::ioError;
    if (! opened.matches (stampOf (after)) || total != opened.size) return state = ReadStatus::changed;
    return state;
}

ReadStatus readRegularFile (const std::string& path, std::int64_t maxBytes, LinkPolicy links, std::string& bytes, FileStamp* stamp)
{
    bytes.clear();
    RegularFileReader reader (path, maxBytes, links);
    if (reader.status() == ReadStatus::ok)
    {
        // 大きさは開いたときに分かっている。確保はその分だけ (上限の分ではない)。上限なしで巨大なファイルを読むときに、
        // 先に全体を確保しようとして失敗しないよう、先取りは 16 MiB まで (残りは読みながら伸びる)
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
    const std::string folder = folderOf (target);
    int lastError = 0;
    // O_EXCL: 使われている名前 (ほかの書き手のもの、何でも) は開かず、切り詰めず、消さない
    for (int attempt = 0; attempt < 16 && handle < 0; ++attempt)
    {
       #if CHEEBOW_AUDIO_FILE_FAULTS
        const std::string name = folder + "/"
                               + (attempt < injectedCollisions() ? std::string (testing::FileFaults::collisionName)
                                                                 : options.temporaryPrefix + randomHex() + ".tmp");
       #else
        const std::string name = folder + "/" + options.temporaryPrefix + randomHex() + ".tmp";
       #endif
        if (const int injected = injectedCreateError(); injected != 0)
        {
            lastError = injected;
            break;
        }
        handle = ::open (name.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0644);
        if (handle >= 0)
        {
            temporary = name;
            struct stat info;
            if (::fstat (handle, &info) == 0)
            {
                temporaryDevice = static_cast<std::uint64_t> (info.st_dev);
                temporaryInode = static_cast<std::uint64_t> (info.st_ino);
            }
            break;
        }
        lastError = errno;
        if (lastError != EEXIST && lastError != EINTR) break;
    }
    if (handle < 0) fail (Stage::createTemporary, lastError);
}

SafeFileWriter::~SafeFileWriter()
{
    discardTemporary(); // 開いていれば、開いているファイルと照合してから消す
    if (handle >= 0) ::close (handle);
}

void SafeFileWriter::fail (Stage stage, int error) noexcept
{
    if (failed) return; // 最初の失敗を報告する
    failed = true;
    failedStage = stage;
    failedError = error;
}

// 自分の一時ファイルだけを消す: 名前がまだ自分のファイル (デバイスと inode) を指しているときだけ。
// FAT32 などでは、空のファイルに書くと inode 番号が変わる。開いている間は開いているファイルそのものと比べ、
// 閉じたあとは閉じる直前の番号と比べる。
void SafeFileWriter::discardTemporary() noexcept
{
    if (temporary.empty() || published) return;
    if (handle >= 0)
    {
        struct stat open;
        if (::fstat (handle, &open) == 0)
        {
            temporaryDevice = static_cast<std::uint64_t> (open.st_dev);
            temporaryInode = static_cast<std::uint64_t> (open.st_ino);
        }
    }
    hookBeforeDiscard (temporary);
    struct stat info;
    if (::lstat (temporary.c_str(), &info) == 0 && static_cast<std::uint64_t> (info.st_dev) == temporaryDevice
        && static_cast<std::uint64_t> (info.st_ino) == temporaryInode)
        ::unlink (temporary.c_str());
    temporary.clear();
}

bool SafeFileWriter::write (const void* data, std::size_t numBytes)
{
    if (failed || finished || handle < 0)
    {
        fail (Stage::write, EBADF);
        return false;
    }
    const char* bytes = static_cast<const char*> (data);
    std::size_t done = 0;
    while (done < numBytes)
    {
        std::size_t chunk = numBytes - done;
        if (const int most = injectedMaxPerWrite(); most > 0 && chunk > static_cast<std::size_t> (most)) chunk = static_cast<std::size_t> (most);
        if (const auto limit = injectedWriteLimit(); limit >= 0)
        {
            if (bytesWritten >= limit)
            {
                fail (Stage::write, ENOSPC);
                return false;
            }
            if (static_cast<std::int64_t> (chunk) > limit - bytesWritten) chunk = static_cast<std::size_t> (limit - bytesWritten);
        }
        const auto written = ::write (handle, bytes + done, chunk);
        if (written < 0 && errno == EINTR) continue;
        if (written <= 0)
        {
            fail (Stage::write, written < 0 ? errno : EIO);
            return false;
        }
        done += static_cast<std::size_t> (written); // 部分書き込みは続きを書く
        bytesWritten += static_cast<std::int64_t> (written);
    }
    return true;
}

bool SafeFileWriter::seek (std::int64_t position)
{
    if (failed || finished || handle < 0 || position < 0)
    {
        fail (Stage::write, failed || finished || handle < 0 ? EBADF : EINVAL);
        return false;
    }
    if (::lseek (handle, static_cast<off_t> (position), SEEK_SET) != static_cast<off_t> (position))
    {
        fail (Stage::write, errno != 0 ? errno : EIO);
        return false;
    }
    return true;
}

Result SafeFileWriter::finish()
{
    if (! finished)
    {
        finished = true;
        if (handle >= 0)
        {
            // fsync は、報告される失敗 (満杯のディスクなど) のために呼ぶ。電源断への約束ではない
            if (! failed)
            {
                if (injectedSyncFailure()) fail (Stage::sync, EIO);
                else if (::fsync (handle) != 0) fail (Stage::sync, errno);
            }
            struct stat written; // 閉じる直前の識別 (後片付けの照合に使う。FAT では書いたあとに変わっている)
            if (::fstat (handle, &written) == 0)
            {
                temporaryDevice = static_cast<std::uint64_t> (written.st_dev);
                temporaryInode = static_cast<std::uint64_t> (written.st_ino);
            }
            const int closed = ::close (handle);
            const int closeError = errno;
            handle = -1;
            if (closed != 0) fail (Stage::close, closeError);
            else if (injectedCloseFailure()) fail (Stage::close, EIO);
        }
        if (failed) discardTemporary();
    }
    if (! failed) return success();
    switch (failedStage)
    {
        case Stage::createTemporary:
            return make (Status::ioError, failedStage, failedError, "the temporary file could not be created in " + folderOf (target));
        case Stage::sync:
        case Stage::close:
            return make (Status::ioError, failedStage, failedError, "the file could not be written to the disk (is the disk full?): " + target);
        // 列挙を全部書く (default を使わない): 製品が -Wswitch-enum でコンパイルしても警告が出ないように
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
    return make (Status::ioError, failedStage, failedError, "the file could not be written (is the disk full?): " + target);
}

Result SafeFileWriter::notReady() const
{
    if (failed) return const_cast<SafeFileWriter*> (this)->finish();
    if (published) return make (Status::ioError, Stage::publish, 0, "the file was already published: " + target);
    return make (Status::ioError, Stage::publish, 0, "finish() must succeed before the file is published: " + target);
}

Result SafeFileWriter::publishAsNew (NewFileGuarantee guarantee)
{
    if (! finished || failed || published) return notReady();
    auto result = moveFileAsNew (temporary, target, guarantee);
    published = result.ok();
    return result;
}

Result SafeFileWriter::publishReplacing (const FileStamp& agreed, int lockWaitMilliseconds)
{
    if (! finished || failed || published) return notReady();
    if (! agreed.exists || agreed.unreadable) return changedResult (target, "replaced");

    // ロックは置き換える対象のファイルに取る。同じファイルを置き換えようとするほかの書き手はここで待ち、
    // 待ち終わると、名前が別のファイル (この置換の結果) を指していることに気づく。
    const int existing = ::open (target.c_str(), O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
    if (existing < 0)
    {
        const int error = errno;
        if (error == ENOENT || error == ELOOP) return changedResult (target, "replaced");
        return make (Status::ioError, Stage::check, error, nameOf (target) + " could not be opened, so it was not replaced");
    }
    Result result;
    if (const int error = lockExclusively (existing, lockWaitMilliseconds); error != 0)
    {
        const auto status = lockStatusFor (error);
        result = make (status, Stage::lock, error,
                       status == Status::lockUnsupported ? nameOf (target) + " is on a disk without file locks, so it cannot be replaced safely; nothing was changed"
                       : status == Status::lockTimeout   ? nameOf (target) + " is being replaced by someone else; nothing was changed"
                                                         : nameOf (target) + " could not be locked; nothing was changed");
    }
    else
    {
        hookBeforeReplace();
        struct stat locked, named;
        FileStamp now;
        std::string ignored;
        const bool same = ::fstat (existing, &locked) == 0 && ::lstat (target.c_str(), &named) == 0 && sameFile (locked, named);
        if (same) now = agreed.hasContentHash ? readFile (target, ignored) : stampOf (named);
        if (! same || now.device != static_cast<std::uint64_t> (locked.st_dev) || now.inode != static_cast<std::uint64_t> (locked.st_ino)
            || ! agreed.matches (now))
            result = changedResult (target, "replaced");
        else if (injectedPublishFailure())
            result = make (Status::ioError, Stage::publish, EIO, "the file could not be saved to " + target);
        else if (::rename (temporary.c_str(), target.c_str()) != 0)
            result = make (Status::ioError, Stage::publish, errno, "the file could not be saved to " + target);
        else
        {
            published = true;
            result = success();
        }
    }
    ::close (existing); // ロックも外れる
    return result;
}

Result SafeFileWriter::publishOver()
{
    if (! finished || failed || published) return notReady();
    // rename(2) は 1 回の操作で、新しいファイルを置くか、古いファイルを残す
    if (injectedPublishFailure()) return make (Status::ioError, Stage::publish, EIO, "the file could not be saved to " + target);
    if (::rename (temporary.c_str(), target.c_str()) != 0) return make (Status::ioError, Stage::publish, errno, "the file could not be saved to " + target);
    published = true;
    return success();
}

Result moveFileAsNew (const std::string& from, const std::string& to, NewFileGuarantee guarantee)
{
    const auto exists = [&to] { return make (Status::targetExists, Stage::publish, EEXIST, "a file with this name already exists: " + to); };
    const auto cannot = [&to] (int error) { return make (Status::ioError, Stage::publish, error, "the file could not be saved to " + to); };
    if (injectedPublishFailure()) return cannot (EIO);

    // 1. 置き換えない改名: 1 回の操作で、何も上書きしない
   #if defined(__APPLE__)
    if (! injectedNoExclusiveRename())
    {
        if (::renamex_np (from.c_str(), to.c_str(), RENAME_EXCL) == 0) return success();
        const int error = errno;
        if (error == EEXIST) return exists();
        if (error != ENOTSUP && error != EOPNOTSUPP && error != EINVAL) return cannot (error);
    }
   #endif

    // 2. ファイルの 2 つ目の名前。名前が使われていれば、これも失敗する
    if (! injectedNoHardLinks())
    {
        if (::link (from.c_str(), to.c_str()) == 0)
        {
            if (! injectedUnlinkAfterLinkFailure() && ::unlink (from.c_str()) == 0) return success();
            const int error = injectedUnlinkAfterLinkFailure() ? EIO : errno;
            // 2 つの名前を持っている。「何も移していない」という報告が正しくなるように、新しい名前を外す
            if (::unlink (to.c_str()) == 0) return cannot (error);
            return success(); // どちらの名前も外せない: ファイルは新しい名前にある (報告すべき事実)
        }
        const int error = errno;
        if (error == EEXIST) return exists();
        if (error != ENOTSUP && error != EOPNOTSUPP && error != EPERM && error != EMLINK) return cannot (error);
    }

    // 3. どちらもない (exFAT、一部のネットワーク共有)
    if (guarantee == NewFileGuarantee::atomic)
        return make (Status::unsupported, Stage::publish, ENOTSUP,
                     "this disk cannot create a file in one step without the risk of replacing another; nothing was saved: " + to);
    // 名前を確保する方式がほかの書き手を締め出せるのは、書き手が FolderLock を持つから。呼んだスレッドが、to を含むフォルダー
    // (親、またはその上) の FolderLock を持っていなければ、この方式を使わない (atomic と同じく保存しない。K-3)
    if (! thisThreadHoldsFolderLockOver (to))
        return make (Status::unsupported, Stage::publish, ENOTSUP,
                     "this disk cannot create a file in one step, and the reserved-name method needs this thread to hold the lock "
                     "of a folder that contains the file; nothing was saved: " + to);

    // 名前を自分の空のファイルで確保し (使われていれば失敗する)、その上へ移す
    const int placeholder = ::open (to.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0644);
    if (placeholder < 0) return errno == EEXIST ? exists() : cannot (errno);
    const auto stillOurs = [placeholder, &to] {
        struct stat ours, named;
        return ::fstat (placeholder, &ours) == 0 && ::lstat (to.c_str(), &named) == 0 && sameFile (ours, named) && named.st_size == 0
            && ours.st_size == 0;
    };
    const int lockError = ::flock (placeholder, LOCK_EX | LOCK_NB) == 0 ? 0 : errno;
    bool moved = false;
    int moveError = 0;
    if (lockError == 0 || lockIsUnsupported (lockError))
    {
        hookBeforeReservedMove();
        // できるだけ遅く確かめる。名前がほかのものになっていたら、それは置き換えてよいものではない
        if (stillOurs())
        {
            moved = ::rename (from.c_str(), to.c_str()) == 0;
            if (! moved) moveError = errno;
        }
    }
    const bool ours = stillOurs();
    if (! moved && ours) ::unlink (to.c_str()); // 確保した名前を返す (まだ自分の空のファイルのときだけ)
    ::close (placeholder);
    if (moved) return success();
    if (! ours)
    {
        // 名前がほかのものになった (差し替え、書き込み): targetExists。確保した名前が消されて、今は何もない: 書けなかった (ENOENT)
        struct stat now;
        if (::lstat (to.c_str(), &now) != 0 && errno == ENOENT) return cannot (ENOENT);
        return exists();
    }
    return cannot (moveError != 0 ? moveError : lockError);
}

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
    if (::unlink (path.c_str()) != 0)
    {
        const int error = errno;
        if (error == ENOENT) return changedResult (path, "deleted");
        return make (Status::ioError, Stage::remove, error, "the file could not be deleted: " + path);
    }
    return success();
}

// ============================================================================ FolderLock
namespace
{
// このプロセスで持っているロック (持ち主のオブジェクト、鍵ファイル、取ったスレッド)。同じスレッドが同じロックを 2 回取ろうとしたら、
// 待たずに断る。記録は持ち主のオブジェクトで識別し、破棄のときはそのオブジェクトの記録だけを消す
// (別のスレッドで破棄しても、記録が残ったり、ほかのロックの記録を消したりしない。K-1)。
struct HeldLock
{
    const FolderLock* owner;
    std::uint64_t device, inode;             // 鍵ファイル
    std::uint64_t folderDevice, folderInode; // ロックしたフォルダー (thisThreadHoldsFolderLockOver が使う)
    std::thread::id thread;
};
std::mutex& heldMutex() { static std::mutex m; return m; }
std::vector<HeldLock>& heldLocks() { static std::vector<HeldLock> v; return v; }
} // namespace

FolderLock::FolderLock (const std::string& folder, const std::string& lockFileName, int waitMilliseconds)
{
    const std::string nothing = "; nothing was changed";
    struct stat folderInfo;
    const int statResult = ::stat (folder.c_str(), &folderInfo);
    if (statResult != 0 || ! S_ISDIR (folderInfo.st_mode))
    {
        result = make (Status::ioError, Stage::lockFolder, statResult != 0 ? errno : ENOTDIR, "the folder " + folder + " does not exist" + nothing);
        return;
    }
    const std::string path = folder + "/" + lockFileName;
    handle = ::open (path.c_str(), O_RDWR | O_CREAT | O_NOFOLLOW | O_CLOEXEC, 0644);
    if (handle < 0)
    {
        result = make (Status::ioError, Stage::lockFile, errno, "the folder " + folder + " cannot be locked (the lock file cannot be opened)" + nothing);
        return;
    }
    struct stat info;
    if (::fstat (handle, &info) != 0)
    {
        result = make (Status::ioError, Stage::lockFile, errno, "the folder " + folder + " cannot be locked (the lock file cannot be examined)" + nothing);
        ::close (handle);
        handle = -1;
        return;
    }
    device = static_cast<std::uint64_t> (info.st_dev);
    inode = static_cast<std::uint64_t> (info.st_ino);
    {
        const std::lock_guard<std::mutex> g (heldMutex());
        for (const auto& h : heldLocks())
            if (h.device == device && h.inode == inode && h.thread == std::this_thread::get_id())
            {
                result = make (Status::lockRecursive, Stage::lock, EDEADLK, "this thread already holds the lock of " + folder + nothing);
                ::close (handle);
                handle = -1;
                return;
            }
    }
    if (const int error = lockExclusively (handle, waitMilliseconds); error != 0)
    {
        const auto status = lockStatusFor (error);
        result = make (status, Stage::lock, error,
                       status == Status::lockTimeout       ? "the folder " + folder + " is busy (another instance is changing it)" + nothing
                       : status == Status::lockUnsupported ? "the folder " + folder + " is on a disk without file locks, so it cannot be changed safely" + nothing
                       : status == Status::lockUnavailable ? "the system has no file lock to spare at the moment" + nothing
                                                           : "the folder " + folder + " could not be locked" + nothing);
        ::close (handle);
        handle = -1;
        return;
    }
    {
        const std::lock_guard<std::mutex> g (heldMutex());
        heldLocks().push_back ({ this, device, inode, static_cast<std::uint64_t> (folderInfo.st_dev),
                                 static_cast<std::uint64_t> (folderInfo.st_ino), std::this_thread::get_id() });
    }
    result = success();
}

bool thisThreadHoldsFolderLockOver (const std::string& path)
{
    // path のフォルダーを実際のパスにして (シンボリックリンクと ".." を解いて)、そこから根までをたどる
    const auto slash = path.find_last_of ('/');
    const std::string folder = slash == std::string::npos ? std::string (".") : slash == 0 ? std::string ("/") : path.substr (0, slash);
    char resolved[PATH_MAX];
    if (::realpath (folder.c_str(), resolved) == nullptr) return false;
    std::string dir = resolved;
    const auto me = std::this_thread::get_id();
    const std::lock_guard<std::mutex> g (heldMutex());
    bool holdsAny = false;
    for (const auto& h : heldLocks()) holdsAny = holdsAny || h.thread == me;
    if (! holdsAny) return false;
    for (;;)
    {
        struct stat info;
        if (::stat (dir.c_str(), &info) == 0)
            for (const auto& h : heldLocks())
                if (h.thread == me && h.folderDevice == static_cast<std::uint64_t> (info.st_dev)
                    && h.folderInode == static_cast<std::uint64_t> (info.st_ino))
                    return true;
        if (dir == "/" || dir.empty()) return false;
        const auto up = dir.find_last_of ('/');
        dir = up == 0 || up == std::string::npos ? std::string ("/") : dir.substr (0, up);
    }
}

FolderLock::~FolderLock()
{
    if (handle < 0) return;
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
    ::close (handle); // ロックが外れる。鍵ファイルは残す
}

#elif ! defined(_WIN32) // ============================================================ POSIX でも Windows でもない環境: 保存しない
// (Windows の実装は SafeFileWindows.cpp にある)
namespace
{
Result notHere() { return make (Status::unsupported, Stage::none, 0, "safe file writing is not available on this platform; nothing was saved"); }
} // namespace
FileStamp FileStamp::of (const std::string&, StampContent) { FileStamp s; s.unreadable = true; return s; }
FileStamp readFile (const std::string&, std::string& bytes) { bytes.clear(); FileStamp s; s.unreadable = true; return s; }
const char* toString (ReadStatus) noexcept { return "ioError"; }
RegularFileReader::RegularFileReader (const std::string&, std::int64_t maxBytes, LinkPolicy) : limit (maxBytes) {}
RegularFileReader::~RegularFileReader() = default;
std::int64_t RegularFileReader::read (void*, std::int64_t) { return -1; }
ReadStatus RegularFileReader::finish() { return state; }
ReadStatus readRegularFile (const std::string&, std::int64_t, LinkPolicy, std::string& bytes, FileStamp*) { bytes.clear(); return ReadStatus::ioError; }
SafeFileWriter::SafeFileWriter (std::string t, WriterOptions) : target (std::move (t)) { failed = true; }
SafeFileWriter::~SafeFileWriter() = default;
void SafeFileWriter::fail (Stage, int) noexcept {}
void SafeFileWriter::discardTemporary() noexcept {}
bool SafeFileWriter::write (const void*, std::size_t) { return false; }
bool SafeFileWriter::seek (std::int64_t) { return false; }
Result SafeFileWriter::finish() { return notHere(); }
Result SafeFileWriter::notReady() const { return notHere(); }
Result SafeFileWriter::publishAsNew (NewFileGuarantee) { return notHere(); }
Result SafeFileWriter::publishReplacing (const FileStamp&, int) { return notHere(); }
Result SafeFileWriter::publishOver() { return notHere(); }
Result moveFileAsNew (const std::string&, const std::string&, NewFileGuarantee) { return notHere(); }
bool thisThreadHoldsFolderLockOver (const std::string&) { return false; }
Result writeNewFile (const std::string&, std::string_view, NewFileGuarantee, const WriterOptions&) { return notHere(); }
Result replaceFile (const std::string&, std::string_view, const FileStamp&, int, const WriterOptions&) { return notHere(); }
Result writeOver (const std::string&, std::string_view, const WriterOptions&) { return notHere(); }
Result removeIfUnchanged (const std::string&, const FileStamp&) { return notHere(); }
FolderLock::FolderLock (const std::string&, const std::string&, int) { result = notHere(); }
FolderLock::~FolderLock() = default;
#endif
} // namespace cheebow::audio::files
