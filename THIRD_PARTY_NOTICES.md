# THIRD_PARTY_NOTICES

CheebowAudioKit-Shared (formerly CheebowAudioKit-SDK) is licensed under the GNU Affero General Public License v3.0 or later
(`LICENSE`, SPDX: `AGPL-3.0-or-later`). Copyright (C) 2026 CHEEBOW.

## Third-party code in this SDK

None. The Core (`core/`) uses only the C++ standard library and the operating system's own
interfaces (POSIX; on Windows, the Windows API). The common UI (`juce/`) is CHEEBOW's own code written against JUCE's public API; it contains
no JUCE source and compiles with the JUCE the product provides.

## Dependencies of products that use this SDK

This SDK does not contain or download JUCE or any other library. A product that uses JUCE provides it
itself, under JUCE's own license terms (AGPLv3 or a commercial JUCE license), and lists it in its own
notices.

## Trademarks

VST is a registered trademark of Steinberg Media Technologies GmbH. Audio Units is a trademark of Apple Inc.
