# SPDX-License-Identifier: AGPL-3.0-or-later
# CheebowAudioKit::core — the JUCE-independent product code (standard C++20, POSIX or the Windows API). Namespace cheebow::audio.
#   SafeFile / FolderLock  saving without damaging an existing file, FileStamp comparison, folder locks (POSIX; Windows since 0.17.0)
#   JsonSafety             jsonHasUnsafeNumber: numbers that would overflow JUCE's JSON parser, found before parsing
#   ParameterDescriptor    parameter descriptors: normalised <-> physical values, steps, ranges (as juce::NormalisableRange)
#   StateValidation        accepting a saved state's (id, value) entries against a descriptor table
#   NumberText / ValueText numbers in text without the locale; parameter values to and from text (used by the common UI)
#   StrictNumberText       the strict number parsing of the existing products (no spaces, no underflow, no long exponents)
add_library(cheebow_core STATIC
    src/SafeFile.cpp
    src/JsonSafety.cpp
    src/ParameterDescriptor.cpp
    src/StateValidation.cpp
    src/NumberText.cpp
    src/ValueText.cpp
    src/StrictNumberText.cpp)
add_library(CheebowAudioKit::core ALIAS cheebow_core)
target_include_directories(cheebow_core PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_compile_features(cheebow_core PUBLIC cxx_std_20)
set_target_properties(cheebow_core PROPERTIES POSITION_INDEPENDENT_CODE ON CXX_EXTENSIONS OFF)
# A product links this static library into its plug-in: its symbols are not exported from the plug-in (two plug-ins in
# one host must not share, or clash over, their copies of it).
set_target_properties(cheebow_core PROPERTIES CXX_VISIBILITY_PRESET hidden VISIBILITY_INLINES_HIDDEN ON)
cheebow_target_warnings(cheebow_core)

# Since 0.16.0, only with CHEEBOW_KIT_WITH_PLUGIN_BUILD=ON: MidiBytes, short MIDI channel messages read from raw bytes
# (cheebow/audio/MidiBytes.h, used by plugin/MidiInput.h). Without the option the library has the sources of 0.15.0.
if(CHEEBOW_KIT_WITH_PLUGIN_BUILD)
    target_sources(cheebow_core PRIVATE src/MidiBytes.cpp)
endif()

# SafeFile is implemented per operating system (since 0.17.0): SafeFile.cpp holds the parts every system shares and the
# POSIX implementation; SafeFileWindows.cpp holds the Windows implementation and is compiled on Windows only (its whole
# content is inside #if defined(_WIN32)). It needs no library beyond the ones every Windows program links (kernel32).
set(_cheebow_core_safefile_sources "${CMAKE_CURRENT_SOURCE_DIR}/src/SafeFile.cpp")
if(WIN32)
    target_sources(cheebow_core PRIVATE src/SafeFileWindows.cpp)
    list(APPEND _cheebow_core_safefile_sources "${CMAKE_CURRENT_SOURCE_DIR}/src/SafeFileWindows.cpp")
endif()

# The SafeFile sources with their failure-injection hooks, for a product's own test programs only: compile them
# together with CHEEBOW_AUDIO_FILE_FAULTS=1 and the include folder testing/core/include
# (cheebow/testing/FileFaults.h). CheebowAudioKit::core never contains the hooks. On Windows this is a list of two files.
set(CHEEBOW_CORE_SAFEFILE_SOURCES "${_cheebow_core_safefile_sources}" CACHE INTERNAL "")
