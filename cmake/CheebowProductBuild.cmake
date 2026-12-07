# SPDX-License-Identifier: AGPL-3.0-or-later
# Build checks shared by the CHEEBOW products that have their own CMakeLists.txt (FMLUME, POLYBRISK, SONOVEIL,
# FXtend) and by new products: the auto-copy of built plug-ins, the pinned CheebowAudioKit-Shared, the pinned
# dependencies, and which symbols a plug-in exports. One place, so that a fix reaches every product with the
# next pinned version.
#
# A product includes this file from the source it has just fetched:
#
#   FetchContent_Declare(CheebowAudioKit GIT_REPOSITORY <URL> GIT_TAG <full SHA> SOURCE_SUBDIR cmake)   # fetched, not added yet
#   FetchContent_MakeAvailable(CheebowAudioKit)
#   include("${cheebowaudiokit_SOURCE_DIR}/cmake/CheebowProductBuild.cmake")
#   cheebow_product_check_copy(PREFIX FMLUME COPY_VARIABLE FMLUME_COPY_PLUGIN
#                              DEV_VARIABLE FMLUME_DEV_BUILD DISTRIBUTION_VARIABLE FMLUME_DISTRIBUTION_BUILD)
#   cheebow_product_verify_shared(PREFIX FMLUME DISTRIBUTION_VARIABLE FMLUME_DISTRIBUTION_BUILD)
#   cheebow_product_fetch_dependency(NAME JUCE REPOSITORY https://github.com/juce-framework/JUCE
#                                    VERSION 9.0.6 COMMIT <full SHA> SHA256 <of the archive>)
#   (or, for a submodule: cheebow_product_verify_dependency(NAME JUCE SOURCE_DIR ... VERSION 9.0.6 COMMIT <full SHA>))
#   add_subdirectory("${cheebowaudiokit_SOURCE_DIR}" "${cheebowaudiokit_BINARY_DIR}" EXCLUDE_FROM_ALL)
#   ...
#   juce_add_plugin(MyPlugin ... COPY_PLUGIN_AFTER_BUILD ${FMLUME_COPY_PLUGIN})
#   cheebow_product_verify_copy_targets(MyPlugin COPY_VARIABLE FMLUME_COPY_PLUGIN)
#   cheebow_hide_symbols(MyStaticLibrary)
#
# What stays in the product, because it is needed before this file exists: the pinned version and commits
# (<PREFIX>_KIT_SDK_VERSION, _KIT_SDK_COMMIT, _KIT_SOURCE_COMMIT), the repository URL, the refusal of a local
# override and of a disconnected FetchContent in a distribution build, the check that a distribution build
# fetched exactly the pinned commit with nothing changed (so that this file is the published one), and the fetch
# of JUCE and of the library itself. Every check here stops the configuration (FATAL_ERROR): nothing is generated.
include_guard(GLOBAL)
include("${CMAKE_CURRENT_LIST_DIR}/CheebowBuildSafety.cmake")

# Verification builds, CI and scripts that must never install anything pass -DCHEEBOW_FORBID_PLUGIN_COPY=ON:
# a request to copy (from the command line or left in the cache) then stops the configuration.
option(CHEEBOW_FORBID_PLUGIN_COPY "Stop the configuration if copying built plug-ins into the plug-in folders is requested" OFF)

