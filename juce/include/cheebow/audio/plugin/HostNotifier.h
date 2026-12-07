// SPDX-License-Identifier: AGPL-3.0-or-later
// ホスト (プラグインのラッパー) への通知の中継 (QUALITY_LESSONS Q08、段階 6G)。
// 由来: POLYBRISK src/state/HostNotifier.*、FMLUME Source/Plugin/HostNotifier.*、SONOVEIL Source/Plugin/HostNotifier.* の
// 共通の骨組み (docs/REUSE_LOG.md)。
//
// 状態のロックを持ったままホストを同期的に呼ぶと、ホストがその通知の中で「状態を取得・復元している別のスレッド」を
// 待つ作りのとき、互いに待ち合って止まる。そこで:
//   1. 音色全体の入れ替え (プリセットの適用、状態の復元) は、状態のロックの中でパラメーターまで確定する。
//   2. そのあいだにホストへ出るはずだった通知は、ここがスレッドごとに貯める (Deferral)。
//   3. ロックを離した後、貯めた通知を、同じスレッドから同じ順序で渡す。
//
// 使い方 (プロセッサー):
//   HostNotifier hostNotifier;                        // 最初のメンバー (最初に作り、最後に壊す)
//   void addListener (juce::AudioProcessorListener* l) override    { hostNotifier.add (l); }
//   void removeListener (juce::AudioProcessorListener* l) override { hostNotifier.remove (l); }
//   コンストラクター: juce::AudioProcessor::addListener (&hostNotifier);   デストラクター: …::removeListener (&hostNotifier);
//   適用:  { HostNotifier::Deferral notifications (hostNotifier);   // ロックより先 (外側) に作る
//            const juce::ScopedLock lock (stateLock);  …  }          // ロックを離した後で、通知が渡る
//
// 分担:
//   HostNotifierBase  骨組み。ラッパーのリスナーを預かる、スレッドごとに貯める、入れ子、JUCE と同じ順で 1 つずつ渡す。
//                     JUCE の AudioProcessorListener と、AudioProcessor::addListener / removeListener が仮想であること
//                     (JUCE 9.0.6) への依存は、ここだけにある (JUCE の更新のときに確かめる場所)。
//   方針 (派生クラス)  どの通知を貯めるか、入れ子の扱い、貯めた後で別の音色が適用されていたとき (古くなった値) の扱い。
//                     既存の製品は、製品ごとに違う方針を自分の派生クラスに持つ (意味の違う方針を 1 つにしない)。
//   HostNotifier      標準の方針 (新しい製品はこれを使う): 4 種類すべてを貯め、最も外側が渡し、古くなった値は今の値に
//                     置き換えて渡す (SONOVEIL と同じ)。
//
// スレッドの契約:
//   - add / remove と通知は、どのスレッドから呼んでもよい。一覧は専用のロックで守り、通知の最中には持たない
//     (リスナーは、通知の中で自分を外しても、ほかを足してもよい)。
//   - Deferral はスタックの上に作り、作ったスレッドで、作った逆の順に壊す。貯めるのは、そのスレッドから出た通知だけ。
//     ほかのスレッドからの通知 (ノブ、オートメーション) は、その場で渡る。
//   - 貯めるときに確保する (std::vector)。オーディオスレッドでは Deferral を作らない (ホストへの通知もしない)。
//   - HostNotifierBase は、それを使う Deferral とリスナーの呼び出しより長く生きること。
// 既知の制限 (解決しない。QUALITY_LESSONS Q08): 通常の編集の通知は JUCE のパラメーターのロックを持ったままホストを呼ぶ。
// 通知の中からのプロセッサーの破棄、通知中に破棄のスレッドを待つホストには対応しない。
#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include <atomic>
#include <cstdint>
#include <functional>
#include <vector>

namespace cheebow::audio::plugin
{
class HostNotifierBase : public juce::AudioProcessorListener
{
public:
    ~HostNotifierBase() override = default;

