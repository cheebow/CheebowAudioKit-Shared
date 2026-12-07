# SPDX-License-Identifier: AGPL-3.0-or-later
# CheebowAudioKit-Shared (named CheebowAudioKit-SDK until 2026-12-07) — the shared library of the CHEEBOW plug-in
# series: the parts of CheebowAudioKit that published CHEEBOW products build from.
# This tree is generated from the CheebowAudioKit development repository (see README.md and
# SDK-MANIFEST.json). Do not edit it here: changes are made in the development repository and exported.
#
# Use it as a dependency, pinned to a full commit SHA of this repository:
#   include(FetchContent)
#   FetchContent_Declare(CheebowAudioKit
#       GIT_REPOSITORY https://github.com/cheebow/CheebowAudioKit-Shared.git
#       GIT_TAG <full commit SHA> EXCLUDE_FROM_ALL)
#   FetchContent_MakeAvailable(CheebowAudioKit)
#   target_link_libraries(<your target> PRIVATE CheebowAudioKit::core)
#
# The common UI (CheebowAudioKit::juce_ui) and the checked host parameters (CheebowAudioKit::juce_parameters) need JUCE, which the product provides: add JUCE first, then
#   set(CHEEBOW_KIT_WITH_JUCE ON CACHE BOOL "" FORCE)
# before FetchContent_MakeAvailable(CheebowAudioKit). The SDK never downloads JUCE.
cmake_minimum_required(VERSION 3.25)

if(NOT DEFINED CMAKE_OSX_DEPLOYMENT_TARGET)
    set(CMAKE_OSX_DEPLOYMENT_TARGET "12.0" CACHE STRING "Minimum macOS version")
endif()

project(CheebowAudioKitSDK VERSION 0.14.0 LANGUAGES C CXX)

list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")
set(CHEEBOW_KIT_ROOT "${CMAKE_CURRENT_SOURCE_DIR}" CACHE INTERNAL "CheebowAudioKit source root")
set(CHEEBOW_KIT_IS_SDK ON CACHE INTERNAL "CheebowAudioKit is the exported SDK (not the development repository)")

if(PROJECT_IS_TOP_LEVEL)
    set(CMAKE_CXX_STANDARD 20)
    set(CMAKE_CXX_STANDARD_REQUIRED ON)
    set(CMAKE_CXX_EXTENSIONS OFF)
endif()

include(CheebowWarnings)

option(CHEEBOW_KIT_WITH_JUCE "Provide CheebowAudioKit::juce_ui, ::juce_parameters, ::juce_preset_rules and ::juce_host (needs the product's JUCE)" OFF)

# The JUCE-independent Core.
add_subdirectory(core)

# The common UI, built with the product's JUCE. The SDK has no other JUCE targets, and no tests, apps or examples.
if(CHEEBOW_KIT_WITH_JUCE)
    foreach(_cheebow_juce_target juce::juce_gui_basics juce::juce_audio_processors)
        if(NOT TARGET ${_cheebow_juce_target})
            message(FATAL_ERROR "CheebowAudioKit SDK: CHEEBOW_KIT_WITH_JUCE=ON needs JUCE (${_cheebow_juce_target}). "
                                "Add JUCE before the SDK; the SDK does not download it.")
        endif()
    endforeach()
    add_subdirectory(juce)
endif()
