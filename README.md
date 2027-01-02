# CheebowAudioKit-Shared

The shared library of the CHEEBOW plug-in series (FMLUME, POLYBRISK, SONOVEIL, FXtend, FXfit): the parts of
CheebowAudioKit that the published plug-ins are built from. It is here so that anyone can build those
plug-ins from their source.

- License: GNU Affero General Public License v3.0 or later (`LICENSE`). Copyright (C) 2026 CHEEBOW.
  You may use, change and redistribute it under that license; nothing in this file limits those rights.
- It is not offered as a general-purpose SDK. It changes when the CHEEBOW plug-ins need it to: compatibility of
  the API between versions is not promised, and there is no technical support. Each plug-in pins the full
  commit SHA it is built with, so a published plug-in can always be built from the commit it names.
- This repository was named CheebowAudioKit-SDK until 2026-12-07. Its history, tags and commit SHAs are the
  same, and the old URL redirects here. The CMake targets (`CheebowAudioKit::...`), the namespace
  `cheebow::audio`, and the name inside `SDK-MANIFEST.json` (`CheebowAudioKit-SDK`) were not renamed.
- This repository is **generated**. CheebowAudioKit is developed in a separate repository; each commit
  here is an export of one commit of it, recorded in `SDK-MANIFEST.json` (`source.commit`), together
  with the SHA-256 of every file. Changes are not made or accepted here.
- It contains only what published products need:
- The JUCE-independent Core (`CheebowAudioKit::core`):
  safe file saving (`SafeFileWriter`, `FileStamp`) and folder locks (`FolderLock`), POSIX (macOS) and, since 0.17.0, Windows (`core/src/SafeFileWindows.cpp`, compiled on Windows only),
  and the check for JSON numbers that JUCE's JSON parser cannot read without overflowing
  (`jsonHasUnsafeNumber`, `cheebow/audio/JsonSafety.h`; call it before `juce::JSON::parse`), parameter
  descriptors with the value mapping of `juce::NormalisableRange` (`cheebow/audio/ParameterDescriptor.h`)
  and the validation of a saved state's parameter values against them (`cheebow/audio/StateValidation.h`),
  parameter values to and from text (`cheebow/audio/ValueText.h`, `NumberText.h`), and the strict number
  parsing of the products (`cheebow/audio/StrictNumberText.h`, namespace `cheebow::audio::strict`: the whole text
  must be one decimal number; no spaces, underflow, infinities or exponents of five digits or more).
- The common UI of the series, `CheebowAudioKit::juce_ui` (`juce/`, namespace `cheebow::audio::ui`): theme and
  LookAndFeel, knobs and sliders bound to parameters, the header, keyboard-focus control (keys belong to the
  host), menus and dialogs that close with their editor, meters, the segmented switch, performance wheels and
  the status line. It needs JUCE, which the product provides (see below); this library never downloads JUCE.
- Host parameters that keep their value when text is not a value, `CheebowAudioKit::juce_parameters`
  (`cheebow/audio/plugin/CheckedParameter.h`, header only, namespace `cheebow::audio::plugin`):
  `CheckedFloatParameter` and `CheckedIntParameter` are `juce::AudioParameterFloat` / `...Int` whose
  `getValueForText` returns the current value for text the product's own rule does not accept (JUCE reads
  "loud" as 0). The product passes the rule (parsing, units, rounding, range). It needs JUCE as the common UI does.
- The version of a preset in a shared folder, and the rules that decide by it, `CheebowAudioKit::juce_preset_rules`
  (`cheebow/audio/plugin/PresetRevision.h`, header only, namespace `cheebow::audio::presets`): the revision of a
  preset file (the SHA-256 of its bytes and its file name), `decideReplace` (a preset is replaced only in the
  version the caller knows; after the user was asked, another version is refused) and `compareWithSeen` (rename
  and delete only the version the user was looking at). The product keeps its file format, folder, list and
  messages, and does the work under `FolderLock` with `SafeFile`. It needs JUCE (`juce_core`, `juce_cryptography`).
  Since 0.12.0 `readLimited` reads through `files::readRegularFile` (`cheebow/audio/SafeFile.h`): the file is opened
  first and then checked, so only a regular file of at most the given size is read - a FIFO or a device is refused
  without waiting, a link to a regular file is still followed - and the target links `CheebowAudioKit::core`.