# The auto-copy of built plug-ins into ~/Library/Audio/Plug-Ins. The product declares its option with the
# default OFF; this function decides whether a requested copy is allowed.
#   PREFIX                 the product's prefix for cache variables (FMLUME, POLYBRISK, ...)
#   COPY_VARIABLE          the product's auto-copy option
#   DEV_VARIABLE           optional: the option that selects the separate development identity ("<Product> Dev").
#                          Products that have one copy only the development identity.
#   DISTRIBUTION_VARIABLE  optional: the option of a distribution build
function(cheebow_product_check_copy)
    cmake_parse_arguments(PARSE_ARGV 0 ARG "" "PREFIX;COPY_VARIABLE;DEV_VARIABLE;DISTRIBUTION_VARIABLE" "")
    if(NOT ARG_PREFIX OR NOT ARG_COPY_VARIABLE)
        message(FATAL_ERROR "cheebow_product_check_copy: PREFIX and COPY_VARIABLE are required")
    endif()
    if(NOT DEFINED ${ARG_COPY_VARIABLE})
        message(FATAL_ERROR "cheebow_product_check_copy: ${ARG_COPY_VARIABLE} is not defined (declare it with option(... OFF) first)")
    endif()
    # Exactly ON or OFF; no "-D<name>=" inside a value (several options passed as one string); no contradiction
    # with a JUCE_COPY_PLUGIN_AFTER_BUILD cache variable.
    cheebow_check_build_arguments(COPY_VARIABLE "${ARG_COPY_VARIABLE}" SETTING_PREFIX "${ARG_PREFIX}_")
    if(NOT "${CHEEBOW_FORBID_PLUGIN_COPY}" MATCHES "^(ON|OFF|TRUE|FALSE|YES|NO|1|0)$")
        message(FATAL_ERROR "cheebow: CHEEBOW_FORBID_PLUGIN_COPY must be a plain boolean, but is \"${CHEEBOW_FORBID_PLUGIN_COPY}\". "
                            "Pass every -D option as its own argument.")
    endif()

    set(_distribution OFF)
    if(ARG_DISTRIBUTION_VARIABLE)
        if(${ARG_DISTRIBUTION_VARIABLE})
            set(_distribution ON)
        endif()
    endif()
    # _release: the product has a development identity and this build does not use it
    set(_development OFF)
    set(_release OFF)
    if(ARG_DEV_VARIABLE)
        if(${ARG_DEV_VARIABLE})
            set(_development ON)
        else()
            set(_release ON)
        endif()
    endif()
    if(_distribution AND _development)
        message(FATAL_ERROR "cheebow: ${ARG_DISTRIBUTION_VARIABLE}=ON needs ${ARG_DEV_VARIABLE}=OFF (the release identity)")
    endif()

    if(NOT ${ARG_COPY_VARIABLE} STREQUAL "ON")
        message(STATUS "cheebow: built plug-ins are not copied into the plug-in folders (${ARG_COPY_VARIABLE}=OFF)")
        return()
    endif()
    # A copy was requested. It is allowed only for an explicit development build.
    if(_distribution)
        message(FATAL_ERROR "cheebow: ${ARG_DISTRIBUTION_VARIABLE}=ON needs ${ARG_COPY_VARIABLE}=OFF (it is ON, possibly left in the CMake cache)")
    endif()
    if(CHEEBOW_FORBID_PLUGIN_COPY)
        message(FATAL_ERROR "cheebow: ${ARG_COPY_VARIABLE}=ON (possibly left in the CMake cache) contradicts CHEEBOW_FORBID_PLUGIN_COPY=ON: "
                            "this build must not install plug-ins. Use a new build folder with ${ARG_COPY_VARIABLE}=OFF.")
    endif()
    if(DEFINED ENV{CI} AND NOT "$ENV{CI}" MATCHES "^(|0|false|FALSE|off|OFF|no|NO)$")
        message(FATAL_ERROR "cheebow: ${ARG_COPY_VARIABLE}=ON is not accepted on CI (the environment variable CI is set)")
    endif()
    if(_release)
        message(FATAL_ERROR "cheebow: ${ARG_COPY_VARIABLE}=ON cannot be combined with ${ARG_DEV_VARIABLE}=OFF: "
                            "the release identity is installed only by the installer. Add -D${ARG_COPY_VARIABLE}=OFF.")
    endif()
    message(STATUS "cheebow: ${ARG_COPY_VARIABLE}=ON - this development build copies its plug-ins into ~/Library/Audio/Plug-Ins")
endfunction()

