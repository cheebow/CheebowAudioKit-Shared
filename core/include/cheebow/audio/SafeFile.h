// SPDX-License-Identifier: AGPL-3.0-or-later
// 既にあるファイルを壊さずに書く (Q03)。テキストもバイナリーも、バイト列として扱う。JUCE に依存しない。
//
//   1. 書く内容は、対象と同じフォルダーに O_CREAT | O_EXCL で作った、この書き手だけの一時ファイルへ入れる。
//      名前が使われていれば (ほかの書き手のものでも、何でも) 開かず、消さず、別の名前を試す。
//   2. 書き込み (部分書き込みは続きを書く)、fsync、close の結果をすべて確かめる。
//   3. そのあとで、1 回の操作で本当の名前を与える。公開の方式は 3 つ (下の「公開の 3 方式」)。
//   4. どこで失敗しても、消すのは自分の一時ファイルだけ (作ったときの inode と同じものだけ)。対象は元のまま。
// コピーへのフォールバックはしない (途中で失敗したコピーは、正しいファイルを壊れたファイルに変える)。
//
// 公開の 3 方式と保証:
//   publishAsNew       新規作成。その名前に何もないときだけ名前を与える。何も置き換えない。
//                      強さはディスクによる (moveFileAsNew)。NewFileGuarantee::atomic (既定) は、1 回のシステムコールで
//                      「なければ作る」ができるディスクでだけ行い、できなければ unsupported を返す (保存しない)。
//                      cooperative は、それができないディスク (exFAT など) で、名前を空のファイルで確保してから移す。
//                      この方式は、Kit の約束に従う書き手 (同じ一時ファイルの規則と FolderLock を使うもの) に対しては
//                      置き換えないことを保証するが、約束に従わないプログラムに対しては、システムコール 1 回分の窓が残る。
//                      その前提 (書き手がフォルダーのロックを持つ) を Kit が確かめる: 呼んだスレッドが対象を含むフォルダーの
//                      FolderLock を持っていなければ、cooperative を求めても名前の確保はせず、unsupported を返す (K-3)。
//   publishReplacing   確認済みの置換。利用者が置き換えに同意したときの FileStamp (agreed) と、今の対象が同じときだけ置き換える。
//                      最後の照合 (対象を開いて flock を取った後) より前の変更・削除・差し替えは見つけて置き換えない。
//                      最後の照合から rename までの間は、対象のファイル (その inode) の flock で、同じ inode に flock を取る
//                      書き手 (ほかの publishReplacing) だけを締め出す。これはフォルダーの排他ではない: 新規作成・削除・
//                      publishOver の書き手は締め出さない。フォルダー全体を直列にするには、呼び出し側が FolderLock (安定した
//                      鍵ファイルの flock) を持つ。flock に対応しないディスクでは置き換えない (lockUnsupported)。
//                      前提: agreed は、同意の時点で FileStamp::of で取ったもの。内容の照合が要るなら StampContent::compare で取る。
//   publishOver        ロック保持者の置換。名前にあるものを置き換える (rename(2) は 1 回の操作で、新しいものか古いもののどちらかが残る)。
//                      前提: 呼び出し側がフォルダーの FolderLock を持ち、その中で何を置き換えるかを確かめてあること。
//                      または、利用者がちょうどこの名前の置き換えを、システムの保存ダイアログで確認した直後であること。
//
// 完全には防げないもの (どの方式でも):
//   - この約束 (FolderLock、FileStamp の照合) に従わない書き手 (Finder、ほかのソフト、旧版) が、最後の照合から rename
//     (削除では unlink) までの間に行った変更。照合と rename は 2 つの操作なので、その間に割り込まれると、相手の変更を
//     置き換え得る。この間を完全に防ぐ手段はない。最後の照合より前の変更は見つける。ファイルは必ず完全な形で置き換わる。
//   - 電源断。fsync は失敗を見つけるために呼ぶ (満杯のディスクはここで分かることがある)。F_FULLFSYNC とフォルダーの fsync はしない。
//   - 異常終了。自分の一時ファイル (既定では ".cheebow-<16桁>.tmp") が残り得る。掃除はしない (誰の書きかけか分からないため)。
//
// メッセージスレッドなど、オーディオでないスレッドで使う (ファイル I/O、確保、待ちがある)。オーディオスレッドでは使わない。
// POSIX (macOS) 専用。それ以外では、すべての操作が unsupported を返す (保存しない)。
//
// 由来: FMLUME Source/Presets/SafeFile.* (設計の基準、JUCE 非依存)、FXtend src/SafeFile.* (publishReplacing、
// 一時ファイルの後片付けの確認)。docs/REUSE_LOG.md。
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace cheebow::audio::files
{
// 結果の種類。呼び出し側は status で判断し、message は表示や記録に使う。
enum class Status
{
    ok,
    targetExists,    // 新規作成で、その名前が既に使われている (何も置き換えていない)
    targetChanged,   // 置換・削除で、対象が同意したときのファイルではない (変更・削除・差し替え。何も変えていない)
    lockTimeout,     // ほかの書き手が待ち時間の間ずっとロックを持っていた
    lockUnsupported, // ディスクがファイルのロックに対応しない (ENOTSUP / EOPNOTSUPP)
    lockUnavailable, // システムのロックが足りない (ENOLCK)
    lockRecursive,   // このスレッドが、同じフォルダーのロックを既に持っている (待てば自分を待つことになる)
    unsupported,     // 求めた保証をこのディスク (またはプラットフォーム) では提供できない。保存していない
    ioError          // そのほかの失敗。stage と systemError を見る
};

// 失敗した段階
enum class Stage
{
    none,
    createTemporary, // 一時ファイルの作成
    write,           // 書き込み
    sync,            // fsync
    close,           // close
    publish,         // 名前を与える操作 (rename、renamex_np、link、名前の確保)
    check,           // 対象の確認 (開く、stat、内容の読み取り)
    lock,            // ロックの取得 (flock、同じスレッドの 2 回目の検出)
    remove,          // 削除
    lockFolder,      // FolderLock: 対象のフォルダーがない、またはフォルダーでない (K-2)
    lockFile         // FolderLock: 鍵ファイルを開けない・調べられない (K-2)
};

struct Result
{
    Status status = Status::ioError;
    Stage stage = Stage::none;
    int systemError = 0; // errno (分かれば)
    std::string message; // 英語の説明 (ok のときは空)
    bool ok() const noexcept { return status == Status::ok; }
};

const char* toString (Status) noexcept;
const char* toString (Stage) noexcept;

enum class StampContent
{
    ignore, // 存在と識別情報 (デバイス・inode・サイズ・更新時刻 ns) だけ
    compare // 加えて、内容のハッシュ (全体を読む)
};

// ある時点で、その名前が指していたファイル。利用者が置き換え・削除に同意したときに取り、実行の直前にもう一度比べる。
// 更新時刻だけには頼らない (デバイス・inode・サイズも比べる)。それでもディスクによっては足りない:
//   - FAT32 の更新時刻は 2 秒単位、exFAT は 10 ms 単位。inode はディレクトリの項目の位置から作られ、置き換えのあとも
//     同じ番号になり得る。同じサイズで中身だけが変わったことを、識別情報だけでは見逃し得る。
//   - そのようなディスクで変更を確実に見つけるには StampContent::compare を使う (内容の 64 ビットのハッシュ。偶然の
//     一致は事実上ないが、意図して作った衝突は防がない)。
struct FileStamp
{
    bool exists = false;
    bool unreadable = false; // stat または内容の読み取りに失敗した。どの FileStamp とも一致しない
    std::uint64_t device = 0, inode = 0;
    std::int64_t size = 0, modifiedSeconds = 0, modifiedNanoseconds = 0;
    bool hasContentHash = false;
    std::uint64_t contentHash = 0;

    // シンボリックリンクはたどらない (リンクそのものの情報。compare のときは unreadable)。
    static FileStamp of (const std::string& path, StampContent content = StampContent::ignore);

    // agreed (this) が今のファイル (now) と同じか。this が内容のハッシュを持つときは、now も持ち、一致すること。
    bool matches (const FileStamp& now) const noexcept;
};

// FileStamp の内容のハッシュと同じ計算 (FNV-1a 64 ビット)。読み取った内容が、取った FileStamp のものかを確かめるのに使う。
std::uint64_t contentHash (std::string_view bytes) noexcept;

// ファイル全体を読み、その内容の FileStamp (StampContent::compare) を一緒に返す。読んだ内容と FileStamp は同じファイルのもの
// (読む間に名前が別のファイルを指すようになったら unreadable)。存在しなければ exists = false。
// 通常ファイルだけを読み、シンボリックリンクはたどらない。FIFO やデバイスは、待たずに unreadable (下の RegularFileReader)。
// 大きさの上限はない (上限が要るなら readRegularFile)。
FileStamp readFile (const std::string& path, std::string& bytes);

// ---------------------------------------------------------------------------------------------------------------------
// 開いてから確かめる、上限つきの読み取り (独立コードレビュー 1 の K-1、6H-R1)。
//
// 名前で調べてから開くのではなく、開いたファイルそのものを調べる (調べてから開くまでの間に差し替えられても、調べたものを読む):
//   1. O_NONBLOCK で開く。FIFO は相手を待たずに開き、次の検査で断る (O_NONBLOCK は通常ファイルの読み取りを変えない)。
//   2. fstat で、通常ファイルであること、大きさが上限以下であることを確かめる。FIFO、デバイス、ソケット、フォルダーは
//      読まずに断る (終わりのないデバイスを読み続けない)。
//   3. 上限を超えては読まない (開いた後に伸びたファイルは tooLarge)。
//   4. finish() で、読む間に変わっていないこと (識別情報・大きさ・更新時刻が開いたときと同じ、読んだ長さが大きさと同じ) を確かめる。
// シンボリックリンクは用途で決める: LinkPolicy::refuse は名前がリンクなら断る (共有のフォルダーのプリセット。readFile と同じ)。
// LinkPolicy::follow はたどり、たどった先を同じ規則で調べる (利用者が選んだ場所のファイル)。
// 守らないもの: 通常ファイルとして見える遅いネットワークのファイル、開くこと自体に副作用のあるデバイス。
// ファイル I/O と待ちがある。オーディオスレッドでは使わない。POSIX でなければ ioError。
enum class LinkPolicy { refuse, follow };

enum class ReadStatus
{
    ok,
    missing,        // その名前に何もない
    notRegularFile, // 通常ファイルでない (FIFO、デバイス、ソケット、フォルダー。refuse ではシンボリックリンクも)
    tooLarge,       // 上限より大きい (開いた後に伸びた場合も)
    changed,        // 読む間に変わった (finish)
    ioError         // 開けない・読めない (権限など)
};
const char* toString (ReadStatus) noexcept;

inline constexpr std::int64_t noReadLimit = -1;

class RegularFileReader final
{
public:
    // maxBytes: 読む上限 (noReadLimit なら大きさの上限なし。それでも通常ファイルに限る)
    RegularFileReader (const std::string& path, std::int64_t maxBytes, LinkPolicy links = LinkPolicy::refuse);
    ~RegularFileReader();

    ReadStatus status() const noexcept { return state; }    // ok の間だけ読める
    std::int64_t size() const noexcept { return opened.size; } // 開いたときの大きさ
    const FileStamp& stamp() const noexcept { return opened; } // 開いたファイルの識別情報 (内容のハッシュなし)
    // 最大 maxCount バイトを読む。読んだ数、終わりなら 0、失敗なら -1 (status が理由)。
    std::int64_t read (void* destination, std::int64_t maxCount);
    // 終わりまで読んだ後に呼ぶ。ok は、開いたときのファイルの全体を、変わらないうちに読んだということ。
    ReadStatus finish();

    RegularFileReader (const RegularFileReader&) = delete;
    RegularFileReader& operator= (const RegularFileReader&) = delete;

private:
    int handle = -1;
    ReadStatus state = ReadStatus::ioError;
    FileStamp opened;
    std::int64_t limit = noReadLimit, total = 0;
};

// ファイル全体を読む (上の読み取りの全部。ok 以外では bytes は空)。stamp を渡せば、読んだ内容の FileStamp
// (StampContent::compare と同じ) を入れる。
ReadStatus readRegularFile (const std::string& path, std::int64_t maxBytes, LinkPolicy links, std::string& bytes, FileStamp* stamp = nullptr);

enum class NewFileGuarantee
{
    atomic,     // 1 回の操作で「なければ作る」(renamex_np RENAME_EXCL、または link)。できないディスクでは unsupported
    cooperative // atomic ができなければ、空のファイルで名前を確保して移す (上の説明の窓が残る)。
                // この方式は、呼んだスレッドが対象を含むフォルダー (親、またはその上) の FolderLock を持つときだけ使う。
                // 持っていなければ atomic と同じく unsupported を返す (Kit が確かめる。thisThreadHoldsFolderLockOver。K-3)
};

// このスレッドが、path を含むフォルダー (path の親、またはその上のフォルダー) の FolderLock を持っているか。
// フォルダーは装置番号と inode で比べる (シンボリックリンクや ".." を含む書き方でも同じフォルダーなら同じ)。
// 別のスレッドが持っているロック、ほかのフォルダーのロックは数えない。cooperative の前提の確認に使う。
bool thisThreadHoldsFolderLockOver (const std::string& path);

struct WriterOptions
{
    std::string temporaryPrefix = ".cheebow-"; // 一時ファイルの名前の頭 (製品ごとに変えてよい。"." で始めると一覧に出にくい)
};

class SafeFileWriter
{
public:
    // target のフォルダーは既にあること (作らない)。一時ファイルはここで作る (失敗は finish() が報告する)。
    explicit SafeFileWriter (std::string target, WriterOptions options = {});
    ~SafeFileWriter(); // 公開していなければ、自分の一時ファイルを消す
    SafeFileWriter (const SafeFileWriter&) = delete;
    SafeFileWriter& operator= (const SafeFileWriter&) = delete;

    bool isOpen() const noexcept { return handle >= 0; }
    // 続きに書く。失敗は覚えておき、finish() が報告する。
    bool write (const void* data, std::size_t numBytes);
    bool write (std::string_view bytes) { return write (bytes.data(), bytes.size()); }
    // 次の write の位置を、一時ファイルの先頭から position バイトのところにする (前に書いた部分の書き直し。WAV の
    // ヘッダーのように、長さが分かってから先頭を書く形式のため)。失敗は覚えておき、finish() が報告する (Stage::write)。
    // 書いたバイト数の数え方 (注入口の failWriteAfterBytes) は、位置に関係なく、書いた量の合計。
    bool seek (std::int64_t position);
    // fsync と close。それまでのどこかで失敗していれば失敗を返す。
    Result finish();

    Result publishAsNew (NewFileGuarantee guarantee = NewFileGuarantee::atomic);
    Result publishReplacing (const FileStamp& agreed, int lockWaitMilliseconds = 2000);
    Result publishOver();

    const std::string& targetPath() const noexcept { return target; }
    const std::string& temporaryPath() const noexcept { return temporary; } // 作れなかったときは空

private:
    Result notReady() const;
    void fail (Stage, int error) noexcept;
    void discardTemporary() noexcept;

    std::string target, temporary;
    int handle = -1;
    std::uint64_t temporaryDevice = 0, temporaryInode = 0;
    std::int64_t bytesWritten = 0;
    bool failed = false, finished = false, published = false;
    Stage failedStage = Stage::none;
    int failedError = 0;
};

// 内容をまとめて書いて公開する (SafeFileWriter の 3 方式それぞれ)。
Result writeNewFile (const std::string& target, std::string_view bytes, NewFileGuarantee guarantee = NewFileGuarantee::atomic,
                     const WriterOptions& options = {});
Result replaceFile (const std::string& target, std::string_view bytes, const FileStamp& agreed, int lockWaitMilliseconds = 2000,
                    const WriterOptions& options = {});
Result writeOver (const std::string& target, std::string_view bytes, const WriterOptions& options = {}); // 前提は publishOver と同じ

// 同じフォルダー (同じディスク) の中で、to に何もないときだけ from の名前を to に変える。
//   1. renamex_np (RENAME_EXCL): APFS、HFS+ など。1 回の操作。何も置き換えない。
//   2. link(2) と unlink: ハードリンクを持つディスク。link は名前が使われていれば失敗する。同じ保証。
//   3. (cooperative のときだけ) 空のファイルを O_EXCL で作って名前を確保し、flock を取り、移す直前に「まだ自分の空の
//      ファイルか」を確かめてから rename する。atomic のときは、1 も 2 もできなければ unsupported。
Result moveFileAsNew (const std::string& from, const std::string& to, NewFileGuarantee guarantee = NewFileGuarantee::atomic);

// path が、まだ agreed のファイルであるときだけ消す。前提: 呼び出し側がフォルダーの FolderLock を持つ
// (持たない場合は、照合と削除の間に割り込まれ得る)。
Result removeIfUnchanged (const std::string& path, const FileStamp& agreed);
} // namespace cheebow::audio::files
