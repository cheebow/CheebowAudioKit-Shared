// SPDX-License-Identifier: AGPL-3.0-or-later
// ウインドウのリサイズ: 基準の大きさで組んだ画面を、縦横比を保って拡大縮小する (POLYBRISK と同じ方式)。
// 製品が基準の大きさと倍率の範囲を決める。部品を並べ直す方式 (レスポンシブ) を選ぶ製品は、これを使わなくてよい。
//
//   // エディターのコンストラクター
//   ui::configureResize (*this, { 900, 560, 0.7f, 2.0f, true });   // 基準の大きさ、70%〜200%、縦横比固定
//   setSize (900, 560);
//   // resized()
//   ui::layoutScaled (content, getLocalBounds(), 900, 560);   // content は常に 900 x 560 の座標で組む
//
// 由来: POLYBRISK src/PluginEditor.cpp (setResizable、setFixedAspectRatio、setResizeLimits、content の拡大縮小)
// (docs/REUSE_LOG.md)。
#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

namespace cheebow::audio::ui
{
struct ResizeLimits
{
    int baseWidth = 900;
    int baseHeight = 560;
    float minScale = 0.7f;
    float maxScale = 2.0f;
    bool keepAspectRatio = true;
};

inline void applyResizeLimits (juce::ComponentBoundsConstrainer& constrainer, const ResizeLimits& limits)
{
    if (limits.keepAspectRatio) constrainer.setFixedAspectRatio (static_cast<double> (limits.baseWidth) / static_cast<double> (limits.baseHeight));
    constrainer.setSizeLimits (juce::roundToInt (static_cast<float> (limits.baseWidth) * limits.minScale),
                               juce::roundToInt (static_cast<float> (limits.baseHeight) * limits.minScale),
                               juce::roundToInt (static_cast<float> (limits.baseWidth) * limits.maxScale),
                               juce::roundToInt (static_cast<float> (limits.baseHeight) * limits.maxScale));
}

// エディターをリサイズ可能にし、倍率の範囲と縦横比を設定する。大きさそのものは呼び出し側が setSize する。
inline void configureResize (juce::AudioProcessorEditor& editor, const ResizeLimits& limits)
{
    editor.setResizable (true, true);
    if (auto* constrainer = editor.getConstrainer()) applyResizeLimits (*constrainer, limits);
}

inline float scaleFor (juce::Rectangle<int> area, int baseWidth, int baseHeight)
{
    return juce::jmin (static_cast<float> (area.getWidth()) / static_cast<float> (baseWidth),
                       static_cast<float> (area.getHeight()) / static_cast<float> (baseHeight));
}

// content を基準の大きさ (baseWidth x baseHeight) のまま、area に収まる最大の倍率で中央に置く。
inline void layoutScaled (juce::Component& content, juce::Rectangle<int> area, int baseWidth, int baseHeight)
{
    const float scale = scaleFor (area, baseWidth, baseHeight);
    const float x = static_cast<float> (area.getX()) + (static_cast<float> (area.getWidth()) - static_cast<float> (baseWidth) * scale) * 0.5f;
    const float y = static_cast<float> (area.getY()) + (static_cast<float> (area.getHeight()) - static_cast<float> (baseHeight) * scale) * 0.5f;
    content.setTransform ({});
    content.setBounds (0, 0, baseWidth, baseHeight);
    content.setTransform (juce::AffineTransform::scale (scale).translated (x, y));
}
} // namespace cheebow::audio::ui
