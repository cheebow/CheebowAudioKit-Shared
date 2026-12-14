// SPDX-License-Identifier: AGPL-3.0-or-later
// テスト用の信号解析 (JUCE 非依存、ヘッダーのみ)。テスト専用で、オーディオスレッドでは使わない (確保する)。
// 由来: POLYBRISK tests/TestHelpers.{h,cpp} (docs/REUSE_LOG.md)。
//   - estimateFrequency / dcOffset / rms / maxAbsDelta / magnitudeNear / worstInharmonicDb は写し
//     (juce::AudioBuffer と juce::Decibels への依存を外した)。
//   - magnitudeSpectrum は juce::dsp::FFT を使わない実装に書き直した。窓は同じ 4 項 Blackman-Harris だが、
//     振幅の絶対値のスケールは元と一致しない。比 (dB 差) で使うこと。
#pragma once

#include <algorithm>
#include <cmath>
#include <complex>
#include <cstddef>
#include <cstring>
#include <vector>

namespace cheebow::audio::test
{
/** 立ち上がりゼロクロス間の平均周期から基本周波数 (Hz) を推定する。 */
inline double estimateFrequency (const float* samples, int numSamples, double sampleRate)
{
    double firstCrossing = -1.0;
    double lastCrossing = -1.0;
    int crossings = 0;

    for (int i = 1; i < numSamples; ++i)
    {
        const float a = samples[i - 1];
        const float b = samples[i];

        if (a < 0.0f && b >= 0.0f)
        {
            const double position = (i - 1) + static_cast<double> (-a) / static_cast<double> (b - a);

            if (firstCrossing < 0.0)
                firstCrossing = position;

            lastCrossing = position;
            ++crossings;
        }
    }

    if (crossings < 2 || lastCrossing <= firstCrossing)
        return 0.0;

    return (crossings - 1) * sampleRate / (lastCrossing - firstCrossing);
}

inline bool allFinite (const float* samples, int numSamples)
{
    for (int i = 0; i < numSamples; ++i)
        if (! std::isfinite (samples[i]))
            return false;

    return true;
}

inline float peakLevel (const float* samples, int numSamples)
{
    float m = 0.0f;

    for (int i = 0; i < numSamples; ++i)
        m = std::max (m, std::abs (samples[i]));

    return m;
}

inline double dcOffset (const float* samples, int numSamples)
{
    double sum = 0.0;

    for (int i = 0; i < numSamples; ++i)
        sum += static_cast<double> (samples[i]);

    return numSamples > 0 ? sum / numSamples : 0.0;
}

inline double rms (const float* samples, int numSamples)
{
    double sum = 0.0;

    for (int i = 0; i < numSamples; ++i)
        sum += static_cast<double> (samples[i]) * static_cast<double> (samples[i]);

    return numSamples > 0 ? std::sqrt (sum / numSamples) : 0.0;
}

/** 隣り合うサンプルの差の最大値 (クリックの検出)。 */
inline float maxAbsDelta (const float* samples, int numSamples)
{
    float m = 0.0f;

    for (int i = 1; i < numSamples; ++i)
        m = std::max (m, std::abs (samples[i] - samples[i - 1]));

    return m;
}

inline double gainToDb (double gain, double floorDb = -200.0)
{
    return gain > 0.0 ? std::max (floorDb, 20.0 * std::log10 (gain)) : floorDb;
}

/** Blackman-Harris 窓をかけた振幅スペクトル (長さ 2^order / 2 + 1)。samples は 2^order 個以上あること。 */
inline std::vector<float> magnitudeSpectrum (const float* samples, int order)
{
    const auto size = static_cast<std::size_t> (1) << order;
    const double twoPi = 6.283185307179586476925286766559;
    std::vector<std::complex<double>> data (size);

    for (std::size_t i = 0; i < size; ++i)
    {
        const double x = twoPi * static_cast<double> (i) / static_cast<double> (size - 1);
        const double window = 0.35875 - 0.48829 * std::cos (x) + 0.14128 * std::cos (2.0 * x) - 0.01168 * std::cos (3.0 * x);
        data[i] = static_cast<double> (samples[i]) * window;
    }

    // ビット反転の並べ替えと、反復型の radix-2 FFT
    for (std::size_t i = 1, j = 0; i < size; ++i)
    {
        std::size_t bit = size >> 1;

        for (; (j & bit) != 0; bit >>= 1)
            j ^= bit;

        j ^= bit;

        if (i < j)
            std::swap (data[i], data[j]);
    }

    for (std::size_t length = 2; length <= size; length <<= 1)
    {
        const double angle = -twoPi / static_cast<double> (length);
        const std::complex<double> step (std::cos (angle), std::sin (angle));

        for (std::size_t start = 0; start < size; start += length)
        {
            std::complex<double> w (1.0, 0.0);

            for (std::size_t k = 0; k < length / 2; ++k)
            {
                const auto u = data[start + k];
                const auto v = data[start + k + length / 2] * w;
                data[start + k] = u + v;
                data[start + k + length / 2] = u - v;
                w *= step;
            }
        }
    }

    std::vector<float> magnitudes (size / 2 + 1);

    for (std::size_t i = 0; i < magnitudes.size(); ++i)
        magnitudes[i] = static_cast<float> (std::abs (data[i]));

    return magnitudes;
}

/** 指定周波数の近傍 (±searchBins) の最大振幅。 */
inline float magnitudeNear (const std::vector<float>& spectrum, double sampleRate, double frequency, int searchBins = 3)
{
    const double binHz = sampleRate / static_cast<double> ((spectrum.size() - 1) * 2);
    const int centre = static_cast<int> (std::round (frequency / binHz));
    float m = 0.0f;

    for (int b = centre - searchBins; b <= centre + searchBins; ++b)
        if (b >= 0 && b < static_cast<int> (spectrum.size()))
            m = std::max (m, spectrum[static_cast<std::size_t> (b)]);

    return m;
}

/** 基本波に対する「倍音以外の成分」の最大レベル (dB)。エイリアシングの指標。 */
inline double worstInharmonicDb (const std::vector<float>& spectrum, double sampleRate, double fundamental,
                                 double maxFrequency = 1.0e9)
{
    const double binHz = sampleRate / static_cast<double> ((spectrum.size() - 1) * 2);
    const float reference = magnitudeNear (spectrum, sampleRate, fundamental);
    const int guard = 8; // Blackman-Harris のメインローブ幅を除外
    float worst = 0.0f;

    for (int b = static_cast<int> (30.0 / binHz); b < static_cast<int> (spectrum.size()); ++b)
    {
        const double f = b * binHz;

        if (f > maxFrequency)
            break;

        const double nearestHarmonic = std::round (f / fundamental) * fundamental;

        if (nearestHarmonic >= fundamental * 0.5 && std::abs (f - nearestHarmonic) <= guard * binHz)
            continue;

        worst = std::max (worst, spectrum[static_cast<std::size_t> (b)]);
    }

    return reference > 0.0f ? gainToDb (static_cast<double> (worst) / static_cast<double> (reference)) : 0.0;
}

/** 2 つの出力がビット単位で同じか (ブロック分割に依存しないことの検査など)。違う最初の位置を返す。なければ -1。
    ビットで比べるので、+0 と -0 は別、同じビット列の NaN どうしは同じと扱う。 */
inline long long firstDifference (const float* a, const float* b, long long numSamples)
{
    for (long long i = 0; i < numSamples; ++i)
        if (std::memcmp (a + i, b + i, sizeof (float)) != 0)
            return i;

    return -1;
}
} // namespace cheebow::audio::test
