# SPDX-License-Identifier: AGPL-3.0-or-later
# cheebow_add_plugin(): juce_add_plugin() の薄い包み。
#
#   cheebow_add_plugin(<target>
#       PRODUCT_NAME <name>              # 必須
#       VERSION <x.y.z>                  # 必須
#       BUNDLE_ID <id>                   # 必須。開発用は末尾に .dev が付く
#       MANUFACTURER_CODE <code>         # 必須 (CHEEBOW 製品は Chbw)
#       PLUGIN_CODE <code>               # 必須。製品版のコード
#       DEV_PLUGIN_CODE <code>           # 必須 (NO_DEV_VARIANT を付けない限り)。開発用のコード
#       COMPANY_NAME <name>              # 必須
#       TYPE instrument|effect           # 必須
#       FORMATS AU VST3 Standalone ...   # 必須
#       SOURCES <files...>               # 必須
#       [LINK_LIBRARIES <targets...>]    # 追加でリンクするもの (PRIVATE)
#       [JUCE_ARGS <args...>]            # juce_add_plugin() へそのまま渡す追加引数
#       [NO_DEV_VARIANT])                # 開発用の別 ID を持たない
#
# 識別子に既定値はない。渡した値は台帳と照合される (CheebowPluginIds.cmake)。
#
# キャッシュ変数 (ビルド全体で共通):
#   CHEEBOW_DEV_IDENTITY        ON (既定) なら「<name> Dev」として別の名前・ID でビルドする。配布用は OFF。
#   CHEEBOW_COPY_PLUGIN         ON ならビルド後に ~/Library/Audio/Plug-Ins へコピーする。既定は OFF (明示したときだけ入れる)。
#                               値は厳密に ON か OFF。それ以外は構成が止まる (CheebowBuildSafety.cmake)。
#                               開発用の別 ID を持つプラグインを、製品版の識別子 (CHEEBOW_DEV_IDENTITY=OFF) でコピーすることはできない
#                               (インストーラーで入れた製品版と、同じ名前・同じ識別子で重なるため)。
#   CHEEBOW_DISTRIBUTION_BUILD  ON は配布モード (scripts/package.sh が指定する)。構成の時点で次を保証し、満たさなければ止まる:
#                               製品版の識別子 (CHEEBOW_DEV_IDENTITY=OFF)、コピーなし (CHEEBOW_COPY_PLUGIN=OFF)、
#                               依存のローカル override なし (FETCHCONTENT_SOURCE_DIR_JUCE / _CHEEBOWAUDIOKIT が未設定)、
#                               識別子が台帳に登録済み、Kit がコミット済みのクリーンな Git チェックアウト。
#                               キャッシュに残った値も対象。
#
# 識別子・形式・種別・コピーはこの関数が所有する。JUCE_ARGS で同じ設定を渡し直すことはできない (エラー)。
#
# 構成時に <binary dir>/cheebow/<target>.identity.json を書き出す。scripts/package.sh と
# scripts/dump-identifiers.py --check が、これを「意図した識別子」として読む。
#
# 由来: POLYBRISK / SONOVEIL の CMakeLists.txt。
include_guard(GLOBAL)
include(CheebowPluginIds)

option(CHEEBOW_DEV_IDENTITY "Build plugins as the separate '<name> Dev' identity instead of the release identity" ON)
option(CHEEBOW_COPY_PLUGIN  "Copy built plugins into ~/Library/Audio/Plug-Ins after building" OFF)
option(CHEEBOW_DISTRIBUTION_BUILD "Distribution build: release identity, no copying, pinned dependencies only" OFF)

# 自動コピーの値と、まとめて渡された -D を、読み込みの時点で確かめる (依存の取得やターゲットの定義より前)
include(CheebowBuildSafety)
cheebow_check_build_arguments()

