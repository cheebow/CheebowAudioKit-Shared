# SPDX-License-Identifier: AGPL-3.0-or-later
# CheebowAudioKit::juce_ui — the common UI of CHEEBOW plug-ins (namespace cheebow::audio::ui): theme and LookAndFeel,
# knobs and sliders bound to parameters, the header, keyboard-focus control (keys belong to the host), menus and dialogs
# that close with their editor, meters, the segmented switch, performance wheels, the status line, and the modulation
# parts of a knob (the ring, the route handles, the live dot, drag-and-drop hints; ui/Modulation.h, 0.15.0).
#
# An INTERFACE library: its sources compile inside the product's own targets, with the product's JUCE, settings and
# definitions (as JUCE's modules do). The SDK never downloads JUCE: the product adds JUCE first (juce::juce_gui_basics and
# juce::juce_audio_processors must exist).
add_library(cheebow_juce_ui INTERFACE)
add_library(CheebowAudioKit::juce_ui ALIAS cheebow_juce_ui)
target_sources(cheebow_juce_ui INTERFACE
    "${CMAKE_CURRENT_SOURCE_DIR}/src/ui/Theme.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/ui/Widgets.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/ui/Header.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/ui/Focus.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/ui/Popups.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/ui/Meter.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/ui/Controls.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/ui/Modulation.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/ui/UpdateCheck.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/ui/About.cpp")
target_include_directories(cheebow_juce_ui INTERFACE "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_link_libraries(cheebow_juce_ui INTERFACE cheebow_core juce::juce_gui_basics juce::juce_audio_processors)

# CheebowAudioKit::juce_parameters — host parameters that keep their value when the text is not a value
# (cheebow/audio/plugin/CheckedParameter.h, header only). The product passes its own text -> value rules. SDK 0.9.0.
add_library(cheebow_juce_parameters INTERFACE)
add_library(CheebowAudioKit::juce_parameters ALIAS cheebow_juce_parameters)
target_include_directories(cheebow_juce_parameters INTERFACE "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_link_libraries(cheebow_juce_parameters INTERFACE juce::juce_audio_processors)

# CheebowAudioKit::juce_preset_rules — the version ("revision") of a preset in a shared folder, and the rules that
# decide by it: what may be replaced, renamed or deleted (cheebow/audio/plugin/PresetRevision.h, header only).
# The file format, the folder, the list and the messages are the product's. SDK 0.10.0.
# Since SDK 0.12.0 readLimited reads through files::readRegularFile, so the target links CheebowAudioKit::core.
add_library(cheebow_juce_preset_rules INTERFACE)
add_library(CheebowAudioKit::juce_preset_rules ALIAS cheebow_juce_preset_rules)
target_include_directories(cheebow_juce_preset_rules INTERFACE "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_link_libraries(cheebow_juce_preset_rules INTERFACE CheebowAudioKit::core juce::juce_core juce::juce_cryptography)

# CheebowAudioKit::juce_host — the relay for what a plug-in tells its host (cheebow/audio/plugin/HostNotifier.h):
# notifications raised while a whole sound is applied under the product's state lock are collected per thread and
# delivered after the lock is released, on the same thread, in the same order. The skeleton (HostNotifierBase) and
# the standard policy (HostNotifier); a product with its own policy derives from the skeleton. SDK 0.11.0.
add_library(cheebow_juce_host INTERFACE)
add_library(CheebowAudioKit::juce_host ALIAS cheebow_juce_host)
target_sources(cheebow_juce_host INTERFACE "${CMAKE_CURRENT_SOURCE_DIR}/src/plugin/HostNotifier.cpp")
target_include_directories(cheebow_juce_host INTERFACE "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_link_libraries(cheebow_juce_host INTERFACE juce::juce_audio_processors)

# CheebowAudioKit::juce_plugin — the plug-in base of the series' standard plug-in build (since 0.16.0, only with
# CHEEBOW_KIT_WITH_PLUGIN_BUILD=ON): the APVTS layout from a descriptor table (plugin/Parameters.h), the versioned
# state with its validation (plugin/PluginState.h), ApplyScope (a whole state applied under the state lock, the host
# told afterwards; plugin/ApplyScope.h) and MIDI input read without allocating (plugin/MidiInput.h).
# The preset parts of the development repository (the standard preset adapter and the shared preset base) are not
# part of this library.
if(CHEEBOW_KIT_WITH_PLUGIN_BUILD)
    add_library(cheebow_juce_plugin INTERFACE)
    add_library(CheebowAudioKit::juce_plugin ALIAS cheebow_juce_plugin)
    target_sources(cheebow_juce_plugin INTERFACE
        "${CMAKE_CURRENT_SOURCE_DIR}/src/plugin/Parameters.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/plugin/PluginState.cpp")
    target_include_directories(cheebow_juce_plugin INTERFACE "${CMAKE_CURRENT_SOURCE_DIR}/include")
    target_link_libraries(cheebow_juce_plugin INTERFACE cheebow_core juce::juce_audio_processors CheebowAudioKit::juce_host)
endif()