- The relay for what a plug-in tells its host, `CheebowAudioKit::juce_host` (`cheebow/audio/plugin/HostNotifier.h`,
  namespace `cheebow::audio::plugin`): the processor hands the wrapper's listeners to the relay; while a whole sound
  is applied under the product's state lock, the notifications raised on that thread are collected (`Deferral`) and
  delivered after the lock is released, on the same thread, in the same order (calling the host with the lock held
  can deadlock). `HostNotifierBase` is the skeleton; a product decides in a derived class which calls are collected
  and what happens to values that became stale. `HostNotifier` is the standard policy. It needs JUCE
  (`juce_audio_processors`). Since 0.12.0 `HostNotifierBase::deliverSettling` delivers the collected calls without
  dropping any: a stale value is passed as the parameter's value now, and the last value of each parameter is
  compared with the parameter once more after it was passed (the standard policy uses it).
- The build checks of the series (`cmake/CheebowProductBuild.cmake`, since 0.13.0; CMake only, no code in the
  plug-in): the auto-copy of built plug-ins into `~/Library/Audio/Plug-Ins` is off unless an explicit development
  build asks for it, and is refused in a distribution build, on CI and with `-DCHEEBOW_FORBID_PLUGIN_COPY=ON`;
  values that are not exactly `ON` / `OFF`, several `-D` options in one string and contradicting settings stop the
  configuration; the fetched copy of this library is compared with `SDK-MANIFEST.json`; dependencies are fetched as
  the archive of a full commit, checked against a SHA-256, and a local source must be the pinned version;
  `cheebow_hide_symbols` keeps the symbols of static libraries out of the plug-in's export table.
  `cmake/cheebow_product_guards.sh` tests those checks for a product (it only configures; nothing is built).
  Since 0.14.0 a distribution build accepts no local source of any dependency (`FETCHCONTENT_SOURCE_DIR_<NAME>`,
  also one left in the CMake cache) and no disconnected FetchContent, compares the content of every dependency
  with a pinned content hash (`TREE_SHA256`; also with `-DCHEEBOW_VERIFY_DEPENDENCY_CONTENT=ON`, and for a local
  source that is not a Git checkout), and stops when the product's own Git work tree has changed, untracked or
  (in the folders the build globs) ignored files. Dependencies are built inside the build folder.
  Since 0.13.0 `CheebowAudioKit::core` is compiled with hidden symbol visibility.
- The standard plug-in build of the series (since 0.16.0; only with `CHEEBOW_KIT_WITH_PLUGIN_BUILD=ON`, which needs
  `CHEEBOW_KIT_WITH_JUCE=ON`; without it the targets and sources are those of 0.15.0):
  `cheebow_add_plugin` (`cmake/CheebowPlugin.cmake`), a thin wrapper of `juce_add_plugin` that owns the identifiers,
  the separate "Dev" identity, the formats and the auto-copy, and checks the identifiers against `PLUGIN_IDS.json`
  (`cmake/CheebowPluginIds.cmake`; the file lists the identifiers of the published CHEEBOW plug-ins, so that a new one
  cannot reuse a code or a bundle ID); `cheebow_add_plugin_tests`, a JUCE UnitTest program linked with the plug-in's
  own code; `CheebowAudioKit::juce_plugin` (`cheebow/audio/plugin/Parameters.h`: the APVTS layout from a descriptor
  table; `PluginState.h`: the versioned, validated state; `ApplyScope.h`: a whole state applied under the state lock
  with the host told afterwards; `MidiInput.h` with `cheebow/audio/MidiBytes.h`: MIDI input read without allocating);
  the editor's resizing (`cheebow/audio/ui/Resize.h`, header only); and the test helpers `CheebowAudioKit::testing_core`
  (`cheebow/testing/SignalAnalysis.h`), `::testing_alloc` (`AllocationWatch.h`: allocations on the audio thread; it
  replaces `operator new` / `delete`, so only a test program links it), `::testing_juce` (`ParameterDump.h`: the
  parameter list as text, for a regression test of IDs, order and ranges) and `::testing_juce_main` (a `main()` that
  runs every JUCE UnitTest). The preset management of the development repository is not part of this library.

## Use

Pin a full commit SHA of this repository:

```cmake
include(FetchContent)
FetchContent_Declare(CheebowAudioKit
    GIT_REPOSITORY https://github.com/cheebow/CheebowAudioKit-Shared.git
    GIT_TAG <full commit SHA>
    EXCLUDE_FROM_ALL)
FetchContent_MakeAvailable(CheebowAudioKit)
target_link_libraries(MyTarget PRIVATE CheebowAudioKit::core)
```