# After juce_add_plugin(): what JUCE will do (the target property JUCE_COPY_PLUGIN_AFTER_BUILD of the plug-in and
# of each format target) agrees with the product's option.
function(cheebow_product_verify_copy_targets target)
    cmake_parse_arguments(PARSE_ARGV 1 ARG "" "COPY_VARIABLE" "")
    if(NOT ARG_COPY_VARIABLE)
        message(FATAL_ERROR "cheebow_product_verify_copy_targets: COPY_VARIABLE is required")
    endif()
    cheebow_verify_copy_setting(${target} COPY_VARIABLE "${ARG_COPY_VARIABLE}")
endfunction()

# Is <dir> exactly the export its SDK-MANIFEST.json describes, of <version> made from <source_commit>?
# (The manifest's name is "CheebowAudioKit-SDK": it identifies the manifest and was not renamed with the repository.)
function(_cheebow_product_check_manifest dir version source_commit out_problem)
    set(_problem "")
    file(READ "${dir}/SDK-MANIFEST.json" _manifest)
    string(JSON _name GET "${_manifest}" name)
    string(JSON _version GET "${_manifest}" version)
    string(JSON _source GET "${_manifest}" source commit)
    if(NOT _name STREQUAL "CheebowAudioKit-SDK" OR NOT _version STREQUAL version OR NOT _source STREQUAL source_commit)
        set(_problem " it is ${_name} ${_version} from ${_source}, not CheebowAudioKit-SDK ${version} from ${source_commit};")
    endif()
    set(_listed "SDK-MANIFEST.json")
    string(JSON _count LENGTH "${_manifest}" files)
    math(EXPR _last "${_count} - 1")
    foreach(_i RANGE ${_last})
        string(JSON _path GET "${_manifest}" files ${_i} path)
        string(JSON _sha GET "${_manifest}" files ${_i} sha256)
        list(APPEND _listed "${_path}")
        if(NOT EXISTS "${dir}/${_path}")
            string(APPEND _problem " ${_path} is missing;")
        else()
            file(SHA256 "${dir}/${_path}" _actual)
            if(NOT _actual STREQUAL _sha)
                string(APPEND _problem " ${_path} differs from SDK-MANIFEST.json;")
            endif()
        endif()
    endforeach()
    file(GLOB_RECURSE _present LIST_DIRECTORIES false RELATIVE "${dir}" "${dir}/*")
    list(FILTER _present EXCLUDE REGEX "^\\.git/")
    list(REMOVE_ITEM _present ".git")
    list(REMOVE_ITEM _present ${_listed})
    if(_present)
        string(APPEND _problem " files that are not part of the SDK: ${_present};")
    endif()
    set(${out_problem} "${_problem}" PARENT_SCOPE)
endfunction()