# 配布モードの前提を確かめる (ビルドの前、構成の時点で止める)。cheebow_add_plugin() が呼ぶ。
function(cheebow_check_distribution_settings)
    if(NOT CHEEBOW_DISTRIBUTION_BUILD)
        return()
    endif()
    if(CHEEBOW_DEV_IDENTITY)
        message(FATAL_ERROR "cheebow: distribution build needs CHEEBOW_DEV_IDENTITY=OFF (it is ON, possibly left in the CMake cache)")
    endif()
    if(CHEEBOW_COPY_PLUGIN)
        message(FATAL_ERROR "cheebow: distribution build needs CHEEBOW_COPY_PLUGIN=OFF (it is ON, possibly left in the CMake cache)")
    endif()
    foreach(_override FETCHCONTENT_SOURCE_DIR_JUCE FETCHCONTENT_SOURCE_DIR_CHEEBOWAUDIOKIT)
        if(DEFINED ${_override} AND NOT "${${_override}}" STREQUAL "")
            message(FATAL_ERROR "cheebow: distribution build does not accept the local override ${_override} (it is set, possibly left in the CMake cache). Use a fresh build directory and the pinned dependencies.")
        endif()
    endforeach()
endfunction()

# Kit のソースの状態 (Git の HEAD と、未コミットの変更の有無)。Git で確かめられなければ両方 "unknown"。
function(cheebow_kit_source_state dir out_commit out_dirty)
    set(_commit "unknown")
    set(_dirty "unknown")
    find_package(Git QUIET)
    if(GIT_FOUND AND EXISTS "${dir}/.git")
        execute_process(COMMAND "${GIT_EXECUTABLE}" -C "${dir}" rev-parse HEAD
            OUTPUT_VARIABLE _head OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET RESULT_VARIABLE _head_result)
        execute_process(COMMAND "${GIT_EXECUTABLE}" -C "${dir}" status --porcelain
            OUTPUT_VARIABLE _status OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET RESULT_VARIABLE _status_result)
        if(_head_result EQUAL 0 AND _status_result EQUAL 0 AND _head MATCHES "^[0-9a-f]+$")
            set(_commit "${_head}")
            if(_status STREQUAL "")
                set(_dirty "false")
            else()
                set(_dirty "true")
            endif()
        endif()
    endif()
    set(${out_commit} "${_commit}" PARENT_SCOPE)
    set(${out_dirty} "${_dirty}" PARENT_SCOPE)
endfunction()

# 配布モードでは、Kit はコミットが特定できる、未コミットの変更のない Git チェックアウトであること
# (製品が FetchContent の GIT_TAG に完全 SHA を書いて取得した状態)。cheebow_add_plugin() が呼ぶ。
function(cheebow_check_kit_source dir)
    if(NOT CHEEBOW_DISTRIBUTION_BUILD)
        return()
    endif()
    cheebow_kit_source_state("${dir}" _commit _dirty)
    if(_commit STREQUAL "unknown")
        message(FATAL_ERROR "cheebow: distribution build needs CheebowAudioKit as a Git checkout at a known commit, but ${dir} is not one (fetch it with FetchContent GIT_TAG <full commit SHA>)")
    endif()
    if(NOT _dirty STREQUAL "false")
        message(FATAL_ERROR "cheebow: distribution build does not accept CheebowAudioKit with uncommitted changes (${dir} at ${_commit}). Commit them and pin that commit.")
    endif()
endfunction()

# juce_add_plugin() の引数のうち、cheebow_add_plugin() が所有するもの。JUCE_ARGS での再指定を拒否する
# (JUCE は同じキーワードが 2 回あると後のものを採るので、通すと識別子やコピー先を黙って上書きできてしまう)。
set(_CHEEBOW_OWNED_JUCE_ARGS
    PRODUCT_NAME PLUGIN_NAME VERSION BUILD_VERSION COMPANY_NAME BUNDLE_ID
    PLUGIN_MANUFACTURER_CODE PLUGIN_CODE FORMATS
    IS_SYNTH NEEDS_MIDI_INPUT NEEDS_MIDI_OUTPUT IS_MIDI_EFFECT AU_MAIN_TYPE VST3_CATEGORIES
    EDITOR_WANTS_KEYBOARD_FOCUS
    COPY_PLUGIN_AFTER_BUILD VST3_COPY_DIR AU_COPY_DIR VST_COPY_DIR AAX_COPY_DIR LV2_COPY_DIR UNITY_COPY_DIR
    AAX_IDENTIFIER LV2URI VST2_CATEGORY AAX_CATEGORY
    CACHE INTERNAL "")

