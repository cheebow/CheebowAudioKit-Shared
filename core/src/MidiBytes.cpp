// SPDX-License-Identifier: AGPL-3.0-or-later
// 由来: FXtend src/engine/FxEngine.h (docs/REUSE_LOG.md)。種類ごとのバイト数とデータバイトの検査を追加。
#include <cheebow/audio/MidiBytes.h>

namespace cheebow::audio::midi
{
bool readShortMessage (const std::uint8_t* data, int numBytes, ShortMessage& out) noexcept
{
    if (data == nullptr || numBytes < 2 || numBytes > 3)
        return false;

    const std::uint8_t status = data[0];

    if (status < 0x80 || status >= 0xf0) // データバイト、または SysEx・システムメッセージ
        return false;

    const int type = status & 0xf0;
    const int expected = (type == 0xc0 || type == 0xd0) ? 2 : 3;

    if (numBytes != expected)
        return false;

    for (int i = 1; i < numBytes; ++i)
        if ((data[i] & 0x80) != 0)
            return false;

    out.status = status;
    out.data1 = data[1];
    out.data2 = numBytes == 3 ? data[2] : std::uint8_t { 0 };
    return true;
}
} // namespace cheebow::audio::midi