For the common UI, add JUCE first (the product's own pinned JUCE) and switch the UI on before this library:

```cmake
FetchContent_MakeAvailable(JUCE)
set(CHEEBOW_KIT_WITH_JUCE ON CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(CheebowAudioKit)
target_link_libraries(MyPlugin PRIVATE CheebowAudioKit::juce_ui)
```

`CheebowAudioKit::juce_ui` and `CheebowAudioKit::juce_parameters` are INTERFACE libraries: their sources compile
inside the product's targets with the product's JUCE settings. Without JUCE, `CHEEBOW_KIT_WITH_JUCE=ON` stops the configuration with an error.

A plug-in of the series fetches this library first, without adding it, to run the build checks before anything
else is fetched, and adds it after JUCE:

```cmake
FetchContent_Declare(CheebowAudioKit GIT_REPOSITORY <URL> GIT_TAG <full commit SHA> SOURCE_SUBDIR cmake)
FetchContent_MakeAvailable(CheebowAudioKit)   # fetched; cmake/ has no CMakeLists.txt, so nothing is added yet
include("${cheebowaudiokit_SOURCE_DIR}/cmake/CheebowProductBuild.cmake")
cheebow_product_check_copy(PREFIX MYPLUGIN COPY_VARIABLE MYPLUGIN_COPY_PLUGIN DEV_VARIABLE MYPLUGIN_DEV_IDENTITY
                           DISTRIBUTION_VARIABLE MYPLUGIN_DISTRIBUTION_BUILD)
cheebow_product_verify_shared(PREFIX MYPLUGIN DISTRIBUTION_VARIABLE MYPLUGIN_DISTRIBUTION_BUILD)
cheebow_product_fetch_dependency(NAME JUCE REPOSITORY https://github.com/juce-framework/JUCE VERSION <x.y.z>
                                 COMMIT <full commit SHA> SHA256 <of that archive>)
set(CHEEBOW_KIT_WITH_JUCE ON CACHE BOOL "" FORCE)
add_subdirectory("${cheebowaudiokit_SOURCE_DIR}" "${cheebowaudiokit_BINARY_DIR}" EXCLUDE_FROM_ALL)
```

The plug-in pins its own versions (`MYPLUGIN_KIT_SDK_VERSION`, `_KIT_SDK_COMMIT`, `_KIT_SOURCE_COMMIT`, its JUCE);
what must hold before this library is there - a distribution build refuses a local copy of it and a disconnected
fetch, and checks the fetched commit - stays in the plug-in's own `CMakeLists.txt`.

Requirements: CMake 3.25 or later, a C++20 compiler, macOS 12 or later.

Windows (since 0.17.0): the Core builds with MSVC for Windows 10 version 1607 or later. The sources are UTF-8 without
a byte order mark: `CheebowAudioKit::core` compiles itself with `/utf-8`; a product that compiles sources of this
library inside its own targets (the common UI) passes `/utf-8` there. A checkout must keep the line endings as they
are (LF): the files are checked against the SHA-256 values in `SDK-MANIFEST.json`.

About and the update check on Windows (since 0.18.0): the system information reports the architecture of the plug-in's
own process and the Windows version from the system itself (`RtlGetVersion`), and About shows them. The update check
reads, on a system that is not macOS, only the product's `platforms.<system>` entry of `versions.json` (Windows:
`platforms.windows`); without that entry the result is "no information for this product", and the macOS version, the
macOS download and the minimum macOS version are never offered. On macOS the result is the same as before
(`platforms` is not read). The unit test helpers also run on Windows.

Clear button for a search field (since 0.19.0): `ui::TextClearButton` (`cheebow/audio/ui/Controls.h`) is made on an
existing single-line `juce::TextEditor` and shows a round x at its right end while there is text. A press clears the
text through the editor's own change notification, so the product's search runs as it does for typing. It takes no
keyboard focus.

### Test builds

`cheebow/testing/FileFaults.h` (in `testing/core/include`) holds failure-injection switches for test
programs. They exist only when the SafeFile source is compiled with `CHEEBOW_AUDIO_FILE_FAULTS=1`
(`CHEEBOW_CORE_SAFEFILE_SOURCES`); `CheebowAudioKit::core`, which products link, never contains them.

## Checking an export

`SDK-MANIFEST.json` lists every file of the export with its size and SHA-256. Nothing else belongs to it.