function(cheebow_add_plugin target)
    cmake_parse_arguments(PARSE_ARGV 1 ARG "NO_DEV_VARIANT"
        "PRODUCT_NAME;VERSION;BUNDLE_ID;MANUFACTURER_CODE;PLUGIN_CODE;DEV_PLUGIN_CODE;COMPANY_NAME;TYPE"
        "FORMATS;SOURCES;LINK_LIBRARIES;JUCE_ARGS")

    if(ARG_UNPARSED_ARGUMENTS)
        message(FATAL_ERROR "cheebow_add_plugin(${target}): unknown arguments: ${ARG_UNPARSED_ARGUMENTS}")
    endif()
    # 同じキーワードが 2 回あると、後のものが黙って採られる。識別子では許さない。
    foreach(_keyword PRODUCT_NAME VERSION BUNDLE_ID MANUFACTURER_CODE PLUGIN_CODE DEV_PLUGIN_CODE COMPANY_NAME TYPE
                     FORMATS SOURCES LINK_LIBRARIES JUCE_ARGS)
        set(_count 0)
        foreach(_arg IN LISTS ARGN)
            if(_arg STREQUAL _keyword)
                math(EXPR _count "${_count} + 1")
            endif()
        endforeach()
        if(_count GREATER 1)
            message(FATAL_ERROR "cheebow_add_plugin(${target}): ${_keyword} is given ${_count} times")
        endif()
    endforeach()
    if(ARG_KEYWORDS_MISSING_VALUES)
        message(FATAL_ERROR "cheebow_add_plugin(${target}): no value given for: ${ARG_KEYWORDS_MISSING_VALUES}")
    endif()
    foreach(_arg IN LISTS ARG_JUCE_ARGS)
        if(_arg IN_LIST _CHEEBOW_OWNED_JUCE_ARGS)
            message(FATAL_ERROR "cheebow_add_plugin(${target}): JUCE_ARGS must not set ${_arg} (identifiers, formats, type and copying are owned by cheebow_add_plugin)")
        endif()
    endforeach()
    cheebow_check_build_arguments()
    cheebow_check_distribution_settings()
    foreach(_required PRODUCT_NAME VERSION BUNDLE_ID MANUFACTURER_CODE PLUGIN_CODE COMPANY_NAME TYPE FORMATS SOURCES)
        if(NOT DEFINED ARG_${_required} OR "${ARG_${_required}}" STREQUAL "")
            message(FATAL_ERROR "cheebow_add_plugin(${target}): ${_required} is required")
        endif()
    endforeach()
    if(NOT ARG_NO_DEV_VARIANT AND "${ARG_DEV_PLUGIN_CODE}" STREQUAL "")
        message(FATAL_ERROR "cheebow_add_plugin(${target}): DEV_PLUGIN_CODE is required (or pass NO_DEV_VARIANT)")
    endif()
    # 製品版の識別子のまま、ユーザーのプラグインフォルダーへコピーしない (開発用の別 ID を持つプラグインの場合)
    if(CHEEBOW_COPY_PLUGIN AND NOT ARG_NO_DEV_VARIANT AND NOT CHEEBOW_DEV_IDENTITY)
        message(FATAL_ERROR "cheebow_add_plugin(${target}): CHEEBOW_COPY_PLUGIN=ON cannot be combined with CHEEBOW_DEV_IDENTITY=OFF: the release identity '${ARG_PRODUCT_NAME}' is installed only by its installer. Copy the Dev identity instead, or build without copying.")
    endif()

    if(NOT ARG_VERSION MATCHES "^[0-9]+\\.[0-9]+\\.[0-9]+$")
        message(FATAL_ERROR "cheebow_add_plugin(${target}): VERSION '${ARG_VERSION}' must be x.y.z")
    endif()

    # 製品版と開発用の両方を検査する (どちらでビルドしても、もう一方が他製品と重ならないように)
    cheebow_validate_plugin_identity(PRODUCT_NAME "${ARG_PRODUCT_NAME}" MANUFACTURER_CODE "${ARG_MANUFACTURER_CODE}"
        PLUGIN_CODE "${ARG_PLUGIN_CODE}" BUNDLE_ID "${ARG_BUNDLE_ID}")
    if(NOT ARG_NO_DEV_VARIANT)
        cheebow_validate_plugin_identity(PRODUCT_NAME "${ARG_PRODUCT_NAME} Dev" MANUFACTURER_CODE "${ARG_MANUFACTURER_CODE}"
            PLUGIN_CODE "${ARG_DEV_PLUGIN_CODE}" BUNDLE_ID "${ARG_BUNDLE_ID}.dev")
    endif()

    if(NOT TARGET juce::juce_audio_utils)
        message(FATAL_ERROR "cheebow_add_plugin(${target}): JUCE is not available. Provide it first, or call cheebow_require_juce().")
    endif()

    cheebow_check_kit_source("${CMAKE_CURRENT_FUNCTION_LIST_DIR}/..")

    if(CHEEBOW_DEV_IDENTITY AND NOT ARG_NO_DEV_VARIANT)
        set(_name "${ARG_PRODUCT_NAME} Dev")
        set(_bundle_id "${ARG_BUNDLE_ID}.dev")
        set(_code "${ARG_DEV_PLUGIN_CODE}")
        set(_is_dev 1)
    else()
        set(_name "${ARG_PRODUCT_NAME}")
        set(_bundle_id "${ARG_BUNDLE_ID}")
        set(_code "${ARG_PLUGIN_CODE}")
        set(_is_dev 0)
    endif()

    if(ARG_TYPE STREQUAL "instrument")
        set(_type_args IS_SYNTH TRUE NEEDS_MIDI_INPUT TRUE NEEDS_MIDI_OUTPUT FALSE IS_MIDI_EFFECT FALSE
            AU_MAIN_TYPE kAudioUnitType_MusicDevice VST3_CATEGORIES Instrument Synth)
        set(_au_type "aumu")
    elseif(ARG_TYPE STREQUAL "effect")
        set(_type_args IS_SYNTH FALSE NEEDS_MIDI_INPUT FALSE NEEDS_MIDI_OUTPUT FALSE IS_MIDI_EFFECT FALSE
            AU_MAIN_TYPE kAudioUnitType_Effect VST3_CATEGORIES Fx)
        set(_au_type "aufx")
    else()
        message(FATAL_ERROR "cheebow_add_plugin(${target}): TYPE must be 'instrument' or 'effect' (got '${ARG_TYPE}')")
    endif()

    message(STATUS "cheebow: plugin ${target} = '${_name}' (${_au_type} ${_code} ${ARG_MANUFACTURER_CODE}, ${_bundle_id}, ${ARG_VERSION})")

    juce_add_plugin(${target}
        PRODUCT_NAME "${_name}"
        VERSION "${ARG_VERSION}"
        COMPANY_NAME "${ARG_COMPANY_NAME}"
        BUNDLE_ID "${_bundle_id}"
        PLUGIN_MANUFACTURER_CODE ${ARG_MANUFACTURER_CODE}
        PLUGIN_CODE ${_code}
        FORMATS ${ARG_FORMATS}
        ${_type_args}
        EDITOR_WANTS_KEYBOARD_FOCUS FALSE
        COPY_PLUGIN_AFTER_BUILD ${CHEEBOW_COPY_PLUGIN}
        ${ARG_JUCE_ARGS})
    cheebow_verify_copy_setting(${target})   # JUCE 側の設定が CHEEBOW_COPY_PLUGIN と一致していること

    target_sources(${target} PRIVATE ${ARG_SOURCES})
    target_compile_features(${target} PUBLIC cxx_std_20)
    # 既存 4 製品に共通していた JUCE の定義
    target_compile_definitions(${target} PUBLIC
        JUCE_WEB_BROWSER=0
        JUCE_USE_CURL=0
        JUCE_VST3_CAN_REPLACE_VST2=0
        JUCE_MODAL_LOOPS_PERMITTED=0
        CHEEBOW_DEV_IDENTITY=${_is_dev})
    target_link_libraries(${target}
        PRIVATE juce::juce_audio_utils ${ARG_LINK_LIBRARIES}
        PUBLIC juce::juce_recommended_config_flags juce::juce_recommended_lto_flags juce::juce_recommended_warning_flags)

    # 意図した識別子と、実際に使った依存の記録
    get_property(_juce_verified_by GLOBAL PROPERTY CHEEBOW_JUCE_VERIFIED_BY)
    get_property(_juce_origin GLOBAL PROPERTY CHEEBOW_JUCE_ORIGIN)
    cheebow_kit_source_state("${CMAKE_CURRENT_FUNCTION_LIST_DIR}/.." _kit_commit _kit_dirty)
    if(CHEEBOW_DISTRIBUTION_BUILD)
        set(_distribution 1)
    else()
        set(_distribution 0)
    endif()
    string(REPLACE ";" "\", \"" _formats "${ARG_FORMATS}")
    file(WRITE "${CMAKE_BINARY_DIR}/cheebow/${target}.identity.json"
"{
  \"target\": \"${target}\",
  \"productName\": \"${_name}\",
  \"releaseProductName\": \"${ARG_PRODUCT_NAME}\",
  \"devIdentity\": ${_is_dev},
  \"version\": \"${ARG_VERSION}\",
  \"companyName\": \"${ARG_COMPANY_NAME}\",
  \"bundleId\": \"${_bundle_id}\",
  \"manufacturerCode\": \"${ARG_MANUFACTURER_CODE}\",
  \"pluginCode\": \"${_code}\",
  \"auType\": \"${_au_type}\",
  \"formats\": [\"${_formats}\"],
  \"minimumMacOS\": \"${CMAKE_OSX_DEPLOYMENT_TARGET}\",
  \"distributionBuild\": ${_distribution},
  \"copyPlugin\": \"${CHEEBOW_COPY_PLUGIN}\",
  \"juceCommit\": \"${CHEEBOW_JUCE_COMMIT}\",
  \"juceVerifiedBy\": \"${_juce_verified_by}\",
  \"juceOrigin\": \"${_juce_origin}\",
  \"juceSourceDir\": \"${JUCE_SOURCE_DIR}\",
  \"kitCommit\": \"${_kit_commit}\",
  \"kitWorkingTreeDirty\": \"${_kit_dirty}\",
  \"artefactsDir\": \"${CMAKE_CURRENT_BINARY_DIR}/${target}_artefacts\"
}
")
endfunction()