# Which CheebowAudioKit the product is built with, and whether it is the pinned one.
#   PREFIX                 reads <PREFIX>_KIT_SDK_VERSION, <PREFIX>_KIT_SDK_COMMIT and <PREFIX>_KIT_SOURCE_COMMIT
#   DISTRIBUTION_VARIABLE  optional: with it ON, anything but the verified pinned export stops the configuration
#   SOURCE_DIR             optional: the fetched source (default: cheebowaudiokit_SOURCE_DIR)
# Sets <PREFIX>_KIT_SOURCE_KIND in the caller: sdk (the pinned export, verified), other-sdk, local-kit-matching or
# local-kit-different (a checkout of the development repository). Writes <build>/<prefix>-kit-source.txt, read by
# people and scripts; nothing of it is built into the binaries.
function(cheebow_product_verify_shared)
    cmake_parse_arguments(PARSE_ARGV 0 ARG "" "PREFIX;DISTRIBUTION_VARIABLE;SOURCE_DIR" "")
    if(NOT ARG_PREFIX)
        message(FATAL_ERROR "cheebow_product_verify_shared: PREFIX is required")
    endif()
    foreach(_part KIT_SDK_VERSION KIT_SDK_COMMIT KIT_SOURCE_COMMIT)
        if(NOT ${ARG_PREFIX}_${_part})
            message(FATAL_ERROR "cheebow_product_verify_shared: ${ARG_PREFIX}_${_part} is not set")
        endif()
    endforeach()
    set(_version "${${ARG_PREFIX}_KIT_SDK_VERSION}")
    set(_commit "${${ARG_PREFIX}_KIT_SDK_COMMIT}")
    set(_source "${${ARG_PREFIX}_KIT_SOURCE_COMMIT}")
    set(_distribution OFF)
    if(ARG_DISTRIBUTION_VARIABLE)
        if(${ARG_DISTRIBUTION_VARIABLE})
            set(_distribution ON)
        endif()
    endif()
    set(_dir "${ARG_SOURCE_DIR}")
    if(NOT _dir)
        set(_dir "${cheebowaudiokit_SOURCE_DIR}")
    endif()
    find_package(Git REQUIRED)
    execute_process(COMMAND "${GIT_EXECUTABLE}" -C "${_dir}" rev-parse HEAD
                    OUTPUT_VARIABLE _head OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
    execute_process(COMMAND "${GIT_EXECUTABLE}" -C "${_dir}" status --porcelain --untracked-files=all
                    OUTPUT_VARIABLE _status OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
    if(EXISTS "${_dir}/SDK-MANIFEST.json")
        _cheebow_product_check_manifest("${_dir}" "${_version}" "${_source}" _problem)
        if(NOT _head STREQUAL _commit)
            string(APPEND _problem " the commit is ${_head}, not the pinned ${_commit};")
        endif()
        if(NOT _status STREQUAL "")
            string(APPEND _problem " it has uncommitted changes;")
        endif()
        if(_problem STREQUAL "")
            set(_kind "sdk")
            message(STATUS "CheebowAudioKit: the pinned SDK ${_version} (${_commit}, from CheebowAudioKit ${_source}), verified")
        elseif(_distribution)
            message(FATAL_ERROR "The CheebowAudioKit SDK in ${_dir} is not the pinned one:${_problem}")
        else()
            set(_kind "other-sdk")
            message(WARNING "CheebowAudioKit: ${_dir} is not the pinned SDK:${_problem} (development only)")
        endif()
    elseif(_distribution)
        message(FATAL_ERROR "A distribution build needs the CheebowAudioKit SDK, but ${_dir} is not an SDK (no SDK-MANIFEST.json)")
    else()
        # The development repository (local override): does it still have the source of the pinned export?
        execute_process(COMMAND "${GIT_EXECUTABLE}" -C "${_dir}" diff --quiet "${_source}" --
                                core testing/core juce cmake CMakeLists.txt sdk/template sdk/sdk.json
                        RESULT_VARIABLE _differs ERROR_QUIET)
        if(_differs EQUAL 0)
            set(_kind "local-kit-matching")
            message(STATUS "CheebowAudioKit: local development checkout ${_dir}; its core/, testing/core/, juce/, cmake/, sdk/template/, "
                           "sdk/sdk.json and CMakeLists.txt are those of ${_source}, the source of the pinned SDK ${_version}")
        else()
            set(_kind "local-kit-different")
            message(WARNING "CheebowAudioKit: the local development checkout ${_dir} differs from ${_source}, the source of the pinned "
                            "SDK ${_version} (or does not have that commit). Fine while the Kit and the product are changed together; "
                            "distribution builds use the pinned SDK only. "
                            "Compare: CheebowAudioKit/scripts/cheebow_sdk.py compare-local --sdk <SDK checkout>")
        endif()
    endif()
    string(TOLOWER "${ARG_PREFIX}" _lower)
    file(WRITE "${CMAKE_BINARY_DIR}/${_lower}-kit-source.txt"
         "kind=${_kind}\npath=${_dir}\nhead=${_head}\n"
         "pinnedSdkVersion=${_version}\npinnedSdkCommit=${_commit}\nsourceCommit=${_source}\n"
         "distribution=${_distribution}\n")
    set(${ARG_PREFIX}_KIT_SOURCE_KIND "${_kind}" PARENT_SCOPE)
endfunction()

# A dependency that the product fetched itself (an archive of a full commit, a submodule, or a local source given
# with FETCHCONTENT_SOURCE_DIR_<NAME>) is the pinned one, so that a different version is never built silently.
#   NAME        the name used in messages (JUCE, RubberBand, ...)
#   SOURCE_DIR  where the source is
#   VERSION     optional: the version in "project(<PROJECT> VERSION <version>" of its CMakeLists.txt
#   PROJECT     optional: the project name in that line (default: NAME)
#   COMMIT      optional: the full commit SHA. Checked when SOURCE_DIR is a Git work tree (a submodule, or a local
#               checkout): its HEAD is that commit and no tracked file is changed. An extracted archive has no
#               Git data; the product checks it with URL_HASH when it downloads it.
function(cheebow_product_verify_dependency)
    cmake_parse_arguments(PARSE_ARGV 0 ARG "" "NAME;SOURCE_DIR;VERSION;PROJECT;COMMIT" "")
    if(NOT ARG_NAME OR NOT ARG_SOURCE_DIR)
        message(FATAL_ERROR "cheebow_product_verify_dependency: NAME and SOURCE_DIR are required")
    endif()
    if(NOT ARG_PROJECT)
        set(ARG_PROJECT "${ARG_NAME}")
    endif()
    if(NOT EXISTS "${ARG_SOURCE_DIR}")
        message(FATAL_ERROR "cheebow: ${ARG_NAME}: ${ARG_SOURCE_DIR} does not exist (for a submodule: git submodule update --init)")
    endif()
    string(TOUPPER "${ARG_NAME}" _upper)
    set(_hint "Remove -DFETCHCONTENT_SOURCE_DIR_${_upper} (also from the CMake cache: use a new build folder), or point it at the pinned ${ARG_NAME}.")
    set(_how "an extracted archive or a plain folder (no commit to check)")
    if(ARG_VERSION)
        set(_found "no project(${ARG_PROJECT} VERSION ...) in its CMakeLists.txt")
        if(EXISTS "${ARG_SOURCE_DIR}/CMakeLists.txt")
            file(READ "${ARG_SOURCE_DIR}/CMakeLists.txt" _text)
            if(_text MATCHES "(^|\n)[ \t]*project[ \t]*\\([ \t\r\n]*${ARG_PROJECT}[ \t\r\n]+VERSION[ \t\r\n]+([0-9][0-9.]*)")
                set(_found "${CMAKE_MATCH_2}")
            endif()
        endif()
        if(NOT _found STREQUAL ARG_VERSION)
            message(FATAL_ERROR "cheebow: the product is built with ${ARG_NAME} ${ARG_VERSION} (${ARG_COMMIT}), but ${ARG_SOURCE_DIR} is "
                                "\"${_found}\". ${_hint}")
        endif()
        set(_how "version ${ARG_VERSION}; ${_how}")
    endif()
    if(ARG_COMMIT AND EXISTS "${ARG_SOURCE_DIR}/.git")
        find_package(Git REQUIRED)
        execute_process(COMMAND "${GIT_EXECUTABLE}" -C "${ARG_SOURCE_DIR}" rev-parse HEAD
                        OUTPUT_VARIABLE _head OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
        if(NOT _head STREQUAL ARG_COMMIT)
            message(FATAL_ERROR "cheebow: the product is built with ${ARG_NAME} ${ARG_COMMIT}, but the checkout ${ARG_SOURCE_DIR} is at "
                                "\"${_head}\". ${_hint}")
        endif()
        execute_process(COMMAND "${GIT_EXECUTABLE}" -C "${ARG_SOURCE_DIR}" status --porcelain --untracked-files=no
                        OUTPUT_VARIABLE _changed OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
        if(NOT _changed STREQUAL "")
            message(FATAL_ERROR "cheebow: the ${ARG_NAME} checkout ${ARG_SOURCE_DIR} has changed files. The sources of a dependency are "
                                "not modified. ${_hint}")
        endif()
        set(_how "commit ${ARG_COMMIT}, unchanged")
    endif()
    message(STATUS "cheebow: ${ARG_NAME} in ${ARG_SOURCE_DIR}: ${_how}")
endfunction()

# Fetches a dependency as the archive of a full commit (https://github.com/<owner>/<repo>/archive/<commit>.tar.gz),
# checks the archive against its SHA-256, adds it (FetchContent_MakeAvailable) and verifies what is really used
# (cheebow_product_verify_dependency: also a local source given with FETCHCONTENT_SOURCE_DIR_<NAME>).
#   NAME        the FetchContent name: <name>_SOURCE_DIR and FETCHCONTENT_SOURCE_DIR_<NAME> follow from it
#   REPOSITORY  https://github.com/<owner>/<repo>
#   COMMIT      the full commit SHA
#   SHA256      the SHA-256 of that archive
#   VERSION, PROJECT   optional, as in cheebow_product_verify_dependency
# Each product pins its own versions: nothing here decides which version a product uses.
# A macro, so that what the dependency's own CMakeLists.txt sets stays visible to the product.
macro(cheebow_product_fetch_dependency)
    cmake_parse_arguments(_cheebow_dep "" "NAME;REPOSITORY;COMMIT;SHA256;VERSION;PROJECT" "" ${ARGN})
    foreach(_cheebow_dep_required NAME REPOSITORY COMMIT SHA256)
        if(NOT _cheebow_dep_${_cheebow_dep_required})
            message(FATAL_ERROR "cheebow_product_fetch_dependency: ${_cheebow_dep_required} is required")
        endif()
    endforeach()
    if(NOT _cheebow_dep_COMMIT MATCHES "^[0-9a-f]+$" OR NOT _cheebow_dep_SHA256 MATCHES "^[0-9a-f]+$")
        message(FATAL_ERROR "cheebow_product_fetch_dependency(${_cheebow_dep_NAME}): COMMIT is a full commit SHA and SHA256 the hash of its archive")
    endif()
    string(LENGTH "${_cheebow_dep_COMMIT}" _cheebow_dep_commit_length)
    string(LENGTH "${_cheebow_dep_SHA256}" _cheebow_dep_sha_length)
    if(NOT _cheebow_dep_commit_length EQUAL 40 OR NOT _cheebow_dep_sha_length EQUAL 64)
        message(FATAL_ERROR "cheebow_product_fetch_dependency(${_cheebow_dep_NAME}): COMMIT is a full commit SHA (40 characters) and SHA256 has 64")
    endif()
    include(FetchContent)
    FetchContent_Declare(${_cheebow_dep_NAME}
        URL "${_cheebow_dep_REPOSITORY}/archive/${_cheebow_dep_COMMIT}.tar.gz"
        URL_HASH "SHA256=${_cheebow_dep_SHA256}"
        DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
    FetchContent_MakeAvailable(${_cheebow_dep_NAME})
    string(TOLOWER "${_cheebow_dep_NAME}" _cheebow_dep_lower)
    cheebow_product_verify_dependency(NAME "${_cheebow_dep_NAME}" SOURCE_DIR "${${_cheebow_dep_lower}_SOURCE_DIR}"
                                      VERSION "${_cheebow_dep_VERSION}" PROJECT "${_cheebow_dep_PROJECT}" COMMIT "${_cheebow_dep_COMMIT}")
endmacro()

# Keeps the symbols of static libraries out of the export table of the plug-in that links them (the plug-in's own
# entry points are exported by the plug-in target). Two plug-ins loaded into one host then cannot share, or
# clash over, each other's copies of the same library. For the libraries that are compiled as part of the
# product: its own static libraries and third-party ones.
function(cheebow_hide_symbols)
    foreach(_target IN LISTS ARGV)
        if(NOT TARGET ${_target})
            message(FATAL_ERROR "cheebow_hide_symbols: ${_target} is not a target")
        endif()
        set_target_properties(${_target} PROPERTIES
            C_VISIBILITY_PRESET hidden CXX_VISIBILITY_PRESET hidden OBJC_VISIBILITY_PRESET hidden OBJCXX_VISIBILITY_PRESET hidden
            VISIBILITY_INLINES_HIDDEN ON)
    endforeach()
endfunction()