    /** ラッパーのリスナーを預かる (プロセッサーの addListener / removeListener から)。同じものは 1 回だけ入る。 */
    void add (juce::AudioProcessorListener* listener);
    void remove (juce::AudioProcessorListener* listener);

    enum class Kind : std::uint8_t { gestureBegin, changed, gestureEnd, processorChanged };

    /** ホストへの 1 回の通知。 */
    struct Call
    {
        juce::AudioProcessor* processor = nullptr;
        int index = 0;               // processorChanged では 0
        float value = 0.0f;          // changed だけ
        Kind kind = Kind::changed;
        ChangeDetails details;       // processorChanged だけ
        std::uint64_t mark = 0;      // 貯めたときに方針が付ける印 (collected)。付けなければ 0
    };

    /** 生きているあいだ、このスレッドからこの中継へ来た通知 (方針が貯めると決めた種類) を貯める。
        状態のロックより先に (外側のスコープ、または先のメンバーとして) 作ること: ロックを離した後で渡される。
        入れ子にできる (同じスレッドからの再入、別の中継の Deferral との混在)。 */
    class Deferral
    {
    public:
        explicit Deferral (HostNotifierBase& owner);
        /** owner が nullptr なら何もしない (中継を持たない呼び出し元のため)。 */
        explicit Deferral (HostNotifierBase* owner);
        ~Deferral();

    protected:
        /** この範囲の印 (方針が意味を決める。例: この範囲が確定した音色の世代)。渡すときに flush へ届く。 */
        void setMark (std::uint64_t newMark) noexcept { mark = newMark; hasMark = true; }

    private:
        friend class HostNotifierBase;

        HostNotifierBase* owner = nullptr;
        Deferral* previous = nullptr; // このスレッドの 1 つ外側 (どの中継のものでも)
        Deferral* outer = nullptr;    // 同じ中継の 1 つ外側 (Nesting::outermostDelivers のとき、そこへ引き継ぐ)
        std::vector<Call> pending;
        std::uint64_t mark = 0;
        bool hasMark = false;

        JUCE_DECLARE_NON_COPYABLE (Deferral)
    };

    void audioProcessorParameterChanged (juce::AudioProcessor*, int parameterIndex, float newValue) final;
    void audioProcessorChanged (juce::AudioProcessor*, const ChangeDetails&) final;
    void audioProcessorParameterChangeGestureBegin (juce::AudioProcessor*, int parameterIndex) final;
    void audioProcessorParameterChangeGestureEnd (juce::AudioProcessor*, int parameterIndex) final;

protected:
    /** 値の通知 (changed) は必ず貯める。ほかの種類を貯めるか。貯めない種類は、Deferral があってもその場で渡す。 */
    struct Collect
    {
        bool gestures = true;
        bool processorChanged = true;
    };

    enum class Nesting
    {
        outermostDelivers, // 内側は、同じ中継の外側へ引き継ぐ (印があれば印も)。最も外側が壊れるときに渡す
        eachDelivers       // どの Deferral も、自分が壊れるときに自分の分を渡す
    };

    HostNotifierBase (Collect collect, Nesting nesting) noexcept;

    /** 預かっているリスナーへ、JUCE と同じ順 (後から足したものが先) で渡す。一覧のロックは持たない。 */
    void deliver (const Call& call);