# cheebow_add_plugin_tests(<test target> PLUGIN <plugin target> SOURCES <files...> [LINK_LIBRARIES <targets...>])
#
# プラグインの共有コード (出荷するものと同じオブジェクト) をリンクした JUCE UnitTest の実行ファイルを作り、
# CTest に登録する。main()、テスト補助 (testing_juce)、確保の検出 (testing_alloc) が付く。
# CheebowAudioKit を CHEEBOW_KIT_WITH_JUCE=ON で取り込んでいること (Shared では、加えて CHEEBOW_KIT_WITH_PLUGIN_BUILD=ON)。
function(cheebow_add_plugin_tests target)
    cmake_parse_arguments(PARSE_ARGV 1 ARG "" "PLUGIN" "SOURCES;LINK_LIBRARIES")
    if(NOT ARG_PLUGIN OR NOT ARG_SOURCES)
        message(FATAL_ERROR "cheebow_add_plugin_tests(${target}): PLUGIN and SOURCES are required")
    endif()
    if(NOT TARGET CheebowAudioKit::testing_juce_main)
        message(FATAL_ERROR "cheebow_add_plugin_tests(${target}): needs CheebowAudioKit built with CHEEBOW_KIT_WITH_JUCE=ON (and, for CheebowAudioKit-Shared, CHEEBOW_KIT_WITH_PLUGIN_BUILD=ON)")
    endif()

    add_executable(${target} ${ARG_SOURCES})
    target_include_directories(${target} PRIVATE $<TARGET_PROPERTY:${ARG_PLUGIN},INCLUDE_DIRECTORIES>)
    target_compile_definitions(${target} PRIVATE $<TARGET_PROPERTY:${ARG_PLUGIN},COMPILE_DEFINITIONS>)
    target_link_libraries(${target} PRIVATE
        ${ARG_PLUGIN}
        CheebowAudioKit::testing_juce_main
        CheebowAudioKit::testing_alloc
        ${ARG_LINK_LIBRARIES})
    add_test(NAME ${target} COMMAND ${target})
endfunction()