    /** 貯めた通知を、貯めた順のまま、何も省かずに渡す (方針の flush から使う。6H-R1、独立コードレビュー 1 の M-4)。
        - isStale (call) が true の値 (貯めた後で別の音色が適用された) は、貯めた値ではなく、そのパラメーターの今の値で渡す。
        - 各パラメーターの最後の値の通知は、渡した後で今の値と照合し、食い違えば今の値でもう一度渡す (最大 8 回)。
          今の値を読んでから渡すまでの間に、別のスレッドの適用とその通知が入っても、ホストに残る値が実際の値と食い違わない
          ようにするため (食い違いが残るのは、照合のたびに値が変わり続ける間だけ)。
        - ジェスチャーと audioProcessorChanged は値を持たないので、そのまま渡す (begin / end の対は崩れない)。
        競合のないとき、渡る通知の列は貯めた列と同じ (照合は、値が違うときにだけ通知を足す)。ただし、貯めた値が
        パラメーターの今の値とビット単位で同じであることが前提: 丸める前の正規化値を通知する製品では、競合がなくても
        照合の通知が 1 つ足される (今の 4 製品は該当しない。独立コードレビュー 2 の S-5)。
        8 回の後は、食い違ったままでも送り直さない (照合のたびに値を書き換えるホストで止まらなくなるのを避ける)。
        照合が働くのは、この関数 (Deferral で貯めた通知) だけ。Deferral のない直接の通知で、リスナーが複数あり、
        先に呼ばれたリスナーが通知の中から値を変えると、後のリスナーには古い値が後から届く (JUCE のリスナーの
        呼び方と同じ。プラグインのラッパーのリスナーはふつう 1 つ。独立コードレビュー 2 への対応、L-16)。 */
    void deliverSettling (const std::vector<Call>& calls, const std::function<bool (const Call&)>& isStale);

    /** このスレッドの、この中継の Deferral すべてに印を付ける (状態のロックの中から)。 */
    void markScopes (std::uint64_t mark) noexcept;

    /** 通知を貯める直前 (貯めるスレッド、ふつうは状態のロックの中)。方針が call.mark を付けられる。 */
    virtual void collected (Call& call) noexcept;

    /** 貯めた通知を渡す (Deferral が壊れるとき。貯めるのはもう止めてあるので、ここからの通知はその場で渡るか、
        外側が貯める)。calls は貯めた順。方針が、どれを・どの値で deliver するかを決める。 */
    virtual void flush (const std::vector<Call>& calls, bool hasMark, std::uint64_t mark) = 0;

private:
    juce::AudioProcessorListener* listenerAt (int index) const;
    int numListeners() const;
    Deferral* collecting() const noexcept;
    void pass (Call call);

    const Collect collect;
    const Nesting nesting;
    mutable juce::CriticalSection listenerLock; // 一覧を触るあいだだけ。通知の最中には持たない
    juce::Array<juce::AudioProcessorListener*> listeners;

    JUCE_DECLARE_NON_COPYABLE (HostNotifierBase)
};

/** 標準の方針。値・ジェスチャー・audioProcessorChanged を貯め、最も外側の Deferral が、同じ順序で渡す。何も省かない。
    値は貯めたときのものを渡す。ただし、貯めた後で別の音色が適用されていたら (soundApplied の通し番号が変わっていたら)、
    古い値を新しい音色の後に渡さないよう、そのパラメーターの今の値を渡す (呼び出しを省くと、変わったパラメーターだけを
    通知する製品では、その通知が失われる)。ジェスチャーと audioProcessorChanged は値を持たないので、そのまま渡す。 */
class HostNotifier final : public HostNotifierBase
{
public:
    HostNotifier() noexcept : HostNotifierBase (Collect { true, true }, Nesting::outermostDelivers) {}

    /** 状態のロックの中で、音色の全体 (または一部) の適用を始めるときに呼ぶ。serial は、適用のたびに変わる通し番号
        (プロセッサーが状態のロックの下で数える)。 */
    void soundApplied (std::uint64_t serial) noexcept { appliedSerial.store (serial); }

private:
    void collected (Call& call) noexcept override { call.mark = appliedSerial.load(); }
    void flush (const std::vector<Call>& calls, bool hasMark, std::uint64_t mark) override;

    std::atomic<std::uint64_t> appliedSerial { 0 };
};
} // namespace cheebow::audio::plugin
